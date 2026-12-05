#!/usr/bin/env python3
"""Package only compiled firmware, never a device dump, NVS or local settings."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from license_bundle import collect as collect_licenses

ROOT = Path(__file__).resolve().parents[1]
VERSION = "0.1.0"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=ROOT / "firmware/.pio/build/sticky")
    parser.add_argument("--output", type=Path, default=ROOT / "dist/sticky-starter")
    args = parser.parse_args()
    build, output = args.build_dir.resolve(), args.output.resolve()
    # These are PlatformIO's actual output names. CMake's flasher_args.json uses
    # ESP-IDF target paths that PlatformIO replaces, so do not copy it verbatim.
    parts = [(0x0, "bootloader.bin"), (0x8000, "partitions.bin"),
             (0x19000, "ota_data_initial.bin"), (0x20000, "firmware.bin")]
    for _, name in parts:
        if not (build / name).is_file():
            parser.error(f"Missing {build / name}; run pio run -d firmware first")
    packages = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio")) / "packages"
    try:
        collect_licenses(output, packages / "framework-espidf", packages / "toolchain-xtensa-esp-elf")
    except ValueError as error:
        parser.error(str(error))
    output.mkdir(parents=True, exist_ok=True)
    merged = output / "sticky-starter.bin"
    command = [sys.executable, "-m", "esptool", "--chip", "esp32s3", "merge-bin", "--output", str(merged),
               "--flash-mode", "dio", "--flash-freq", "80m", "--flash-size", "32MB"]
    for offset, name in parts:
        command.extend([hex(offset), str(build / name)])
    subprocess.run(command, check=True)
    digest = hashlib.sha256(merged.read_bytes()).hexdigest()
    (output / "SHA256SUMS").write_text(f"{digest}  {merged.name}\n")
    manifest = {"name": "Sticky Starter", "version": VERSION, "new_install_prompt_erase": True,
                "builds": [{"chipFamily": "ESP32-S3", "parts": [{"path": merged.name, "offset": 0}]}]}
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    (output / "INSTALL.txt").write_text(
        "Seeed reTerminal Sticky only: ESP32-S3, 32 MB flash, 8 MB PSRAM.\n"
        "Back up the full flash first. A clean install erases existing data.\n"
        "From a checkout: python scripts/device.py flash --port PORT --image PATH/sticky-starter.bin --erase\n"
        "Configure Wi-Fi and server address from the device's setup portal.\n"
        "Documentation: https://github.com/omartineau/sticky-starter\n")
    for source in (ROOT / "site").glob("*.html"):
        shutil.copyfile(source, output / source.name)
    print(f"Flashable bundle: {output}\nSHA-256: {digest}")


if __name__ == "__main__":
    main()
