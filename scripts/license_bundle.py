"""Collect redistribution notices, including embedded source-header licenses.

This is a notice packager, not an automatic legal-compatibility decision.
See docs/license-audit.md for the reviewed dependency set and its boundaries.
"""
import hashlib
import json
from pathlib import Path
import re
import shutil

ROOT = Path(__file__).resolve().parents[1]
LICENSE_NAME = re.compile(r"(?:^|[_-])(?:licen[cs]es?|copying\d*|notices?|copyright)(?:[._-]|$)", re.I)
CODE_SUFFIXES = {".c", ".h", ".cc", ".cpp", ".hpp", ".s", ".py", ".sh", ".cmake"}
LEGAL_COMMENT = re.compile(r"copyright|SPDX-License-Identifier|permission is hereby|redistribution and use", re.I)


def is_notice(path):
    return (path.name != "LICENSES.json" and path.suffix.lower() not in CODE_SUFFIXES
            and bool(LICENSE_NAME.search(path.name)))


def copy_notice_tree(source, destination):
    for path in sorted(source.rglob("*")):
        if path.is_file() and is_notice(path):
            target = destination / path.relative_to(source)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, target)


def header_notices(source, destination):
    """Keep legal comment blocks which have no standalone LICENSE file.

    This deliberately includes notices for optional SDK modules as well. A
    notice's presence does not claim that its module is linked into firmware.
    File paths and duplicate notices are grouped; no implementation is copied.
    """
    notices = {}
    for path in sorted(source.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in {".c", ".h", ".cc", ".cpp", ".hpp", ".s"}:
            continue
        # Legal headers precede implementation. Keep complete comments only.
        with path.open(encoding="utf-8", errors="replace") as handle:
            start = handle.read(16000)
        for comment in re.findall(r"/\*.*?\*/", start, re.S):
            if LEGAL_COMMENT.search(comment):
                notices.setdefault(comment, []).append(path.relative_to(source).as_posix())
    if notices:
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_text("Source-header copyright and license notices\n\n" + "\n\n".join(
            "Files: " + ", ".join(paths) + "\n" + comment for comment, paths in notices.items()) + "\n")


def collect(output, framework, toolchain, root=ROOT):
    """Fail if required notice sources are missing; then copy and index them."""
    components = root / "firmware/managed_components"
    required = [
        root / "LICENSE", root / "THIRD_PARTY_NOTICES.md", root / "licenses/inventory.json",
        root / "firmware/LICENSE.bunny", root / "firmware/src/ui/fonts/LICENSE-Inter.txt",
        root / "firmware/src/ui/images/LICENSE-Lucide.txt",
        components / "lvgl__lvgl/LICENCE.txt",
        components / "lvgl__lvgl/src/libs/qrcode/qrcodegen.c",
        components / "espressif__esp_audio_codec/LICENSE",
        components / "espressif__button/license.txt",
        components / "joltwallet__littlefs/LICENSE",
        components / "joltwallet__littlefs/src/littlefs/LICENSE.md",
        framework / "LICENSE", framework / "components/freertos/FreeRTOS-Kernel/LICENSE.md",
        framework / "components/json/cJSON/LICENSE", framework / "components/lwip/lwip/COPYING",
        framework / "components/mbedtls/mbedtls/LICENSE",
        framework / "components/fatfs/src/ff.c", framework / "components/sdmmc/include/sd_protocol_types.h",
        framework / "components/wpa_supplicant/README",
        framework / "components/mbedtls/esp_crt_bundle/cacrt_all.pem",
        framework / "components/mbedtls/esp_crt_bundle/cacrt_local.pem",
        framework / "components/mbedtls/esp_crt_bundle/gen_crt_bundle.py",
        toolchain / "share/licenses/gcc/COPYING3", toolchain / "share/licenses/gcc/COPYING.RUNTIME",
        toolchain / "share/licenses/newlib/COPYING.NEWLIB",
    ]
    if (root / "licenses/inventory.json").is_file():
        inventory = json.loads((root / "licenses/inventory.json").read_text())
        required.extend(root / path for path in inventory["required_notices"])
    missing = [str(path) for path in required if not path.is_file() or not path.stat().st_size]
    if missing:
        raise ValueError("Missing required license sources:\n" + "\n".join(missing))
    output.mkdir(parents=True, exist_ok=True)
    for relative in ["LICENSE", "THIRD_PARTY_NOTICES.md", "firmware/LICENSE.bunny",
                     "firmware/src/ui/fonts/LICENSE-Inter.txt", "firmware/src/ui/images/LICENSE-Lucide.txt"]:
        path = root / relative
        shutil.copyfile(path, output / path.name)
    shutil.copytree(root / "licenses", output / "licenses/sticky-starter", dirs_exist_ok=True)
    copy_notice_tree(components, output / "licenses/managed-components")
    copy_notice_tree(framework, output / "licenses/esp-idf")
    header_notices(components, output / "licenses/managed-components/HEADER_NOTICES.txt")
    header_notices(framework / "components", output / "licenses/esp-idf/HEADER_NOTICES.txt")
    # wpa_supplicant keeps its full BSD terms in a README, not a LICENSE file.
    target = output / "licenses/esp-idf/components/wpa_supplicant/README"
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(framework / "components/wpa_supplicant/README", target)
    # The Mozilla CA collection is MPL-2.0. Supply the actual public inputs
    # used by this SDK, together with the conversion script and full license.
    # These are SDK trust anchors, never certificates from a device or user.
    cert_source = framework / "components/mbedtls/esp_crt_bundle"
    cert_output = output / "licenses/mozilla-ca"
    cert_output.mkdir(parents=True, exist_ok=True)
    for name in ["cacrt_all.pem", "cacrt_local.pem"]:
        shutil.copyfile(cert_source / name, cert_output / (name + ".txt"))
    shutil.copyfile(cert_source / "gen_crt_bundle.py", cert_output / "gen_crt_bundle.py")
    for name in ["LICENSE", "NOTICE"]:
        shutil.copyfile(root / "licenses/mozilla-ca" / name, cert_output / name)
    # Compiler tools themselves are not bundled. These runtime portions are
    # linked into the firmware, including the GCC Runtime Library Exception.
    runtime = toolchain / "share/licenses"
    for relative in ["gcc/COPYING3", "gcc/COPYING.RUNTIME", "newlib/COPYING.NEWLIB"]:
        target = output / "licenses/toolchain" / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(runtime / relative, target)
    entries = []
    for path in sorted(output.rglob("*")):
        if path.is_file() and ("licenses" in path.relative_to(output).parts or is_notice(path)):
            entries.append({"path": path.relative_to(output).as_posix(),
                            "sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
    (output / "LICENSES.json").write_text(json.dumps({"notice_files": entries}, indent=2) + "\n")
    return len(entries)
