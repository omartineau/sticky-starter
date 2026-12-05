# Sticky Starter

Build your own small application for the **Seeed reTerminal Sticky**: a touchscreen e-paper device with Wi-Fi, buttons, a microphone and a battery.

A flashable starter for a quiet desk companion: **synchronized or offline tasks, an agenda, an Inbox, voice capture and battery-saving sleep**. Fork the device front end and connect it to your own application through the included Python demo server.

## On the Sticky

| Feature | What you can do |
| --- | --- |
| **Tasks** | Read priorities and due dates; tap to complete or reopen a task. |
| **Synchronized / offline** | Keep the latest tasks, events and notes on the device. Task changes apply immediately and queue for synchronization when the server is reachable again. Snapshots and queued actions survive restarts. |
| **Agenda** | Browse events from your provider, with a daily timeline and the current meeting highlighted. |
| **Inbox & voice notes** | Read provider notes, hold the top button to dictate, and see recordings waiting to be sent or processed. |
| **Meeting recording** | Choose a duration, record while using other screens, and stop manually or at the time limit. Audio saves locally, with resumable uploads to the server. |
| **Sleep** | Automatic sleep on battery or one-button sleep; Wi-Fi and touch switch off while the e-paper keeps the screen, a contact card or your chosen picture. Buttons wake the device. |
| **Contact card** | Display a personal card and a scannable vCard QR code, including during sleep. |

**Bring your own integrations.** The firmware supplies the device experience; the bridge supplies pairing, synchronization, queued actions and audio storage. **Google Calendar integration, speech-to-text, meeting summaries and automatically turning recordings into Inbox notes are not included.** Implement those in your provider / processing service running on your Mac or another server. The demo uses fictional tasks, events and notes. [See the integration boundaries](docs/extending.md#what-runs-where).

**Battery life:** the maintainer estimates roughly **two weeks** from informal use of the sleep system **without recording**. This is not a measured benchmark or a guaranteed runtime. Wi-Fi conditions, wake frequency, refreshes and audio use affect the result. By default, battery sleep starts after 3 minutes idle (30 seconds on the contact card), with periodic sync wakes every 30 minutes and a quiet period from 23:00 to 07:00. [Sleep behavior and limits](docs/extending.md#sleep-and-battery).

## See the device interface

![Device UI walkthrough: tasks, offline use, agenda, voice notes, meetings and sleep](docs/media/demo.gif)

Large, readable views of the **actual LVGL firmware screens**, rendered on a computer with fictional data. The walkthrough starts with everyday device use; Wi-Fi and pairing come last. It is not a camera recording of the physical panel, and does not demonstrate microphone quality, radio behavior or battery life. The device UI currently uses French labels; the captions and documentation are in English.

**[Watch the MP4](docs/media/demo.mp4)** · [Device screenshots and capture method](docs/media/README.md) · [Server dashboard walkthrough](docs/media/bridge-demo.mp4)

**[Download a firmware release](https://github.com/omartineau/sticky-starter/releases)** · [Build your application](docs/extending.md) · [Device protocol](docs/protocol.md) · [Hardware](docs/hardware.md)

## Included foundations

- ESP-IDF / PlatformIO firmware for ESP32-S3, 32 MB flash and 8 MB PSRAM.
- 480 × 800 portrait interface using LVGL; SSD1677 / SSD2677 display drivers and GT911 touch.
- Wi-Fi setup from a phone, remembered networks and a runtime server address. The same release binary works with your own bridge.
- Manual device pairing, per-device tokens, encrypted server storage, a local dashboard and a browser demo.
- Python `read()` / `perform()` extension points, an example provider, tests, and firmware release automation.
- Backup, restore and flash tools, plus an optional browser installer in each firmware bundle.

```mermaid
flowchart LR
    A[Your service or database] <--> B[Python provider]
    B <--> C[Bridge: pairing, sync, actions, audio]
    C <-->|Wi-Fi / HTTP or HTTPS| D[Sticky: display, touch, offline state]
```

No cloud account is required. The demo makes no application-service calls; Wi-Fi time synchronization uses NTP. Audio stays on your server unless you add a processing integration.

## Quick start

### 1. Run the server and try the demo

Install [uv](https://docs.astral.sh/uv/getting-started/installation/) and Python 3.12 or newer:

```sh
git clone https://github.com/omartineau/sticky-starter.git
cd sticky-starter
cd bridge
uv sync --frozen
uv run uvicorn service:create_app --factory --host 0.0.0.0 --port 8090
```

Open **http://localhost:8090/settings**, choose **Open dashboard**, then **Open live demo**. Complete a task; the same provider supplies the Sticky.

The default demo is intended for a trusted local network. For password protection, set `STICKY_ADMIN_PASSWORD` before starting the server. Custom providers require a password of at least 12 characters. For remote use, put the bridge behind HTTPS and set `STICKY_PUBLIC_URL` to that HTTPS origin. Run **one bridge process / worker**: pairing state, device records and locks are held in memory.

A fresh installation generates `bridge/data/.secret-key`. Keep it with a backup of `bridge/data`: losing or replacing it makes existing server data unreadable. Environment variables are listed in [bridge/.env.example](bridge/.env.example); this file is an example, not automatically loaded.

Alternatively, from the repository root:

```sh
docker compose up --build
```

### 2. Back up your Sticky

Use a USB data cable. Identify the WCH CH343 serial port (`1A86:55D3`), commonly `/dev/cu.usbmodem…` on macOS, `/dev/ttyACM0` on Linux, or `COM…` on Windows. Do not select another ESP32 attached to your computer.

From the repository root:

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements-dev.txt
.venv/bin/python scripts/device.py backup --port /dev/cu.usbmodemXXXX
```

On Windows, use `.venv\Scripts\python.exe` instead of `.venv/bin/python`. Backups contain the entire 32 MB flash, including credentials and private data; `backups/` is excluded from Git. A backup is complete only after verification and creation of `SHA256SUMS` and `manifest.json`. See [flashing and recovery](docs/flashing.md).

### 3. Install the firmware

Download and extract the release bundle, or build it yourself:

```sh
.venv/bin/pio run -d firmware
.venv/bin/python scripts/package_firmware.py
.venv/bin/python scripts/device.py flash --port /dev/cu.usbmodemXXXX \
  --image dist/sticky-starter/sticky-starter.bin --erase
```

Use a **clean install** (`--erase`) when coming from another firmware. It replaces the existing application and its saved data. Subsequent starter updates can omit `--erase` to keep settings and data. The installer checks the image checksum before writing.

### 4. Connect the device

The example firmware's interface is currently in French; documentation, server dashboard and sample content are in English.

1. Swipe down to open the menu → **Configuration** → **Ajouter un réseau**.
2. Scan the Wi-Fi QR code on the Sticky. If the setup page does not open, visit `http://192.168.4.1`.
3. Set **Serveur de l’application** to your computer's **LAN address**, e.g. `http://192.168.1.10:8090`. Use an HTTP(S) origin without a path. Save; the device restarts.
4. Open **Ajouter un réseau** again and use the portal to join your Wi-Fi network. The Sticky and server must be able to reach each other. `localhost` on the Sticky is not your computer.
5. Enter the six-digit device code at `http://localhost:8090/settings` on your computer.

The server address is saved on the device, with no rebuild needed. In this initial version, moving a configured device to a different server requires a backup and clean install, so cached account data and recordings cannot silently cross services.

Tick a task, disconnect Wi-Fi, tick another, then reconnect and choose **Synchroniser**. Hold the voice button for a memo; find uploaded audio on the dashboard. Automatic transcription is not included.

## Without hardware

The dashboard demo works on its own. To exercise the actual device protocol, keep the server running and, in another terminal at the repository root, run:

```sh
python3 scripts/demo_client.py
```

Enter its pairing code in the dashboard. The client requests a snapshot, toggles a task, repeats the same operation to demonstrate deduplication, and requests a delta.

To render the actual device screens on your computer with fictional fixtures, use the [headless UI capture tool](scripts/ui_capture/README.md) that generates this repository's screenshots and video.

## Make it yours

Start with [docs/extending.md](docs/extending.md). Edit `bridge/providers/demo.py`, or implement `read(account, now)` and `perform(account, op)` and select your factory with `STICKY_PROVIDER=your_module:create`.

For a different on-device application, change `firmware/src/ui/screens.cpp` and the model while keeping the board, display, input, Wi-Fi, storage and power modules. This starter is source code you compile; it is not a dynamic plugin loader or a stable framework API.

| Directory | Purpose |
| --- | --- |
| `firmware/src/board`, `display`, `input`, `devices` | Hardware foundations |
| `firmware/src/net`, `store`, `power`, `audio` | Connectivity, persistence, sleep and recording |
| `firmware/src/model`, `ui` | Example application model and screens |
| `bridge/providers`, `schema.py` | Your service integration |
| `bridge/service.py`, `store.py`, `recordings.py` | Device protocol and server storage |
| `scripts`, `site` | Backup, release packaging, flash and demo client |
| `docs` | Hardware, architecture, protocol and extension guide |

## Development checks

```sh
cd bridge
uv run pytest
cd ..
python3 scripts/audit_licenses.py
c++ -std=c++17 -I firmware/src firmware/tests/bridge_url_test.cpp -o /tmp/sticky-url-test
/tmp/sticky-url-test
.venv/bin/pio run -d firmware
```

CI runs the server tests, host-side configuration checks, firmware build and release packaging. A version tag builds and publishes a firmware bundle.

## Scope and known limits

The initial target is the reTerminal Sticky, not arbitrary ESP32 boards. The published v0.1.0 firmware has been tested on one SSD1677 device: boot, display, touch navigation, Wi-Fi, pairing, synchronization and device task completion reaching the dashboard. See the [validation details](docs/flashing.md#validation-status). Audio, offline recovery, battery lifetime and the SSD2677 variant still need acceptance testing. On-device strings and the default device timezone (Europe/Paris) are inherited from the example; see the extension guide to change them.

Server data is encrypted on disk; device flash and microSD audio are not. HTTP is provided for trusted-LAN development. Use HTTPS for a remotely hosted bridge. The app has USB installation, not an implemented OTA update flow. The source includes two OTA slots for future work.

## License

MIT for original code. Upstream hardware components, fonts, icons and downloaded libraries retain their own licenses. In particular, the audio codec component is restricted to use with Espressif products. Keep the included notices when redistributing the starter or its firmware; the firmware archive also supplies the MPL-licensed public CA certificate sources.

See [third-party notices](THIRD_PARTY_NOTICES.md), the [dependency inventory](licenses/inventory.json) and the [distribution audit](docs/license-audit.md). Independent community project, not an official Seeed firmware.
