"""Minimal custom provider. Select with STICKY_PROVIDER=providers.example:create."""
from store import OpFailed


class ExampleProvider:
    async def read(self, account, now):
        # Fetch from your API or database here. Return a complete snapshot.
        return {"tasks": [], "events": [], "notes": [{
            "key": "example", "title": "Your service is connected", "updated": now.date().isoformat(),
            "text": "Edit bridge/providers/example.py to supply your own data.",
        }]}

    async def perform(self, account, op):
        # Forward task.done / task.reopen to your service. For retryable failures:
        # raise OpFailed("temporarily_unavailable", True)
        raise OpFailed("unsupported", False)


def create(*, folder, secret):
    return ExampleProvider()
