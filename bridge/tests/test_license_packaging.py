"""Regression checks for omissions found in the distribution-license audit."""
import importlib.util
from pathlib import Path

import pytest

spec = importlib.util.spec_from_file_location("license_bundle", Path(__file__).parents[2] / "scripts/license_bundle.py")
licenses = importlib.util.module_from_spec(spec)
spec.loader.exec_module(licenses)


def test_british_spelling_and_prefixed_notices_are_copied(tmp_path):
    source, output = tmp_path / "source", tmp_path / "output"
    source.mkdir()
    expected = ["LICENCE.txt", "LICENSE", "FREEINK_LICENSE", "COPYING.RUNTIME", "COPYING3",
                "NOTICE", "COPYRIGHT", "THIRD_PARTY_NOTICES.md", "LICENSES.txt"]
    for name in expected:
        (source / name).write_text("Notice for " + name)
    (source / "check_copyright.py").write_text("not a legal notice")
    (source / "LICENSES.json").write_text("generated index must not index itself")
    licenses.copy_notice_tree(source, output)
    assert sorted(p.name for p in output.iterdir()) == sorted(expected)


def test_embedded_legal_comments_are_preserved_without_implementation(tmp_path):
    source = tmp_path / "source"
    source.mkdir()
    header = "/* Copyright Example. Permission is hereby granted. */"
    (source / "qr.c").write_text(header + "\nint implementation = 42;\n")
    (source / "fatfs.c").write_text("/* Copyright Other. Redistribution and use allowed. */\nint x;\n")
    destination = tmp_path / "HEADER_NOTICES.txt"
    licenses.header_notices(source, destination)
    content = destination.read_text()
    assert header in content and "Copyright Other" in content
    assert "qr.c" in content and "implementation" not in content


def test_packaging_refuses_missing_license_sources(tmp_path):
    with pytest.raises(ValueError, match="Missing required license sources"):
        licenses.collect(tmp_path / "out", tmp_path / "idf", tmp_path / "gcc", root=tmp_path / "repo")
    assert not (tmp_path / "out").exists()
