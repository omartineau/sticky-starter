"""Les images d'écran de veille de chaque compte : envoyées sur la page de réglages, converties au format de
l'écran du Sticky, puis servies à l'appareil.

L'écran fait 480 × 800 points, en portrait, noirs ou blancs. Toute image est donc redressée selon son
orientation EXIF, recadrée au centre à ces proportions, réduite, puis tramée (Floyd-Steinberg) : les gris
deviennent des semis de points. L'appareil reçoit 48 000 octets, une ligne après l'autre, un bit par point,
le bit de poids fort à gauche, 1 pour le blanc.

Une image chiffrée par fichier : `pictures/<empreinte du compte>/<id>.enc`, où `id` est l'empreinte des
points, si bien que la même image envoyée deux fois n'en fait qu'une."""

from __future__ import annotations

import base64
import hashlib
import io
from pathlib import Path
import re
from time import time

from cryptography.fernet import Fernet
from PIL import Image, ImageOps, UnidentifiedImageError

from card import account
from state import Vault

WIDTH, HEIGHT = 480, 800
BYTES = WIDTH * HEIGHT // 8
LIMIT = 8  # images par compte
MAX_UPLOAD = 8 * 1024 * 1024
MAX_PIXELS = 40_000_000  # une photo de téléphone en fait 12 à 50 millions
PICTURE_ID = re.compile(r"[0-9a-f]{16}")
NAME_LENGTH = 40


class Refused(ValueError):
    """L'envoi n'est pas une image lisible, ou il y en a déjà trop : le message dit lequel."""


def convert(data: bytes) -> bytes:
    """Les points de l'image au format de l'écran. `Refused` si ce n'est pas une image lisible."""
    try:
        with Image.open(io.BytesIO(data)) as source:
            if source.width * source.height > MAX_PIXELS:
                raise Refused("too_large")
            image = ImageOps.exif_transpose(source)
            if image.mode in ("RGBA", "LA", "P"):
                # La transparence devient du blanc, comme le papier.
                image = image.convert("RGBA")
                white = Image.new("RGBA", image.size, "white")
                image = Image.alpha_composite(white, image)
            image = ImageOps.fit(image.convert("L"), (WIDTH, HEIGHT), Image.Resampling.LANCZOS)
            image = ImageOps.autocontrast(image, cutoff=1)
            return image.convert("1", dither=Image.Dither.FLOYDSTEINBERG).tobytes()
    except Refused:
        raise
    except (UnidentifiedImageError, OSError, ValueError, Image.DecompressionBombError):
        raise Refused("unreadable") from None


def png(bits: bytes) -> bytes:
    """L'aperçu de la page de réglages : exactement ce que montrera l'écran."""
    output = io.BytesIO()
    Image.frombytes("1", (WIDTH, HEIGHT), bits).save(output, "PNG", optimize=True)
    return output.getvalue()


def clean_name(filename: str) -> str:
    """Le nom montré sur l'appareil : celui du fichier, sans dossier ni extension, en une ligne courte."""
    stem = re.split(r"[\\/]", filename or "")[-1].rsplit(".", 1)[0]
    text = " ".join(re.sub(r"[\x00-\x1f\x7f]", " ", stem).split())
    return (text[:NAME_LENGTH].rstrip() or "Image")


class Pictures:
    def __init__(self, folder: Path, key: Fernet):
        self.folder, self.key = folder / "pictures", key

    def _vault(self, email: str, picture_id: str) -> Vault:
        if not PICTURE_ID.fullmatch(picture_id):
            raise ValueError("Invalid picture id")
        return Vault(self.folder / account(email) / f"{picture_id}.enc", self.key)

    def of(self, email: str) -> list[dict]:
        """Les images d'un compte, de la plus ancienne à la plus récente : `id`, `name`, `created`."""
        folder = self.folder / account(email)
        found = [Vault(path, self.key).read() for path in folder.glob("*.enc")] if folder.is_dir() else []
        return sorted(({"id": item["id"], "name": item["name"], "created": item["created"]} for item in found if item),
                      key=lambda item: (item["created"], item["id"]))

    def add(self, email: str, filename: str, data: bytes, clock=time) -> dict:
        bits = convert(data)
        picture_id = hashlib.sha256(bits).hexdigest()[:16]
        known = self.of(email)
        existing = next((item for item in known if item["id"] == picture_id), None)
        if existing:
            return existing
        if len(known) >= LIMIT:
            raise Refused("too_many")
        record = {"id": picture_id, "name": clean_name(filename), "created": clock(),
                  "bits": base64.b64encode(bits).decode()}
        self._vault(email, picture_id).write(record)
        return {"id": picture_id, "name": record["name"], "created": record["created"]}

    def bits(self, email: str, picture_id: str) -> bytes | None:
        """Les 48 000 octets d'une image du compte, ou `None`."""
        if not PICTURE_ID.fullmatch(picture_id):
            return None
        stored = self._vault(email, picture_id).read()
        return base64.b64decode(stored["bits"]) if stored else None

    def forget(self, email: str, picture_id: str) -> bool:
        if not PICTURE_ID.fullmatch(picture_id):
            return False
        path = self._vault(email, picture_id).path
        existed = path.exists()
        path.unlink(missing_ok=True)
        return existed

    def payload(self, email: str) -> list[dict]:
        """Ce que reçoit l'appareil : la liste, qu'il complète en demandant les images qui lui manquent."""
        return [{"id": item["id"], "name": item["name"]} for item in self.of(email)]

    def fingerprint(self, email: str) -> str:
        """Change dès qu'une image est ajoutée ou retirée ; vide sans image."""
        ids = [item["id"] for item in self.of(email)]
        return hashlib.sha256(",".join(ids).encode()).hexdigest()[:16] if ids else ""
