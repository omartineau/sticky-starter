# Architecture

The firmware boots in this order: power latch and charger, shared buses, battery, NVS and LittleFS, display, microSD, touch and buttons, audio, saved application state, UI, network and power management.

The UI is a single LVGL task. It renders from a shared model and rebuilds when model/network/clock state changes. A task action updates the local model and persists an operation in `ops.json`; no network call blocks input. The network task pairs, sends queued actions, downloads a full snapshot or delta, fetches missing pictures and resumes audio uploads. A failed request retains the last usable screen and data.

The Python bridge keeps pairing attempts in memory, encrypted device state on disk, a persistent global version sequence and three snapshots per device. It asks a provider for the complete application state, validates it and computes the change since the device's last version. Device tokens are stored as hashes. The local dashboard manages the same owner's devices and content; it is not a multi-tenant identity service.

Audio uploads append independently encrypted AES-GCM chunks. Metadata records the valid length; an incomplete append caused by a crash is truncated before the next write. This allows resuming without rewriting all audio. Recordings are scoped by owner, device and recording ID.

The Wi-Fi portal stores network credentials and the server origin on the device. No Wi-Fi password, service key, production hostname or device token is embedded in a release build. Server API keys belong in the provider's runtime environment. Server storage encryption does not protect device flash or microSD files.

Boundaries for reuse:

- **Hardware:** board, display, input, battery and sound modules.
- **Device services:** Wi-Fi portal, HTTP client, storage, audio and sleep.
- **Example application:** tasks, agenda, notes, card and related screens.
- **Server application:** provider methods behind the reusable device protocol.

This first extraction retains the proven example structure rather than introducing a generalized app scheduler or dynamic module loader. The documented provider boundary is the main extension point; internal firmware APIs can evolve.
