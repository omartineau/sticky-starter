#!/usr/bin/env python3
"""Check that the reviewed dependency set and required notices stay intact."""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bundle", type=Path, help="also validate a packaged firmware directory")
    args = parser.parse_args()
    inventory = json.loads((ROOT / "licenses/inventory.json").read_text())
    errors = []
    for name in inventory["required_notices"]:
        path = ROOT / name
        if not path.is_file() or not path.stat().st_size:
            errors.append(f"Missing notice: {name}")
    for name, digest in inventory["reviewed_inputs"].items():
        if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            errors.append(f"License review must be updated after changing {name}")
    if (ROOT / "bridge/LICENSE").read_bytes() != (ROOT / "LICENSE").read_bytes():
        errors.append("bridge/LICENSE must match the root license for Docker distribution")
    if args.bundle:
        index = args.bundle / "LICENSES.json"
        if not index.is_file():
            errors.append("Bundle lacks LICENSES.json")
        else:
            entries = json.loads(index.read_text())["notice_files"]
            present = {entry["path"] for entry in entries}
            for name in inventory["required_bundle_notices"]:
                if name not in present:
                    errors.append(f"Required bundle notice not indexed: {name}")
            for entry in entries:
                relative = Path(entry["path"])
                if relative.is_absolute() or ".." in relative.parts:
                    errors.append(f"Invalid bundle notice path: {relative}")
                    continue
                path = args.bundle / relative
                if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != entry["sha256"]:
                    errors.append(f"Missing or altered bundle notice: {relative}")
    if errors:
        raise SystemExit("\n".join(errors))
    print("License inventory and required notices verified.")


if __name__ == "__main__":
    main()
