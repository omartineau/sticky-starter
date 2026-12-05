# Build your application

## What runs where

This starter primarily shares a reusable **device front end**, with a working demo bridge. The device does not log in to Google or call a transcription API.

| Device firmware (included) | Bridge (included) | Your Mac / server integration (to build) |
| --- | --- | --- |
| Task list and local task actions | Snapshots, deltas and operation deduplication | Read/write tasks in your own service |
| Agenda and event display | Provider event schema and synchronization | Google Calendar OAuth, event retrieval, token refresh and calendar selection |
| Microphone, dictation and timed meeting recording | Resumable audio upload and encrypted storage | Speech-to-text, summaries and other audio processing |
| Inbox note list and detail; recording status | Provider note schema | Create notes from processed audio and return them in `read()` |
| Offline snapshot, pending actions and sleep | Reconnection / synchronization protocol | Application-specific behavior and conflict policies |

A meeting recording is an audio recording, not an automatically created calendar event. The demo notes are sample content, not transcripts. You can run your integration on a Mac alongside the bridge or host it on another server; no native Mac application is supplied.

## Replace the provider

The bridge owns device pairing, authentication, synchronization, deduplication and recording storage. A provider owns application data and actions. Its methods are asynchronous:

```python
from store import OpFailed

class MyProvider:
    async def read(self, account, now):
        return {
            "tasks": [{"key": "water", "title": "Water the plants", "due": now.date().isoformat(), "done": False}],
            "events": [],
            "notes": [],
        }

    async def perform(self, account, op):
        if op["op"] not in ("task.done", "task.reopen"):
            raise OpFailed("unsupported", retry=False)
        # Await your service's API here. Use op['id'] as its idempotency key.
        # Raise OpFailed('unavailable', retry=True) for a temporary outage.
        raise OpFailed("not_implemented", retry=False)

def create(*, folder, secret):
    return MyProvider()
```

Save this as `bridge/my_provider.py`. Set a password in your shell, then start the server:

```sh
export STICKY_ADMIN_PASSWORD='choose-a-long-password'
STICKY_PROVIDER=my_provider:create uv run uvicorn service:create_app --factory --host 0.0.0.0 --port 8090
```

`providers/example.py` is a runnable version of this pattern. The `Provider` protocol lives in `providers/__init__.py`; `schema.py` validates snapshots. The supplied bridge has one dashboard owner (`owner@sticky.local`). That account is an internal scope identifier, not an external email login. Adding multiple users requires implementing your own authentication and account routing.

Return the **complete current snapshot**, not a delta. The bridge computes deltas for each device. Use stable keys; renaming an item's key is a deletion and insertion. Dates use ISO 8601; timed events must include an offset. Notes contain plain text, at most 4,000 characters each. Use timeouts and asynchronous HTTP clients for remote APIs. Avoid blocking file/network work in provider methods; offload expensive synchronous work with `asyncio.to_thread`.

The bridge remembers successful operation IDs for 60 days. This handles duplicate deliveries during normal operation. It is not a distributed transaction: if a remote write succeeds and the process crashes before saving the receipt, the action can be retried. Make remote actions idempotent and pass through the operation ID. Setting `done=true` is safer than toggling state.

The demo uses a persistent encrypted `Vault`, so completed tasks survive restarts. A provider can use the same storage helper or a database. Keep API keys in environment variables, never in firmware or source files.

## Connect a calendar

The agenda already renders the provider's `events`. To connect Google Calendar, implement authorization and event retrieval in your server-side provider, then map results to the event fields in `schema.py`: a stable `id`, `title`, ISO `start` and `end`, `all_day`, `location` and `calendar`. Keep OAuth credentials and refreshed tokens on the server. Choose which calendars and date window to include, and handle pagination, API errors and recurring instances in that integration.

The starter has no Google Calendar connector or OAuth flow. Its agenda is a display; calendar editing and any audio-to-calendar workflow need their own actions and server implementation. Events cached on the Sticky remain readable offline but cannot acquire new server changes until the next successful sync.

## Add or change screens

`firmware/src/main.cpp` initializes hardware, loads the saved snapshot and starts the UI and network task. The UI never waits for a network request. Its input handlers enqueue actions; the network task sends them later.

- Change branding in `firmware/src/app_config.h` and fallback contact data in `ui/card_content.h`.
- Edit the example's `ui/screens.cpp` to change labels, menus and layouts. Current device labels are French. Inter fonts include common Latin glyphs; other scripts need appropriate font assets.
- Change `model/model.h` and its parser, then the provider schema/protocol, when introducing new entity types.
- Add new operation kinds to both the firmware queue and your provider's `perform()` implementation.
- Keep calls to LVGL on the UI task and guard shared model access with `model::lock()` / `unlock()`.
- E-paper refreshes are comparatively slow: update changed content and avoid animations.

The device's clock uses the POSIX timezone in `net/net.cpp` (`CET-1CEST,M3.5.0,M10.5.0/3` by default). For another timezone, update it and configure the server's IANA `STICKY_TZ` to match. The server's `tz` field alone does not change the device timezone in this version. Sleep and nightly synchronization rules live in `power/power_mode.cpp`.

## Audio processing

The microphone writes mono Ogg Opus at 16 kHz, with resumable uploads to the bridge. The example deliberately has no transcription service dependency.

An integration can iterate `Recordings.of(account)`, select completed records, read decrypted chunks with `Recordings.audio(account, device_id, id)`, and create a note through its application API. Run processing in a separate worker or an explicit application lifecycle task. Key jobs by `(account, device_id, recording_id)`, persist progress, and make note creation idempotent. Return created notes in the next provider snapshot. For a device-side "processed" state, implement the protocol's optional `transcribed` list as well; the starter bridge does not currently emit it.

Do not process partial uploads. Audio is an arbitrary uploaded file until your processor validates it. The bridge accepts up to 64 MiB per recording in chunks of at most 64 KiB.

## Sleep and battery

The default policy in `firmware/src/power/power_mode.cpp` is:

- On battery, sleep after 3 minutes without interaction, or 30 seconds with the contact card in front. Automatic sleep waits while recording, uploading audio or setting up Wi-Fi.
- A top-button click requests sleep immediately, including while connected to USB. Sleep is refused while recording.
- Keep the selected screen, contact card or uploaded picture on the e-paper, with a band showing the last synchronization and battery charge. Turn off Wi-Fi and touch sampling; retain RAM in light sleep.
- Wake on a button, reconnect and sync. The wake-up press is consumed. A timer also wakes for synchronization every 30 minutes, deferring night wakes until 07:00 between 23:00 and 07:00 in the device timezone.
- Show a low-battery warning so a retained e-paper image is not mistaken for a responsive device when the battery runs out.

The maintainer's informal estimate is **roughly two weeks using sleep without recording**. There is no controlled battery benchmark for this starter release. Recording duration, wireless conditions, synchronization frequency, screen refreshes, hardware and battery condition all change runtime; measure your own application's workload. The documentation video only illustrates the sleep screen and does not measure power consumption.

## Keep the hardware foundations

The board, display, touch, buttons, battery, sound, storage, Wi-Fi and recording modules can be reused independently of the productivity demo. There is no binary plugin ABI: applications are linked into a normal ESP-IDF firmware. Start by changing the provider, then change on-device UI when your application needs a different interaction model.
