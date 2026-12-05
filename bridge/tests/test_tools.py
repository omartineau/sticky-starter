"""Destructive device commands must not run when backup integrity is uncertain."""
import importlib.util
from pathlib import Path
import subprocess
import sys
import pytest

spec = importlib.util.spec_from_file_location("device_tools", Path(__file__).parents[2] / "scripts/device.py")
device_tools = importlib.util.module_from_spec(spec)
spec.loader.exec_module(device_tools)


def test_corrupt_restore_is_rejected_before_device_access(tmp_path, monkeypatch):
    image = tmp_path / "flash-full.bin"
    image.write_bytes(b"corrupt")
    (tmp_path / "SHA256SUMS").write_text("0" * 64 + "  flash-full.bin\n")
    monkeypatch.setattr(sys, "argv", ["device.py", "restore", "--port", "test", "--image", str(image), "--yes"])
    monkeypatch.setattr(device_tools, "probe_sticky", lambda port: pytest.fail("must not touch device"))
    monkeypatch.setattr(device_tools, "esptool", lambda *a, **k: pytest.fail("must not touch device"))
    with pytest.raises(SystemExit, match="Checksum mismatch"):
        device_tools.main()


def test_failed_read_never_creates_a_verified_backup(tmp_path, monkeypatch):
    output = tmp_path / "backup"
    monkeypatch.setattr(sys, "argv", ["device.py", "backup", "--port", "test", "--output", str(output)])
    monkeypatch.setattr(device_tools, "probe_sticky", lambda port: None)
    calls = []
    def run(port, baud, command, *args, **kwargs):
        calls.append(command)
        if command == "read-flash":
            raise subprocess.CalledProcessError(2, "esptool")
    monkeypatch.setattr(device_tools, "esptool", run)
    with pytest.raises(subprocess.CalledProcessError):
        device_tools.main()
    assert calls[-1] == "run" and set(calls[:-1]) == {"read-flash"}
    assert not (output / "SHA256SUMS").exists()
    assert not (output / "manifest.json").exists()


def test_successful_backup_is_verified_before_manifest(tmp_path, monkeypatch):
    output = tmp_path / "backup"
    monkeypatch.setattr(sys, "argv", ["device.py", "backup", "--port", "test", "--output", str(output)])
    monkeypatch.setattr(device_tools, "probe_sticky", lambda port: None)
    monkeypatch.setattr(device_tools, "FLASH_BYTES", 100)
    calls = []
    def run(port, baud, command, *args, **kwargs):
        calls.append((command, kwargs))
        assert not (output / "manifest.json").exists()
        if command == "read-flash":
            Path(args[-1]).write_bytes(bytes(range(100)))
    monkeypatch.setattr(device_tools, "esptool", run)
    device_tools.main()
    assert [c[0] for c in calls] == ["read-flash", "verify-flash", "run"]
    assert calls[0][1]["after"] == "no-reset" and calls[1][1]["before"] == "default-reset"
    assert (output / "manifest.json").exists()
    device_tools.verify_checksum(output / "flash-full.bin", output / "SHA256SUMS")


def test_wrapped_flash_is_rejected_even_if_tool_reports_success(tmp_path, monkeypatch):
    output = tmp_path / "backup"
    monkeypatch.setattr(sys, "argv", ["device.py", "backup", "--port", "test", "--output", str(output)])
    monkeypatch.setattr(device_tools, "probe_sticky", lambda port: None)
    monkeypatch.setattr(device_tools, "FLASH_BYTES", 100)
    def run(port, baud, command, *args, **kwargs):
        if command == "read-flash":
            Path(args[-1]).write_bytes(bytes(range(50)) * 2)
        elif command != "run":
            pytest.fail("must reject wrapped data before considering verification")
    monkeypatch.setattr(device_tools, "esptool", run)
    with pytest.raises(SystemExit, match="address wrap"):
        device_tools.main()
    assert not (output / "flash-full.bin").exists()
    assert not (output / "manifest.json").exists()
