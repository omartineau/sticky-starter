# Flashing and recovery

Use only a Seeed reTerminal Sticky with ESP32-S3, 32 MB flash and 8 MB PSRAM. The USB interface is a WCH CH343 UART bridge (`1A86:55D3`). Keep the device powered and close any serial console while backing up or flashing. If transfers fail, retry with a lower `--baud`, a direct USB port and a known data cable.

## Back up first

From the repository root, after installing `requirements-dev.txt`:

```sh
.venv/bin/python scripts/device.py backup --port /dev/cu.usbmodemXXXX
```

Use the pinned esptool 5.7.0 (the helper selects its stable v1 stub): older stubs can wrap addresses at 16 MiB on this 32 MiB device. The tool reads flash in 1 MiB blocks, rejects repeated flash halves, keeps the application stopped while verifying, and writes a timestamped directory under `backups/` containing:

- `flash-full.bin`: all 32 MiB, including firmware, settings and internal filesystem.
- `SHA256SUMS`: checksum for local integrity checks and restoration.
- `manifest.json`: timestamp, size and successful verification result.

A full flash backup does not include a microSD card; back up its files separately if you use one. The tool does not read or alter eFuse secrets. Never commit or distribute a flash dump: it can contain Wi-Fi passwords, device tokens and recordings. A generated release image, built from source, is a different artifact.

## Restore an existing backup

```sh
.venv/bin/python scripts/device.py restore --port /dev/cu.usbmodemXXXX \
  --image backups/TIMESTAMP/flash-full.bin
```

The script checks its checksum before asking for confirmation, writes all 32 MiB and verifies the result. It does not change eFuses. Keep the backup and its checksum together. The original factory firmware can also be reinstalled with Seeed's official installer, but that is not a substitute for restoring your personal data.

## Source build

```sh
.venv/bin/pio run -d firmware
.venv/bin/python scripts/package_firmware.py
```

The build is pinned to PlatformIO's `espressif32@6.11.0` / ESP-IDF 5.4.1. Managed component versions and hashes are committed in `firmware/dependencies.lock`. The first build downloads the compiler and libraries.

The package merges the generated bootloader, partition table, initial OTA data and application. It contains no NVS or filesystem dump. The generated `SHA256SUMS` belongs to the merged image.

| Image | Offset |
| --- | --- |
| Bootloader | `0x0` |
| Partition table | `0x8000` |
| OTA data | `0x19000` |
| Application slot 0 | `0x20000` |

The merged `sticky-starter.bin` is written at **offset 0**, not `0x20000`.

```sh
.venv/bin/python scripts/device.py flash --port /dev/cu.usbmodemXXXX \
  --image dist/sticky-starter/sticky-starter.bin --erase
```

A clean install is necessary when changing firmware families, partition layouts or server/account scope. Firmware updates within the starter can omit `--erase`. The image deliberately resets OTA selection to slot 0; OTA installation itself is not implemented.

## Browser installer

Each release bundle includes `index.html`, `manifest.json` and the merged image. Serve the extracted directory over HTTPS, or locally:

```sh
python3 -m http.server 8000 --directory dist/sticky-starter
```

Visit `http://localhost:8000` in a browser with Web Serial support (desktop Chrome / Edge). Select **Erase device** for a first install. ESP Web Tools identifies ESP32-S3, but cannot distinguish every board carrying that chip: choose the correct hardware. This firmware configures Wi-Fi through its own access point after flashing; it does not implement Improv Serial.

The HTML uses [ESP Web Tools](https://esphome.github.io/esp-web-tools/). Its JavaScript is fetched from a CDN. Both CLI installation and local demo operation work without a hosted public installer.

## Validation status

On 2026-12-05, the published **v0.1.0** release was installed on one ESP32-S3 reTerminal Sticky with an **SSD1677** display, following a verified 32 MiB backup and a clean flash. The written firmware was verified against the release image. The following checks passed:

- Boot, panel initialization and full/fast display refreshes.
- Display appearance and touch navigation, confirmed on the physical device.
- Wi-Fi connection and automatic demo pairing with a local bridge.
- Initial synchronization and two task completions made on the Sticky, reflected in the browser dashboard.
- microSD mounting and microphone initialization; these initialization checks do not validate recording or playback.

For this hardware test, Wi-Fi and the bridge address were provisioned through private runtime settings over USB; the public firmware binary was unchanged. Those settings and the original backup are not distributed. The GIF and screenshots show a separate browser demo with fictional data and a simulated device client; they are not a recording of the physical e-paper display.

The following acceptance checks remain open:

1. Repeated cold boots and panel detection on the SSD2677 revision.
2. Exhaustive touch-coordinate, menu-gesture and button checks.
3. Captive-portal server/Wi-Fi onboarding, manual on-device pairing and reconnection after restart.
4. Offline task completion, later synchronization and recovery after a power cycle.
5. Memo and meeting recording, microSD behavior, interrupted upload and playback.
6. Battery sleep/wake, charger state and idle current.

Do not infer battery lifetime or SSD2677 compatibility testing from a successful compile.
