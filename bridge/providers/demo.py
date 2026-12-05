"""Fictional data, persisted task actions, no external accounts or network calls."""
from datetime import datetime, timedelta
from pathlib import Path
from state import Vault, cipher
from store import OpFailed


class DemoProvider:
    card = {"first_name": "Alex", "last_name": "Maker", "title": "Building small tools",
            "company": "Example Studio", "email": "alex@example.com", "website": "https://example.com"}
    tasks = (
        ("hello", "Welcome! Tap the checkbox to complete this task"),
        ("offline", "Disconnect Wi-Fi and try completing a task offline"),
        ("provider", "Connect your own service with a Python provider"),
        ("voice", "Hold the voice button to record a short memo"),
    )

    def __init__(self, folder: Path, secret: str):
        self.vault = Vault(folder / "demo.enc", cipher(secret))
        self.done = self.vault.read()

    async def read(self, account: str, now: datetime) -> dict:
        today = now.date().isoformat()
        begin = now.replace(hour=14, minute=0, second=0, microsecond=0)
        return {
            "tasks": [{"key": key, "title": title, "due": today, "done": bool(self.done.get(key)),
                       "importance": 2 if key == "hello" else 0} for key, title in self.tasks],
            "events": [{"id": "workshop", "title": "Build something small", "start": begin.isoformat(),
                        "end": (begin + timedelta(hours=1)).isoformat(), "calendar": "Demo", "location": "Your desk"}],
            "notes": [{"key": "getting-started", "title": "Your application starts here", "updated": today,
                       "text": "Swipe down to open the menu. Try Tasks, Agenda, Card and Inbox.\n\n"
                               "The server supplies this text through providers/demo.py. Replace the provider "
                               "to connect your own application.\n\n"
                               "The firmware keeps the last snapshot and queued task actions on flash, so "
                               "the screen remains useful without Wi-Fi. Recordings upload when you reconnect. "
                               "This demo stores audio locally and does not send it to a transcription service."}],
        }

    async def perform(self, account: str, op: dict) -> None:
        if op.get("op") not in ("task.done", "task.reopen"):
            raise OpFailed("unsupported", False)
        if op.get("key") not in {key for key, _ in self.tasks}:
            raise OpFailed("unknown_task", False)
        self.done[op["key"]] = op["op"] == "task.done"
        self.vault.write(self.done)
