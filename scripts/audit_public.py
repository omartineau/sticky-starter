#!/usr/bin/env python3
"""Reject private runtime files and obvious credentials from the tracked source."""
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
FORBIDDEN_DIRS = {"backup", "backups", "data", "logs", ".venv", ".pio", "managed_components", "__pycache__"}
SECRET = re.compile(rb"(?:-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----|gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{40,}|sk-[A-Za-z0-9_-]{32,})")


def main():
    paths = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT).decode().split("\0")
    errors = []
    for name in filter(None, paths):
        path = Path(name)
        private_env = path.name.startswith(".env") and path.name != ".env.example"
        if (FORBIDDEN_DIRS.intersection(path.parts) or private_env or path.name == "wifi.local"
                or path.suffix in {".bin", ".elf", ".keys", ".pem", ".key"}):
            errors.append(f"Private/generated file tracked: {name}")
        if SECRET.search((ROOT / path).read_bytes()):
            errors.append(f"Possible credential in: {name}")
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    print(f"Public-source audit passed ({len(list(filter(None, paths)))} files).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
