"""La carte de visite de chaque compte : saisie sur la page de réglages, envoyée à l'appareil avec sa vCard,
que l'appareil affiche en QR code. Sans carte, l'appareil garde celle qu'il a en mémoire."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
import re
from time import time

from cryptography.fernet import Fernet

from state import Vault

FIELDS = ("first_name", "last_name", "title", "company", "phone", "email", "website")
LIMITS = {"first_name": 60, "last_name": 60, "title": 80, "company": 80, "phone": 30, "email": 120, "website": 300}
EMAIL = re.compile(r"[^@\s]+@[^@\s]+\.[^@\s]+")
PHONE = re.compile(r"\+?[0-9 ().-]{4,30}")
HOST = re.compile(r"[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+(:\d+)?([/?#]\S*)?")


def account(email: str) -> str:
    """L'empreinte d'un compte, pour nommer ses fichiers sans écrire l'adresse sur le disque."""
    return hashlib.sha256(("account:" + email).encode()).hexdigest()[:32]


def e164(phone: str, country: str = "33") -> str:
    """Le numéro au format international : `06 00 00 00 00` donne `+33600000000`. Un numéro qui commence
    par un seul zéro est pris pour un numéro national ; vide s'il n'y a aucun chiffre."""
    digits = re.sub(r"\D", "", phone)
    if not digits:
        return ""
    if phone.strip().startswith("+"):
        return "+" + digits
    if digits.startswith("00"):
        return "+" + digits[2:]
    if digits.startswith("0"):
        return f"+{country}{digits[1:]}"
    return digits


def sites(website: str) -> list[str]:
    """Une ou plusieurs adresses, séparées par des espaces ou des virgules ; `https://` est ajouté s'il manque."""
    found = []
    for item in re.split(r"[\s,]+", website.strip()):
        if item and not re.match(r"https?://", item, re.IGNORECASE):
            item = "https://" + item
        if item:
            found.append(item)
    return found


def escape(value: str) -> str:
    return (value.replace("\\", "\\\\").replace(";", "\\;").replace(",", "\\,")
            .replace("\r\n", "\\n").replace("\n", "\\n"))


def vcard(card: dict) -> str:
    """vCard 3.0, lignes terminées par CRLF. Les champs vides sont omis, sauf N et FN que la norme exige."""
    first, last = card.get("first_name", ""), card.get("last_name", "")
    lines = ["BEGIN:VCARD", "VERSION:3.0", f"N:{escape(last)};{escape(first)};;;",
             f"FN:{escape(' '.join(part for part in (first, last) if part))}"]
    if card.get("company"):
        lines.append(f"ORG:{escape(card['company'])}")
    if card.get("title"):
        lines.append(f"TITLE:{escape(card['title'])}")
    if number := e164(card.get("phone", "")):
        lines.append(f"TEL;TYPE=CELL:{number}")
    if card.get("email"):
        lines.append(f"EMAIL:{escape(card['email'])}")
    lines += [f"URL:{escape(url)}" for url in sites(card.get("website", ""))]
    lines.append("END:VCARD")
    return "\r\n".join(lines) + "\r\n"


def clean(form: dict) -> dict | None:
    """Les champs d'un formulaire, vérifiés. `None` si tout est vide (retour à la carte de l'appareil) ;
    `ValueError` avec le nom du champ fautif sinon."""
    card = {name: " ".join(str(form.get(name, "")).split()) for name in FIELDS}
    if not any(card.values()):
        return None
    for name, value in card.items():
        if len(value) > LIMITS[name]:
            raise ValueError(name)
    if not card["first_name"] and not card["last_name"]:
        raise ValueError("first_name")
    if card["email"] and not EMAIL.fullmatch(card["email"]):
        raise ValueError("email")
    if card["phone"] and not (PHONE.fullmatch(card["phone"]) and len(re.sub(r"\D", "", card["phone"])) >= 4):
        raise ValueError("phone")
    urls = sites(card["website"])
    if any(not HOST.fullmatch(re.sub(r"^https?://", "", url, flags=re.IGNORECASE)) for url in urls):
        raise ValueError("website")
    card["website"] = " ".join(urls)
    return card


def payload(card: dict | None) -> dict | None:
    """Ce que reçoit l'appareil : les champs, et la vCard pour le QR code."""
    if card is None:
        return None
    return {name: card.get(name, "") for name in FIELDS} | {"vcard": vcard(card)}


def fingerprint(card: dict | None) -> str:
    """L'empreinte de ce que reçoit l'appareil ; vide sans carte."""
    if card is None:
        return ""
    return hashlib.sha256(json.dumps(payload(card), sort_keys=True).encode()).hexdigest()


class Cards:
    """Une carte chiffrée par compte : `cards/<empreinte du compte>.enc`."""

    def __init__(self, folder: Path, key: Fernet):
        self.folder, self.key = folder / "cards", key

    def _vault(self, email: str) -> Vault:
        return Vault(self.folder / f"{account(email)}.enc", self.key)

    def known(self, email: str) -> bool:
        """Vrai dès que le compte a enregistré sa carte, même vide."""
        return self._vault(email).exists()

    def get(self, email: str) -> dict | None:
        stored = self._vault(email).read()
        card = {name: stored.get(name, "") for name in FIELDS}
        return card if any(card.values()) else None

    def save(self, email: str, card: dict | None, clock=time):
        """Une carte vide est gardée comme telle : elle remplace aussi la carte de démonstration."""
        self._vault(email).write({name: (card or {}).get(name, "") for name in FIELDS} | {"updated": clock()})
