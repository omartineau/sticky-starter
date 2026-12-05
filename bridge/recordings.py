"""Les enregistrements envoyés par l'appareil (dictées et réunions), reçus par morceaux et repris après une coupure.

Chaque enregistrement a deux fichiers dans `recordings/<compte>/<appareil>/`, où compte et appareil sont des
empreintes : deux comptes, ou deux appareils, peuvent donc utiliser le même identifiant sans se croiser.

- `<id>.enc` : la fiche, chiffrée comme le reste (`Vault`) ;
- `<id>.audio` : le son, chiffré morceau par morceau en AES-GCM. Chaque morceau reçu devient un bloc
  `longueur (4 octets) | nonce (12) | chiffré + étiquette (16)`, ajouté en fin de fichier. Le fichier n'est
  jamais réécrit, ce qui convient à un envoi qui reprend où il s'était arrêté.

La fiche dit combien d'octets du fichier sont valides (`stored`). Un bloc écrit mais pas encore compté dans la
fiche (arrêt brutal entre les deux) est coupé à l'ajout suivant, et ignoré à la lecture."""

from __future__ import annotations

import hashlib
import os
from pathlib import Path
import re
import secrets
import struct
from time import time
from typing import Iterator

from cryptography.fernet import Fernet
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

from card import account
from state import Vault

RECORDING_ID = re.compile(r"[DM]\d{8}-\d{6}")
KINDS = {"D": "dictation", "M": "meeting"}
MAX_CHUNK = 64 * 1024
MAX_BYTES = 64 * 1024 * 1024  # une réunion de deux heures fait environ 18 Mo
HEADER = struct.Struct(">I")
NONCE = 12


def audio_key(secret: str) -> AESGCM:
    """Une clé à part pour le son, dérivée de STICKY_SECRET_KEY comme celle des fiches."""
    return AESGCM(hashlib.sha256(b"sticky-bridge-audio-v1\0" + secret.encode()).digest())


def device_folder(device_id: str) -> str:
    return hashlib.sha256(("device:" + device_id).encode()).hexdigest()[:32]


class Mismatch(Exception):
    """L'offset envoyé n'est pas la fin de ce qui est reçu : l'appareil doit reprendre à `received`."""

    def __init__(self, meta: dict):
        super().__init__("offset mismatch")
        self.meta = meta


class Recordings:
    def __init__(self, folder: Path, key: Fernet, secret: str):
        self.folder, self.key, self.aead = folder / "recordings", key, audio_key(secret)

    def _paths(self, email: str, device_id: str, recording_id: str) -> tuple[Path, Path]:
        if not RECORDING_ID.fullmatch(recording_id):
            raise ValueError("Invalid recording id")
        base = self.folder / account(email) / device_folder(device_id)
        return base / f"{recording_id}.enc", base / f"{recording_id}.audio"

    def _aad(self, email: str, device_id: str, recording_id: str, offset: int) -> bytes:
        # Un bloc ne se déplace ni d'un fichier à l'autre ni à une autre place du même fichier.
        return f"{account(email)}/{device_folder(device_id)}/{recording_id}@{offset}".encode()

    def get(self, email: str, device_id: str, recording_id: str) -> dict | None:
        meta_path, _ = self._paths(email, device_id, recording_id)
        return Vault(meta_path, self.key).read() or None

    def append(self, email: str, device_id: str, recording_id: str, offset: int, chunk: bytes,
               info: dict | None = None, clock=time) -> dict:
        """Ajoute `chunk` à l'octet `offset`. `info` (kind, started_at, duration_ms, planned_s, total) n'est lu
        qu'à la création. Lève `Mismatch` si `offset` n'est pas la fin de ce qui est reçu."""
        meta_path, audio_path = self._paths(email, device_id, recording_id)
        vault = Vault(meta_path, self.key)
        meta = vault.read()
        if not meta:
            if offset != 0:
                raise Mismatch({"id": recording_id, "received": 0, "complete": False})
            if info is None:
                raise ValueError("Recording headers required on the first chunk")
            meta = {"id": recording_id, "device_id": device_id, **info, "received": 0, "stored": 0,
                    "complete": False, "status": "uploading", "created": clock(), "completed_at": None,
                    "note": None}
        if offset != meta["received"]:
            raise Mismatch(meta)
        if meta["received"] + len(chunk) > meta["total"]:
            raise OverflowError("Chunk goes beyond X-Total-Bytes")
        if chunk:
            nonce = secrets.token_bytes(NONCE)
            sealed = self.aead.encrypt(nonce, chunk, self._aad(email, device_id, recording_id, offset))
            block = HEADER.pack(len(sealed)) + nonce + sealed
            audio_path.parent.mkdir(parents=True, exist_ok=True)
            descriptor = os.open(audio_path, os.O_RDWR | os.O_CREAT, 0o600)
            with os.fdopen(descriptor, "r+b") as output:
                output.truncate(meta["stored"])
                output.seek(meta["stored"])
                output.write(block)
                output.flush()
                os.fsync(output.fileno())
            meta["received"] += len(chunk)
            meta["stored"] += len(block)
        if meta["received"] == meta["total"] and not meta["complete"]:
            meta.update(complete=True, status="received", completed_at=clock())
        vault.write(meta)
        return meta

    def update(self, email: str, device_id: str, recording_id: str, **fields) -> dict | None:
        """Complète la fiche d'un enregistrement (transcription, note, erreur) ; `None` s'il n'existe pas."""
        meta_path, _ = self._paths(email, device_id, recording_id)
        vault = Vault(meta_path, self.key)
        meta = vault.read()
        if not meta:
            return None
        meta.update(fields)
        vault.write(meta)
        return meta

    def audio(self, email: str, device_id: str, recording_id: str) -> Iterator[bytes]:
        """Le son reçu jusqu'ici, déchiffré bloc par bloc."""
        meta = self.get(email, device_id, recording_id) or {}
        _, audio_path = self._paths(email, device_id, recording_id)
        remaining, offset = meta.get("stored", 0), 0
        with open(audio_path, "rb") as source:
            while remaining > 0:
                (length,) = HEADER.unpack(source.read(HEADER.size))
                nonce, sealed = source.read(NONCE), source.read(length)
                chunk = self.aead.decrypt(nonce, sealed, self._aad(email, device_id, recording_id, offset))
                offset += len(chunk)
                remaining -= HEADER.size + NONCE + length
                yield chunk

    def of(self, email: str) -> list[dict]:
        """Les enregistrements d'un compte, tous appareils confondus, du plus récent au plus ancien."""
        folder = self.folder / account(email)
        found = [Vault(path, self.key).read() for path in folder.glob("*/*.enc")] if folder.is_dir() else []
        return sorted((meta for meta in found if meta), key=lambda meta: (meta["started_at"], meta["id"]), reverse=True)
