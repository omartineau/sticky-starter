"""Application boundary: implement read() and perform(), keep the device API."""
from datetime import datetime
from importlib import import_module
from pathlib import Path
from typing import Protocol


class Provider(Protocol):
    async def read(self, account: str, now: datetime) -> dict:
        """Return a complete snapshot matching schema.Snapshot."""
        ...

    async def perform(self, account: str, op: dict) -> None:
        """Apply an action, or raise store.OpFailed(error, retry=...).

        Use op['id'] as an idempotency key for remote writes. The bridge's
        deduplication cannot cover a crash between a remote write and its save.
        """
        ...


def load_provider(spec: str, folder: Path, secret: str) -> Provider:
    if spec == "demo":
        from providers.demo import DemoProvider
        return DemoProvider(folder, secret)
    module, separator, name = spec.partition(":")
    if not separator or not module or not name:
        raise ValueError("STICKY_PROVIDER must be demo or a module:factory")
    factory = getattr(import_module(module), name)
    provider = factory(folder=folder, secret=secret)
    if not callable(getattr(provider, "read", None)) or not callable(getattr(provider, "perform", None)):
        raise TypeError("A provider must implement read() and perform()")
    return provider
