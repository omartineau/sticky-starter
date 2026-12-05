"""Device API and local dashboard. Application data comes from a Provider."""

from __future__ import annotations

import asyncio
import base64
from datetime import datetime
import hashlib
import hmac
import json
import logging
import os
from pathlib import Path
import re
import secrets
import subprocess
import tomllib
from time import time
from typing import Literal
from urllib.parse import parse_qs, urlsplit
from zoneinfo import ZoneInfo

from fastapi import Depends, FastAPI, HTTPException, Request
from fastapi.responses import HTMLResponse, JSONResponse, RedirectResponse, Response, StreamingResponse
from jinja2 import Environment, FileSystemLoader, select_autoescape

import card as cards_module
import pictures as pictures_module
from card import Cards
from pictures import Pictures
from state import cipher
from providers import load_provider
from recordings import KINDS, MAX_BYTES, MAX_CHUNK, RECORDING_ID, Mismatch, Recordings, device_folder
from store import DEVICE_ID, PAIRING_SECONDS, Devices, OpFailed, Pairings, apply_ops, sync

log = logging.getLogger("bridge")
ROOT = Path(__file__).parent
TEMPLATES = Environment(loader=FileSystemLoader(ROOT), autoescape=select_autoescape())
SESSION_SECONDS = 30 * 86400
PAIR_BODY = 1024
OPS_BODY = 256 * 1024


def build_info() -> dict:
    """La version du pont (`pyproject.toml`) et le commit déployé : `SOURCE_COMMIT`, que Coolify donne au
    conteneur, sinon `STICKY_COMMIT`, sinon le dépôt git quand le pont tourne depuis le Mac."""
    try:
        version = tomllib.loads((ROOT / "pyproject.toml").read_text())["project"]["version"]
    except (OSError, KeyError, tomllib.TOMLDecodeError):
        version = "unknown"
    commit = (os.environ.get("SOURCE_COMMIT") or os.environ.get("STICKY_COMMIT") or "").strip()
    if not commit:
        try:
            commit = subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT, capture_output=True, text=True,
                                    timeout=2).stdout.strip()
        except (OSError, subprocess.SubprocessError):
            commit = ""
    return {"version": version, "commit": commit[:12] or "unknown"}


def flag(value: str | None) -> bool:
    return (value or "").strip().lower() in {"1", "true", "yes", "on"}


def settings() -> dict:
    provider = os.environ.get("STICKY_PROVIDER", "demo").strip()
    return {
        "secret_key": os.environ.get("STICKY_SECRET_KEY", ""),
        "public_url": os.environ.get("STICKY_PUBLIC_URL", "http://localhost:8090").rstrip("/"),
        "demo": provider == "demo",
        "provider": provider,
        "demo_autopair": int(os.environ.get("STICKY_DEMO_AUTOPAIR", "0")),
        "data_dir": os.environ.get("STICKY_DATA_DIR", "data"),
        "timezone": os.environ.get("STICKY_TZ", "Europe/Paris"),
        "admin_password": os.environ.get("STICKY_ADMIN_PASSWORD", ""),
    }


def persistent_key(folder: Path) -> str:
    """One private key per installation; never a shared demo key."""
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / ".secret-key"
    try:
        descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    except FileExistsError:
        return path.read_text().strip()
    key = secrets.token_urlsafe(48)
    with os.fdopen(descriptor, "w") as output:
        output.write(key + "\n")
    return key


def session_value(key: str, email: str, expires: int) -> str:
    """Le cookie de session : l'email et son échéance, signés. Rien n'est gardé sur le serveur."""
    payload = base64.urlsafe_b64encode(f"{email}|{expires}".encode()).decode().rstrip("=")
    return payload + "." + hmac.new(key.encode(), ("session:" + payload).encode(), hashlib.sha256).hexdigest()


def session_email(key: str, value: str) -> str | None:
    payload, _, signature = value.partition(".")
    expected = hmac.new(key.encode(), ("session:" + payload).encode(), hashlib.sha256).hexdigest()
    if not payload or not secrets.compare_digest(signature.encode(), expected.encode()):
        return None
    try:
        email, expires = base64.urlsafe_b64decode(payload + "=" * (-len(payload) % 4)).decode().rsplit("|", 1)
        return email if int(expires) >= time() else None
    except (ValueError, UnicodeDecodeError):
        return None


FIELD_LABELS = {"first_name": "le prénom", "last_name": "le nom", "title": "la fonction", "company": "la société",
                "phone": "le téléphone", "email": "l’adresse électronique", "website": "le site"}


def unavailable(error: str, message: str) -> JSONResponse:
    return JSONResponse({"error": error, "message": message}, status_code=503, headers={"Retry-After": "60"})


async def json_body(request: Request, limit: int):
    """Le corps JSON d'une requête, lu sans dépasser `limit` octets : rien n'est gardé au-delà."""
    declared = request.headers.get("content-length")
    if declared and declared.isdigit() and int(declared) > limit:
        raise HTTPException(413, f"Body of at most {limit} bytes")
    parts, size = [], 0
    async for part in request.stream():
        size += len(part)
        if size > limit:
            raise HTTPException(413, f"Body of at most {limit} bytes")
        parts.append(part)
    try:
        return json.loads(b"".join(parts))
    except ValueError:
        raise HTTPException(400, "JSON body required") from None


def create_app(config: dict | None = None, provider=None) -> FastAPI:
    config = settings() if config is None else dict(config)
    folder = Path(config.get("data_dir") or "data")
    key = config.get("secret_key") or persistent_key(folder)
    if len(key) < 32:
        raise ValueError("STICKY_SECRET_KEY must contain at least 32 characters")
    config["secret_key"] = key
    url = urlsplit(config["public_url"])
    if url.scheme not in ("http", "https") or not url.netloc or url.username or url.password or url.query or url.fragment:
        raise ValueError("STICKY_PUBLIC_URL must be an absolute HTTP(S) URL without credentials or query")
    if not config.get("demo") and len(config.get("admin_password", "")) < 12:
        raise ValueError("Custom providers require STICKY_ADMIN_PASSWORD (at least 12 characters)")
    zone = ZoneInfo(config.get("timezone") or "Europe/Paris")
    vault_key = cipher(key)
    devices = Devices(folder, vault_key)
    pairings = Pairings()
    cards = Cards(folder, vault_key)
    recordings = Recordings(folder, vault_key, key)
    pictures = Pictures(folder, vault_key)
    provider = provider or load_provider(config.get("provider", "demo"), folder, key)
    account = "owner@sticky.local"
    secure = url.scheme == "https"
    app = FastAPI(title="Sticky Starter", version="0.1.0")
    app.state.provider = provider
    app.state.devices, app.state.pairings = devices, pairings
    app.state.cards, app.state.recordings = cards, recordings
    app.state.pictures = pictures
    app.state.clock = lambda: datetime.now(zone)
    app.state.locks = {}
    app.state.login_failures = []

    def lock(name: str) -> asyncio.Lock:
        return app.state.locks.setdefault(name, asyncio.Lock())

    @app.middleware("http")
    async def private_responses(request, call_next):
        response = await call_next(request)
        if request.url.path.startswith("/v1") and response.status_code >= 400:
            # Ni jeton ni secret dans le journal : le chemin et le statut suffisent.
            log.warning("Device API %s %s -> %s", request.method, request.url.path, response.status_code)
        response.headers["Cache-Control"] = "no-store"
        response.headers["Referrer-Policy"] = "no-referrer"
        response.headers["X-Content-Type-Options"] = "nosniff"
        return response

    # ── Données ──────────────────────────────────────────────────────────────

    async def current_data(email: str) -> dict:
        # Providers own caching. A local demo read is cheap; a remote provider
        # should cache responses and invalidate them when perform() succeeds.
        from schema import Snapshot
        data = await provider.read(email, app.state.clock())
        validated = Snapshot.model_validate(data).model_dump()
        if len(json.dumps(validated, ensure_ascii=False).encode()) > 900_000:
            raise ValueError("Provider snapshot exceeds device response budget")
        return validated

    def card_for(email: str) -> dict | None:
        if cards.known(email):
            return cards.get(email)
        return getattr(provider, "card", None)

    async def perform(email: str, op: dict):
        try:
            await provider.perform(email, op)
        except OpFailed:
            raise
        except Exception as exc:
            log.warning("Provider action failed (%s)", type(exc).__name__)
            raise OpFailed("provider_unavailable", True) from None

    def bearer(request: Request) -> str:
        scheme, _, value = request.headers.get("authorization", "").partition(" ")
        return value.strip() if scheme.lower() == "bearer" else ""

    def permitted(email: str) -> bool:
        return email == account

    def device(request: Request) -> dict:
        record = devices.by_token(bearer(request))
        if record is None or not permitted(record["email"]):
            raise HTTPException(401, "Unknown device token: pair again")
        return record

    info = build_info() | {"started": datetime.now(zone).replace(microsecond=0).isoformat()}

    @app.get("/health")
    def health():
        return {"status": "ok", "mode": "demo" if config.get("demo") else "live", **info}

    @app.post("/v1/pair")
    async def pair_start(request: Request):
        body = await json_body(request, PAIR_BODY)
        device_id = body.get("device_id") if isinstance(body, dict) else None
        if not isinstance(device_id, str) or not DEVICE_ID.fullmatch(device_id):
            raise HTTPException(400, "device_id: 1 to 64 letters, digits or : . _ -")
        try:
            code, secret = pairings.start(device_id)
        except OverflowError:
            raise HTTPException(429, "Too many pairings in progress") from None
        return {"code": code, "secret": secret, "expires_in": PAIRING_SECONDS}

    @app.get("/v1/pair/{device_id}")
    async def pair_status(device_id: str, request: Request):
        secret = bearer(request)
        found = pairings.find(device_id, secret)
        if found and config.get("demo") and config.get("demo_autopair", 0) > 0 and found[1].email is None:
            # Démonstration : le code se confirme seul après quelques secondes, au compte fictif.
            if time() >= found[1].expires - PAIRING_SECONDS + config["demo_autopair"]:
                pairings.confirm(found[0], account)
        result = pairings.claim(device_id, secret)
        if result is None:
            # 404 et non 200 : un firmware qui ne lit que le statut HTTP redemande aussi un code.
            return JSONResponse({"status": "expired"}, status_code=404)
        if result is False:
            return {"status": "pending", "expires_in": pairings.remaining(device_id, secret)}
        return {"status": "paired", "token": devices.pair(device_id, result.email)}

    @app.get("/v1/sync")
    async def sync_endpoint(since: int | None = None, record: dict = Depends(device)):
        now = app.state.clock()
        try:
            data = await current_data(record["email"])
        except PermissionError:
            return unavailable("provider_disconnected", "Reconnect the application provider.")
        except Exception as exc:
            log.error("Provider read failed (%s)", type(exc).__name__)
            return unavailable("provider_unavailable", "The provider is unavailable. Try again shortly.")
        snapshots = record.get("snapshots") or []
        for name in ("events", "notes"):
            if data.get(name) is None:
                # Agenda ou notes illisibles et jamais lus : on garde ce que l'appareil a déjà.
                data = data | {name: list(snapshots[-1].get(name, {}).values()) if snapshots else []}
        card = card_for(record["email"])
        # La carte et les images d'écran de veille changent ensemble de version : l'une ou l'autre modifiée,
        # les deux repartent, et l'appareil demande ensuite les images qui lui manquent.
        extras = cards_module.fingerprint(card)
        if images := pictures.fingerprint(record["email"]):
            extras += ":" + images
        async with lock("device:" + record["id"]):
            result = sync(record, data, since, devices.sequence, extras)
            record["seen"] = time()
            devices.save(record)
        body = {"version": result.version, "full": result.full, "now": now.replace(microsecond=0).isoformat(),
                "tz": zone.key, "tasks": result.tasks, "events": result.events, "notes": result.notes}
        if result.card:
            # `null` : pas de carte sur le pont, l'appareil reprend celle qu'il a en mémoire.
            body["card"] = cards_module.payload(card)
            body["pictures"] = pictures.payload(record["email"])
        return body

    @app.get("/v1/pictures/{picture}")
    async def picture_bits(picture: str, record: dict = Depends(device)):
        """Une image d'écran de veille du compte, au format de l'écran : 48 000 octets."""
        bits = pictures.bits(record["email"], picture)
        if bits is None:
            raise HTTPException(404, "No such picture")
        return Response(bits, media_type="application/octet-stream")

    @app.post("/v1/ops")
    async def ops_endpoint(request: Request, record: dict = Depends(device)):
        body = await json_body(request, OPS_BODY)
        ops = body.get("ops") if isinstance(body, dict) else None
        async with lock("device:" + record["id"]):
            try:
                results = await apply_ops(record, ops, lambda op: perform(record["email"], op))
            except ValueError as exc:
                raise HTTPException(400, str(exc)) from None
            record["seen"] = time()
            devices.save(record)
        return {"results": results}

    # ── Enregistrements ──────────────────────────────────────────────────────

    def recording_id(value: str) -> str:
        if not RECORDING_ID.fullmatch(value):
            raise HTTPException(400, "Recording id: D or M, 8 digits, '-', 6 digits")
        return value

    def progress(meta: dict | None, recording: str) -> dict:
        meta = meta or {}
        # L'appareil ne connaît que ces états : une transcription impossible reste pour lui « reçue ».
        status = "received" if meta.get("status") == "untranscribable" else meta.get("status", "unknown")
        return {"id": recording, "received": meta.get("received", 0), "complete": meta.get("complete", False),
                "status": status}

    def number(request: Request, name: str, low: int, high: int, required: bool = True) -> int | None:
        value = request.headers.get(name)
        if value is None or not value.strip():
            if required:
                raise HTTPException(400, f"{name} header required")
            return None
        try:
            result = int(value.strip())
        except ValueError:
            raise HTTPException(400, f"{name}: integer expected") from None
        if not low <= result <= high:
            raise HTTPException(400, f"{name}: between {low} and {high}")
        return result

    async def chunk_body(request: Request) -> bytes:
        declared = request.headers.get("content-length")
        if declared and declared.isdigit() and int(declared) > MAX_CHUNK:
            raise HTTPException(413, f"Chunks of at most {MAX_CHUNK} bytes")
        parts, size = [], 0
        async for part in request.stream():
            size += len(part)
            if size > MAX_CHUNK:
                raise HTTPException(413, f"Chunks of at most {MAX_CHUNK} bytes")
            parts.append(part)
        return b"".join(parts)

    @app.get("/v1/recordings/{recording}")
    async def recording_status(recording: str, record: dict = Depends(device)):
        meta = recordings.get(record["email"], record["device_id"], recording_id(recording))
        return progress(meta, recording)

    @app.put("/v1/recordings/{recording}")
    async def recording_upload(recording: str, request: Request, offset: int, record: dict = Depends(device)):
        recording_id(recording)
        if offset < 0:
            raise HTTPException(400, "offset must be positive")
        kind = request.headers.get("x-kind", "").strip()
        if kind and kind != KINDS[recording[0]]:
            raise HTTPException(400, f"X-Kind must be {KINDS[recording[0]]} for an id starting with {recording[0]}")
        total = number(request, "X-Total-Bytes", 1, MAX_BYTES, required=False)
        chunk = await chunk_body(request)
        email, device_id = record["email"], record["device_id"]
        async with lock(f"recording:{email}:{device_id}:{recording}"):
            meta = recordings.get(email, device_id, recording)
            info = None
            if meta is None and offset == 0:
                if not kind:
                    raise HTTPException(400, "X-Kind header required")
                info = {"kind": kind, "started_at": number(request, "X-Started-At", 0, 2**32),
                        "duration_ms": number(request, "X-Duration-Ms", 0, 2**31, required=False),
                        "planned_s": number(request, "X-Planned-S", 0, 2**31, required=False),
                        "total": number(request, "X-Total-Bytes", 1, MAX_BYTES)}
            elif meta is not None and total is not None and total != meta["total"]:
                return JSONResponse(progress(meta, recording) | {"error": "total_mismatch"}, status_code=400)
            try:
                meta = await asyncio.to_thread(recordings.append, email, device_id, recording, offset, chunk, info)
            except Mismatch as exc:
                return JSONResponse(progress(exc.meta, recording) | {"error": "offset_mismatch"}, status_code=409)
            except OverflowError:
                return JSONResponse(progress(meta, recording) | {"error": "too_long"}, status_code=400)
        return progress(meta, recording)

    # ── Page de réglages ─────────────────────────────────────────────────────

    def current_user(request: Request) -> str | None:
        email = session_email(key, request.cookies.get("sticky_session", ""))
        return email if email is not None and permitted(email) else None

    def signed_in(request: Request) -> str:
        email = current_user(request)
        if email is None:
            raise HTTPException(303, "Sign in to the dashboard", headers={"Location": "/settings"})
        return email

    def csrf_token(browser: str) -> str:
        return hmac.new(key.encode(), ("settings:" + browser).encode(), hashlib.sha256).hexdigest()

    async def settings_form(request: Request) -> dict:
        if not request.headers.get("content-type", "").startswith("application/x-www-form-urlencoded"):
            raise HTTPException(415, "URL-encoded form required")
        parts, size = [], 0
        async for part in request.stream():
            size += len(part)
            if size > 8192:
                raise HTTPException(413, "Form too large")
            parts.append(part)
        body = b"".join(parts)
        try:
            form = parse_qs(body.decode(), keep_blank_values=True, max_num_fields=16)
        except (ValueError, UnicodeDecodeError):
            raise HTTPException(400, "Invalid form") from None
        browser = request.cookies.get("sticky_settings", "")
        if (not browser or any(len(values) != 1 for values in form.values())
                or not secrets.compare_digest(form.get("csrf", [""])[0].encode(), csrf_token(browser).encode())):
            raise HTTPException(403, "Invalid form token")
        return {name: values[0] for name, values in form.items()}

    def signed_response(email: str, message: str) -> RedirectResponse:
        response = RedirectResponse(f"/settings?message={message}", status_code=303)
        response.set_cookie("sticky_session", session_value(key, email, int(time()) + SESSION_SECONDS),
                            httponly=True, secure=secure, samesite="lax", max_age=SESSION_SECONDS)
        return response

    @app.get("/")
    def home():
        return RedirectResponse("/settings", status_code=303)

    @app.get("/settings", response_class=HTMLResponse)
    async def settings_page(request: Request, message: Literal["connected", "disconnected", "signed_out", "error", "unknown",
                                                         "linked", "wrong_code", "blocked", "forgotten",
                                                         "card_saved", "card_cleared", "card_invalid",
                                                         "picture_saved", "picture_unreadable", "picture_too_large",
                                                         "picture_too_many", "picture_forgotten"] | None = None,
                            field: Literal[cards_module.FIELDS] | None = None):
        browser = request.cookies.get("sticky_settings") or secrets.token_urlsafe(32)
        email = current_user(request)
        listed = [{"id": record["id"], "device_id": record["device_id"],
                   "paired": datetime.fromtimestamp(record["paired_at"], zone).strftime("%d/%m à %H:%M"),
                   "seen": datetime.fromtimestamp(record["seen"], zone).strftime("%d/%m à %H:%M") if record.get("seen") else ""}
                  for record in (devices.of(email) if email else [])]
        document = TEMPLATES.get_template("settings.html").render(
            csrf=csrf_token(browser), demo=config.get("demo"), email=email, message=message, devices=listed,
            recordings=[listing(meta) for meta in (recordings.of(email) if email else [])],
            pictures=pictures.of(email) if email else [], picture_limit=pictures_module.LIMIT,
            picture_megabytes=pictures_module.MAX_UPLOAD // (1024 * 1024),
            card=(card_for(email) or {}) if email else {}, field=FIELD_LABELS.get(field or ""),
            connected=bool(email), password_required=bool(config.get("admin_password")))
        response = HTMLResponse(document)
        response.set_cookie("sticky_settings", browser, httponly=True, secure=secure, samesite="lax", max_age=86400)
        return response

    def listing(meta: dict) -> dict:
        seconds = round((meta.get("duration_ms") or 0) / 1000)
        if seconds >= 3600:
            duration = f"{seconds // 3600} h {seconds % 3600 // 60:02d} min"
        else:
            duration = f"{seconds // 60} min {seconds % 60:02d} s" if seconds >= 60 else f"{seconds} s"
        if meta.get("status") == "uploading":
            status = f"Uploading ({meta['received'] * 100 // meta['total']}%)"
        else:
            status = {"received": "Received",
                      "transcribed": "Processed",
                      "untranscribable": "Processing failed"}.get(meta.get("status"), meta.get("status", ""))
        return {"id": meta["id"], "device": device_folder(meta["device_id"]),
                "date": datetime.fromtimestamp(meta["started_at"], zone).strftime("%d/%m/%Y à %H:%M"),
                "kind": "Meeting" if meta["kind"] == "meeting" else "Memo",
                "duration": duration if meta.get("duration_ms") is not None else "",
                "status": status, "audio": meta.get("received", 0) > 0}

    @app.get("/recordings/{name}")
    async def recording_audio(name: str, device: str | None = None, download: bool = False,
                              email: str = Depends(signed_in)):
        """Le son d'un enregistrement du compte connecté, tel que reçu jusqu'ici."""
        recording = name.removesuffix(".opus")
        if not name.endswith(".opus") or not RECORDING_ID.fullmatch(recording):
            raise HTTPException(404, "No such recording")
        # Le même identifiant peut venir de deux appareils : `device` choisit, sinon le plus récent.
        found = [meta for meta in recordings.of(email) if meta["id"] == recording and meta.get("received", 0) > 0
                 and (device is None or device_folder(meta["device_id"]) == device)]
        if not found:
            raise HTTPException(404, "No such recording")
        meta = max(found, key=lambda item: item["created"])
        disposition = "attachment" if download else "inline"
        return StreamingResponse(recordings.audio(email, meta["device_id"], recording), media_type="audio/ogg",
                                 headers={"Content-Disposition": f'{disposition}; filename="{recording}.opus"',
                                          "Content-Length": str(meta["received"])})

    @app.get("/preview", response_class=HTMLResponse)
    async def preview(request: Request, email: str = Depends(signed_in)):
        try:
            data = await current_data(email)
        except Exception:
            return unavailable("provider_unavailable", "The provider is unavailable.")
        browser = request.cookies.get("sticky_settings", "")
        return HTMLResponse(TEMPLATES.get_template("preview.html").render(
            data=data, csrf=csrf_token(browser)))

    @app.post("/preview/task")
    async def preview_task(request: Request, email: str = Depends(signed_in)):
        form = await settings_form(request)
        try:
            await perform(email, {"id": secrets.token_hex(16), "op": "task.done" if form.get("done") == "1" else "task.reopen",
                                  "key": form.get("key", "")})
        except OpFailed as exc:
            raise HTTPException(503 if exc.retry else 400, exc.error) from None
        return RedirectResponse("/preview", status_code=303)

    @app.get("/pictures/{name}")
    async def picture_preview(name: str, email: str = Depends(signed_in)):
        """L'aperçu d'une image du compte connecté, telle que l'écran la montrera."""
        bits = pictures.bits(email, name.removesuffix(".png")) if name.endswith(".png") else None
        if bits is None:
            raise HTTPException(404, "No such picture")
        return Response(pictures_module.png(bits), media_type="image/png")

    @app.post("/settings/picture")
    async def add_picture(request: Request, email: str = Depends(signed_in)):
        declared = request.headers.get("content-length", "")
        if not request.headers.get("content-type", "").startswith("multipart/form-data"):
            raise HTTPException(415, "Multipart form required")
        if not declared.isdigit() or int(declared) > pictures_module.MAX_UPLOAD + 4096:
            return RedirectResponse("/settings?message=picture_too_large#veille", status_code=303)
        try:
            form = await request.form(max_files=1, max_fields=2, max_part_size=pictures_module.MAX_UPLOAD)
        except Exception:
            return RedirectResponse("/settings?message=picture_too_large#veille", status_code=303)
        browser, sent = request.cookies.get("sticky_settings", ""), form.get("csrf")
        if (not browser or not isinstance(sent, str)
                or not secrets.compare_digest(sent.encode(), csrf_token(browser).encode())):
            raise HTTPException(403, "Invalid form token")
        upload = form.get("picture")
        if isinstance(upload, str) or upload is None:
            return RedirectResponse("/settings?message=picture_unreadable#veille", status_code=303)
        data = await upload.read()
        try:
            await asyncio.to_thread(pictures.add, email, upload.filename or "", data)
        except pictures_module.Refused as exc:
            return RedirectResponse(f"/settings?message=picture_{exc}#veille", status_code=303)
        return RedirectResponse("/settings?message=picture_saved#veille", status_code=303)

    @app.post("/settings/picture/forget")
    async def forget_picture(request: Request, email: str = Depends(signed_in)):
        form = await settings_form(request)
        if not pictures.forget(email, form.get("picture", "")):
            raise HTTPException(404, "No such picture")
        return RedirectResponse("/settings?message=picture_forgotten#veille", status_code=303)

    @app.post("/settings/card")
    async def save_card(request: Request, email: str = Depends(signed_in)):
        form = await settings_form(request)
        try:
            card = cards_module.clean(form)
        except ValueError as exc:
            return RedirectResponse(f"/settings?message=card_invalid&field={exc}#carte", status_code=303)
        cards.save(email, card)
        return RedirectResponse(f"/settings?message={'card_saved' if card else 'card_cleared'}#carte", status_code=303)

    @app.post("/login")
    async def login(request: Request):
        form = await settings_form(request)
        recent = [at for at in app.state.login_failures if at > time() - 300]
        app.state.login_failures = recent
        if len(recent) >= 10:
            raise HTTPException(429, "Too many login attempts; try again in five minutes")
        password = config.get("admin_password", "")
        if password and not secrets.compare_digest(password.encode(), form.get("password", "").encode()):
            recent.append(time())
            return RedirectResponse("/settings?message=error", status_code=303)
        return signed_response(account, "connected")

    @app.post("/logout")
    async def logout(request: Request):
        await settings_form(request)
        response = RedirectResponse("/settings?message=signed_out", status_code=303)
        response.delete_cookie("sticky_session")
        return response

    @app.post("/settings/link")
    async def link_device(request: Request, email: str = Depends(signed_in)):
        form = await settings_form(request)
        code = re.sub(r"\s", "", form.get("code", ""))
        try:
            device_id = pairings.confirm(code, email) if re.fullmatch(r"\d{6}", code) else None
        except PermissionError:
            return RedirectResponse("/settings?message=blocked", status_code=303)
        if device_id is None:
            return RedirectResponse("/settings?message=wrong_code", status_code=303)
        return RedirectResponse("/settings?message=linked", status_code=303)

    @app.post("/settings/forget")
    async def forget_device(request: Request, email: str = Depends(signed_in)):
        form = await settings_form(request)
        record = devices.records.get(form.get("device", ""))
        if record is None or record["email"] != email:
            raise HTTPException(404, "No such device")
        devices.forget(record["id"])
        return RedirectResponse("/settings?message=forgotten", status_code=303)

    return app
