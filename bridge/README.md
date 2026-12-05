# Bridge

```sh
uv sync --frozen
uv run uvicorn service:create_app --factory --host 0.0.0.0 --port 8090
```

Open http://localhost:8090/settings. This starts the local fictional demo. A private encryption key is generated in `data/.secret-key`; back up it and `data/` together. Use a single process / worker.

Set `STICKY_PROVIDER=your_module:create` and `STICKY_ADMIN_PASSWORD` for your own integration. See [the extension guide](../docs/extending.md), [protocol](../docs/protocol.md) and [.env.example](.env.example).

Run checks with `uv run pytest`. All tests use temporary storage and fictional data. No external application account is needed.
