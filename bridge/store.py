"""Ce que le pont retient : les appareils associés, les associations en cours, l'état envoyé à chaque appareil
et les actions déjà appliquées. Tout ce qui est écrit sur disque passe par un `Vault` chiffré."""

from __future__ import annotations

from dataclasses import dataclass, field
import hashlib
from pathlib import Path
import re
import secrets
from time import time
from typing import Any, Awaitable, Callable

from cryptography.fernet import Fernet

from state import Vault

PAIRING_SECONDS = 600
SNAPSHOTS = 3
APPLIED_SECONDS = 60 * 86400
MAX_OPS = 100
DEVICE_ID = re.compile(r"[A-Za-z0-9:._-]{1,64}")
OP_ID = re.compile(r"[A-Za-z0-9._:-]{1,64}")


def digest(secret: str) -> str:
    return hashlib.sha256(secret.encode()).hexdigest()


# ── Association ──────────────────────────────────────────────────────────────


@dataclass
class Pairing:
    device_id: str
    secret: str  # empreinte du secret remis à l'appareil qui a demandé le code
    expires: float
    email: str | None = None


class Pairings:
    """Les codes en attente, en mémoire : un redémarrage du pont oblige seulement à recommencer.

    Le code est public (il s'affiche), le secret ne l'est pas : seul l'appareil qui a demandé le code
    le connaît, et seul lui peut retirer le jeton une fois le code confirmé. Connaître l'identifiant
    d'un appareil ne donne donc rien."""

    LIMIT = 1000
    PER_DEVICE = 3
    FAILURES = 10

    def __init__(self, clock: Callable[[], float] = time):
        self.clock = clock
        self.pending: dict[str, Pairing] = {}
        self.failures: dict[str, list[float]] = {}

    def _purge(self):
        now = self.clock()
        self.pending = {code: item for code, item in self.pending.items() if item.expires > now}

    def start(self, device_id: str) -> tuple[str, str]:
        self._purge()
        if len(self.pending) >= self.LIMIT:
            raise OverflowError("Too many pairings in progress")
        mine = sorted((item.expires, code) for code, item in self.pending.items() if item.device_id == device_id)
        for _, code in mine[:max(0, len(mine) - self.PER_DEVICE + 1)]:
            del self.pending[code]
        code = f"{secrets.randbelow(1_000_000):06d}"
        while code in self.pending:
            code = f"{secrets.randbelow(1_000_000):06d}"
        secret = secrets.token_urlsafe(32)
        self.pending[code] = Pairing(device_id, digest(secret), self.clock() + PAIRING_SECONDS)
        return code, secret

    def confirm(self, code: str, email: str) -> str | None:
        """Le code saisi par une personne connectée ; l'identifiant de l'appareil s'il était attendu.
        Dix erreurs en dix minutes bloquent la personne : deviner un code d'un autre ne vaut pas la peine."""
        self._purge()
        now = self.clock()
        recent = [at for at in self.failures.get(email, []) if at > now - PAIRING_SECONDS]
        self.failures[email] = recent
        if len(recent) >= self.FAILURES:
            raise PermissionError("Too many wrong codes")
        item = self.pending.get(code.strip())
        if item is None or item.email is not None:
            recent.append(now)
            return None
        item.email = email
        return item.device_id

    def find(self, device_id: str, secret: str) -> tuple[str, Pairing] | None:
        """L'association en cours de cet appareil, à condition d'en présenter le secret."""
        self._purge()
        fingerprint = digest(secret or "")
        return next(((code, item) for code, item in self.pending.items()
                     if item.device_id == device_id and secrets.compare_digest(item.secret, fingerprint)), None)

    def claim(self, device_id: str, secret: str) -> Pairing | None | bool:
        """`None` : rien n'attend (code expiré ou secret faux) ; `False` : en attente du code ;
        sinon l'association confirmée, retirée de la liste : le jeton ne sortira qu'une fois."""
        found = self.find(device_id, secret)
        if found is None:
            return None
        code, item = found
        if item.email is None:
            return False
        del self.pending[code]
        return item

    def remaining(self, device_id: str, secret: str) -> int:
        found = self.find(device_id, secret)
        return max(0, int(found[1].expires - self.clock())) if found else 0


# ── Différences ──────────────────────────────────────────────────────────────


COLLECTIONS = ("tasks", "events", "notes")


def keyed(data: dict) -> dict:
    return {"tasks": {task["key"]: task for task in data["tasks"]},
            "events": {event["id"]: event for event in data["events"]},
            "notes": {note["key"]: note for note in data.get("notes") or []}}


def diff(before: dict | None, after: dict) -> dict:
    """Ce qui a changé d'une collection à l'autre ; sans `before`, tout est à remplacer."""
    if before is None:
        return {"upserts": list(after.values()), "deletes": []}
    return {"upserts": [value for key, value in after.items() if before.get(key) != value],
            "deletes": [key for key in before if key not in after]}


@dataclass
class SyncResult:
    version: int
    full: bool
    tasks: dict
    events: dict
    notes: dict
    changed: bool = field(default=False)
    card: bool = field(default=False)  # la carte de visite est à envoyer


class Sequence:
    """Le compteur de versions, commun à tout le pont : une version n'est jamais donnée deux fois,
    même à un appareil associé de nouveau. L'appareil ne peut donc pas confondre deux états."""

    def __init__(self, vault: Vault):
        self.vault = vault
        self.value = int(vault.read().get("version", 0))

    def next(self) -> int:
        self.value += 1
        self.vault.write({"version": self.value})
        return self.value


def sync(record: dict, data: dict, since: int | None, sequence: Sequence, card: str = "") -> SyncResult:
    """Prend l'état du moment, lui donne une version s'il diffère du dernier envoyé, et rend les différences
    depuis `since`. Les derniers états envoyés sont gardés : une réponse perdue ne force pas un envoi complet.

    `card` est l'empreinte de la carte de visite (vide sans carte). Elle fait partie de l'état : une carte
    modifiée donne une nouvelle version, et la carte part tant que l'appareil n'a pas confirmé, par son
    `since`, un état qui la contenait déjà."""
    current = keyed(data)
    snapshots: list[dict] = record.setdefault("snapshots", [])
    # Un état gardé avant l'arrivée des notes n'a pas de clé `notes` : il vaut une boîte vide.
    changed = (not snapshots or snapshots[-1].get("card", "") != card
               or {name: snapshots[-1].get(name, {}) for name in COLLECTIONS} != current)
    if changed:
        snapshots.append({"version": sequence.next(), **current, "card": card})
        del snapshots[:-SNAPSHOTS]
    latest = snapshots[-1]
    base = next((item for item in snapshots if since is not None and item["version"] == since), None)
    return SyncResult(
        version=latest["version"], full=base is None, changed=changed,
        tasks=diff(base and base["tasks"], current["tasks"]),
        events=diff(base and base["events"], current["events"]),
        notes=diff(base and base.get("notes", {}), current["notes"]),
        card=base is None or base.get("card", "") != card,
    )


# ── Actions ──────────────────────────────────────────────────────────────────


class OpFailed(Exception):
    def __init__(self, error: str, retry: bool):
        super().__init__(error)
        self.error, self.retry = error, retry


async def apply_ops(record: dict, ops: Any, perform: Callable[[dict], Awaitable[None]],
                    clock: Callable[[], float] = time) -> list[dict]:
    """Applique les actions dans l'ordre. Une action dont l'identifiant a déjà été appliqué ne l'est pas
    une seconde fois. Un échec n'est pas retenu : l'appareil peut la renvoyer si `retry` le permet."""
    if not isinstance(ops, list) or len(ops) > MAX_OPS:
        raise ValueError(f"ops must be a list of at most {MAX_OPS} actions")
    applied: dict[str, float] = record.setdefault("applied", {})
    now = clock()
    for op_id in [key for key, at in applied.items() if at < now - APPLIED_SECONDS]:
        del applied[op_id]
    results = []
    for op in ops:
        op_id = op.get("id") if isinstance(op, dict) else None
        if not isinstance(op_id, str) or not OP_ID.fullmatch(op_id):
            results.append({"id": op_id if isinstance(op_id, str) else None, "status": "failed",
                            "error": "invalid", "retry": False})
            continue
        if op_id in applied:
            results.append({"id": op_id, "status": "duplicate"})
            continue
        try:
            await perform(op)
        except OpFailed as exc:
            results.append({"id": op_id, "status": "failed", "error": exc.error, "retry": exc.retry})
            continue
        applied[op_id] = now
        results.append({"id": op_id, "status": "applied"})
    return results


# ── Appareils ────────────────────────────────────────────────────────────────


class Devices:
    """Une fiche chiffrée par association : `devices/<id>.enc`. Le jeton n'y est que par son empreinte.

    Plusieurs fiches peuvent porter le même identifiant d'appareil (deux comptes, ou une tentative
    d'association par un tiers) : chacune a son jeton, et aucune n'efface celle d'un autre compte."""

    def __init__(self, folder: Path, key: Fernet):
        self.folder, self.key = folder / "devices", key
        self.records: dict[str, dict] = {}
        for path in sorted(self.folder.glob("*.enc")) if self.folder.is_dir() else []:
            record = Vault(path, key).read()
            if record.get("token"):
                self.records[path.stem] = record
        self.sequence = Sequence(Vault(folder / "sequence.enc", key))

    def save(self, record: dict):
        # Une requête en cours garde la fiche d'un appareil oublié entre-temps : ne pas la réécrire,
        # son jeton reviendrait au prochain démarrage.
        if self.records.get(record["id"]) is not record:
            return
        Vault(self.folder / f"{record['id']}.enc", self.key).write(record)

    def by_token(self, token: str) -> dict | None:
        if not token:
            return None
        fingerprint = digest(token)
        return next((record for record in self.records.values()
                     if secrets.compare_digest(record["token"], fingerprint)), None)

    def of(self, email: str) -> list[dict]:
        return sorted((record for record in self.records.values() if record["email"] == email),
                      key=lambda record: record["paired_at"], reverse=True)

    def pair(self, device_id: str, email: str, clock: Callable[[], float] = time) -> str:
        """Crée la fiche et rend le jeton, qui n'est gardé nulle part en clair. Une ancienne association du
        même appareil au même compte disparaît : son jeton ne vaut plus rien."""
        for record in [r for r in self.records.values() if r["device_id"] == device_id and r["email"] == email]:
            self.forget(record["id"])
        token = secrets.token_urlsafe(32)
        record = {"id": secrets.token_hex(8), "device_id": device_id, "email": email, "token": digest(token),
                  "paired_at": clock(), "seen": None, "snapshots": [], "applied": {}}
        self.records[record["id"]] = record
        self.save(record)
        return token

    def forget(self, record_id: str):
        self.records.pop(record_id, None)
        (self.folder / f"{record_id}.enc").unlink(missing_ok=True)
