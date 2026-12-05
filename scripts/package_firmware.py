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
    shutil.copyfile(ROOT / "LICENSE", output / "LICENSE")
    shutil.copyfile(ROOT / "THIRD_PARTY_NOTICES.md", output / "THIRD_PARTY_NOTICES.md")
    # Carry every bundled third-party license alongside prebuilt binaries.
    for source in [ROOT / "firmware/LICENSE.bunny", ROOT / "firmware/src/ui/fonts/LICENSE-Inter.txt",
                   ROOT / "firmware/src/ui/images/LICENSE-Lucide.txt"]:
        shutil.copyfile(source, output / source.name)
    components = ROOT / "firmware/managed_components"
    for source in components.rglob("*") if components.exists() else []:
        if source.is_file() and source.name.lower().startswith(("license", "copying", "notice")):
            target = output / "licenses" / source.relative_to(components)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
    framework = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio")) / "packages/framework-espidf"
    for source in framework.rglob("*") if framework.exists() else []:
        if source.is_file() and source.name.lower().startswith(("license", "copying", "notice")):
            target = output / "licenses/esp-idf" / source.relative_to(framework)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
    for source in (ROOT / "site").glob("*.html"):
        shutil.copyfile(source, output / source.name)
    print(f"Flashable bundle: {output}\nSHA-256: {digest}")


if __name__ == "__main__":
    main()
