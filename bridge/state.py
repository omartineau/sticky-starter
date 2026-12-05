"""Ce qui survit aux redémarrages : des fichiers chiffrés sur le volume, remplacés d'un seul geste."""

from __future__ import annotations

import base64
import hashlib
import json
import os
from pathlib import Path
import tempfile

from cryptography.fernet import Fernet, InvalidToken


def cipher(secret: str) -> Fernet:
    """La clé dérivée de STICKY_SECRET_KEY : la même pour tous les fichiers du dossier de données."""
    return Fernet(base64.urlsafe_b64encode(hashlib.sha256(b"sticky-bridge-v1\0" + secret.encode()).digest()))


class Vault:
    def __init__(self, path: Path, key: Fernet):
        self.path, self.key = path, key

    def exists(self) -> bool:
        return self.path.exists()

    def read(self) -> dict:
        if not self.path.exists():
            return {}
        try:
            return json.loads(self.key.decrypt(self.path.read_bytes()))
        except (InvalidToken, ValueError) as exc:
            raise ValueError(f"Cannot decrypt {self.path.name}; restore STICKY_SECRET_KEY") from exc

    def write(self, data: dict):
        self.path.parent.mkdir(parents=True, exist_ok=True)
        encrypted = self.key.encrypt(json.dumps(data).encode())
        with tempfile.NamedTemporaryFile(dir=self.path.parent, delete=False) as output:
            temporary = Path(output.name)
            try:
                os.chmod(temporary, 0o600)
                output.write(encrypted)
                output.flush()
                os.fsync(output.fileno())
                os.replace(temporary, self.path)
            finally:
                temporary.unlink(missing_ok=True)
