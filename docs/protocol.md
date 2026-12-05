# Device protocol

The bridge serves HTTP locally or HTTPS behind a reverse proxy. Firmware release images contain no server URL or credentials. All device endpoints except pairing start require `Authorization: Bearer <secret-or-token>`. JSON errors use HTTP status codes; clients must check status before parsing success data.

## Pairing

1. `POST /v1/pair` with `{"device_id":"my-sticky"}` returns `code`, `secret`, `expires_in` (600 seconds).
2. The owner signs into `/settings` and enters the code. Codes alone cannot claim a device token.
3. Poll `GET /v1/pair/my-sticky` with the pairing secret. Responses are `{"status":"pending",...}`, `{"status":"paired","token":"..."}`, or HTTP 404 for an expired/unknown attempt. The paired response is delivered once.
4. Store the token and use it for subsequent device requests. HTTP 401 means pair again.

The demo also supports `STICKY_DEMO_AUTOPAIR=N` for automated local tests. It is disabled by default; custom providers never auto-pair.

## Synchronization

`GET /v1/sync?since=VERSION` returns:

```json
{
  "version": 2,
  "full": false,
  "now": "2026-12-05T14:00:00+01:00",
  "tz": "Europe/Paris",
  "tasks": {"upserts": [{"key":"hello","title":"Hello","due":"2026-12-05","late":false,"importance":0,"selected":false,"done":true}], "deletes": []},
  "events": {"upserts": [], "deletes": []},
  "notes": {"upserts": [], "deletes": []}
}
```

Without a known `since`, `full` is true: replace all collections. Otherwise upsert by `key` (tasks/notes) or `id` (events), then delete listed identifiers. Versions are monotonically increasing and persisted. Three recent snapshots are retained per device; an older cursor receives a full snapshot.

Schemas are defined in `bridge/schema.py` and `firmware/src/model/model.h`:

| Entity | Required fields | Optional fields |
| --- | --- | --- |
| Task | `key`, `title` | `due` (ISO date or datetime), `late`, `importance` (0–4), `selected`, `done` |
| Event | `id`, `title`, `start`, `end` | `all_day`, `location`, `calendar` |
| Note | `key`, `title`, `text`, `updated` | — |

When changed or on full sync, `card` supplies contact fields and a vCard; `pictures` supplies `{id,name}` entries. Missing keys retain prior data. `card: null` selects the firmware's fictional fallback. Download a picture with `GET /v1/pictures/{id}`: exactly 48,000 bytes for a 480 × 800 bitmap, row-major, most significant bit first, 1 = white.

## Actions

`POST /v1/ops` accepts at most 100 operations:

```json
{"ops":[{"id":"unique-operation-1","op":"task.done","key":"hello","at":"2026-12-05T14:00:00+01:00"}]}
```

The response contains `results`: each has the same `id` and `status` = `applied`, `duplicate` or `failed`. A failure adds `error` and `retry`. The device drops successful/duplicate and non-retryable operations; it retains retryable failures. `task.reopen` sets the task to incomplete. IDs are deduplicated for 60 days; provider-side idempotency is still required across process crashes.

## Recordings

Identifiers are `DYYYYMMDD-HHMMSS` for a dictation or `MYYYYMMDD-HHMMSS` for a meeting.

- `GET /v1/recordings/{id}` returns `id`, `received` (bytes), `complete`, `status`. Unknown files start at zero.
- `PUT /v1/recordings/{id}?offset=N` sends at most 65,536 raw bytes from the current `received` offset.
- The first chunk requires `X-Kind: dictation|meeting`, `X-Started-At` (Unix seconds), `X-Total-Bytes`. Optional: `X-Duration-Ms`, `X-Planned-S`.
- A lost or out-of-order chunk returns HTTP 409 with the current `received`. Resume there; do not append duplicate bytes.
- HTTP 400 / 413 indicates invalid metadata, an oversized file/chunk or overflow. These are permanent errors.
- Once complete, `status` is `received`; the starter does not run transcription. Audio is isolated by account and device.

The firmware also understands an optional `transcribed: [recording_id,...]` sync field; a custom processing integration can emit it after creating the corresponding notes.

## Dashboard and health

`GET /health` reports version, commit and mode. `/settings` manages pairing, card, pictures and audio; forms use an HttpOnly session cookie and CSRF tokens. `/preview` reads from the same provider as the device. `/docs` exposes the FastAPI route documentation.
