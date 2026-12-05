#!/usr/bin/env python3
"""Backup, restore and flash a reTerminal Sticky. Use --help for each command."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import subprocess
import sys

FLASH_BYTES = 32 * 1024 * 1024
CHUNK_BYTES = 1024 * 1024


# Pin the mature stub supplied by esptool 5.7: unlike the old esptool 4.x
# stub it addresses all 32 MiB, and avoids serial stalls seen with stub v2.
def esptool(port, baud, *args, before="default-reset", after="hard-reset"):
    subprocess.run([sys.executable, "-m", "esptool", "--stub-version", "1", "--chip", "esp32s3", "--port", port,
                    "--baud", str(baud), "--before", before, "--after", after, *map(str, args)], check=True)


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def confirm(message, yes):
    if not yes and input(message + " Type YES to continue: ") != "YES":
        raise SystemExit("Cancelled.")


def verify_checksum(image, checksum_file):
    matches = [line.split()[0] for line in checksum_file.read_text().splitlines()
               if len(line.split()) == 2 and line.split()[1].lstrip("*") == image.name]
    if len(matches) != 1 or matches[0] != sha256(image):
        raise SystemExit("Checksum mismatch; nothing was written.")


def probe_sticky(port):
    probe = subprocess.run([sys.executable, "-m", "esptool", "--stub-version", "1", "--chip", "esp32s3", "--port", port,
                            "flash-id"], check=True, capture_output=True, text=True)
    if "Detected flash size: 32MB" not in probe.stdout:
        raise SystemExit("Expected a Sticky with 32 MB flash; nothing was written.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    for name in ("backup", "restore", "flash"):
        action = sub.add_parser(name)
        action.add_argument("--port", required=True, help="Serial port of the Sticky (WCH CH343, 1A86:55D3)")
        action.add_argument("--baud", type=int, default=460800)
        if name == "backup":
            action.add_argument("--output", type=Path, default=Path("backups") / datetime.now().strftime("%Y%m%d-%H%M%S"))
        else:
            action.add_argument("--image", type=Path, required=True)
            action.add_argument("--yes", action="store_true", help="Skip the interactive confirmation")
            if name == "flash":
                action.add_argument("--erase", action="store_true", help="Clean install: erase all flash first")
    args = parser.parse_args()
    if args.command == "backup":
        probe_sticky(args.port)
        args.output.mkdir(parents=True, exist_ok=False, mode=0o700)
        image = args.output / "flash-full.bin"
        # The application stays stopped between reading and verification so NVS
        # cannot change underneath the checksum. Never erase or write in backup.
        partial = args.output / "flash-full.partial"
        chunk = args.output / "read-chunk.tmp"
        try:
            with partial.open("wb") as output:
                partial.chmod(0o600)
                for offset in range(0, FLASH_BYTES, CHUNK_BYTES):
                    length = min(CHUNK_BYTES, FLASH_BYTES - offset)
                    # Small reads avoid USB/UART stalls during a single long
                    # transfer. Each completed read is also checked by esptool.
                    # Reset into ROM before each call: no-reset can leave the ROM
                    # at the previous baud rate. The application never runs here.
                    for attempt in range(3):
                        try:
                            esptool(args.port, min(args.baud, (args.baud, 460800, 115200)[attempt]),
                                    "read-flash", hex(offset), hex(length), chunk,
                                    before="default-reset",
                                    after="no-reset")
                            break
                        except subprocess.CalledProcessError:
                            if attempt == 2:
                                raise
                    data = chunk.read_bytes()
                    if len(data) != length:
                        raise SystemExit("Short flash read; backup not marked verified.")
                    output.write(data)
                    output.flush()
                    chunk.unlink()
                    print(f"Backup: {offset + length}/{FLASH_BYTES} bytes", flush=True)
            if partial.stat().st_size != FLASH_BYTES:
                raise SystemExit("Expected 32 MiB flash; backup not marked verified.")
            data = partial.read_bytes()
            half = len(data) // 2
            if data[:half] == data[half:] and any(byte != 255 for byte in data):
                raise SystemExit("Repeated flash halves: possible 16 MiB address wrap. Backup rejected.")
            esptool(args.port, args.baud, "verify-flash", "0", partial, before="default-reset", after="no-reset")
            partial.rename(image)
        finally:
            # Also leaves a failed backup attempt booting the original firmware.
            esptool(args.port, args.baud, "run")
        digest = sha256(image)
        (args.output / "SHA256SUMS").write_text(f"{digest}  {image.name}\n")
        (args.output / "manifest.json").write_text(json.dumps({
            "created_at": datetime.now(timezone.utc).isoformat(), "chip": "ESP32-S3", "bytes": FLASH_BYTES,
            "sha256": digest, "verified": True}, indent=2) + "\n")
        print(f"Verified backup: {image}. Keep this directory private: it contains device data and credentials.")
        return
    image = args.image.resolve()
    if not image.is_file():
        parser.error(f"Missing image: {image}")
    verify_checksum(image, image.parent / "SHA256SUMS")
    probe_sticky(args.port)
    if args.command == "restore":
        if image.stat().st_size != FLASH_BYTES:
            parser.error("Restore requires a full 32 MiB backup")
        confirm("Restore this backup and replace all device data?", args.yes)
        esptool(args.port, args.baud, "write-flash", "0", image, after="no-reset")
        esptool(args.port, args.baud, "verify-flash", "0", image, before="default-reset")
    else:
        if not 0x20000 < image.stat().st_size < 0x620000:
            parser.error("Expected a merged starter image (not an app-only binary or flash dump)")
        # Check the physical flash before any destructive operation.
        confirm("Install the starter" + (" and erase all existing device data?" if args.erase else " firmware?"), args.yes)
        if args.erase:
            esptool(args.port, args.baud, "erase-flash", after="no-reset")
        esptool(args.port, args.baud, "write-flash", "0", image, after="no-reset")
        esptool(args.port, args.baud, "verify-flash", "0", image, before="default-reset")


if __name__ == "__main__":
    main()
