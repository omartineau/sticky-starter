# Distribution license audit — 2026-12-05

No incompatible dependency license was identified for distributing this starter and its firmware **for the ESP32-S3 reTerminal Sticky**, provided the accompanying notices and source materials are retained. The audit found real omissions in the original release's notice packaging, corrected as described below. This is not a claim that every component is MIT licensed or portable to arbitrary hardware.

## Scope and evidence

Reviewed the public source at `1681da6`, copied hardware code and asset provenance, `firmware/dependencies.lock`, the installed ESP-IDF 5.4.1 / Xtensa GCC 14.2.0 packages, a local `v0.1.0` build's linker map, all 30 third-party Python packages in `bridge/uv.lock`, the installer, UI capture tooling, and the GIF/MP4/PNG documentation assets. The release archive was downloaded independently and inspected. Firmware source is unchanged between the initial `v0.1.0` tag and this audit baseline.

The link map identifies the Opus encoder, LVGL Montserrat 14/16/24 font objects, the Nayuki QR generator, GCC/Newlib runtime, TLS/networking, filesystem and hardware support. This matters because a component package can contain codecs and optional libraries that are not part of the final application. ESP-IDF's [copyright guidance](https://docs.espressif.com/projects/esp-idf/en/v5.4.1/esp32s3/COPYRIGHT.html) explicitly requires checking the individual component notices. Primary upstream references and preserved texts are listed in [licenses/README.md](../licenses/README.md) and [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).

## Findings and corrections

| Finding | Correction |
| --- | --- |
| LVGL's MIT license was omitted because its filename is `LICENCE.txt`, while the packager only recognized the US spelling. | Recognize both spellings and prefixed notice names; require LVGL's actual license in every bundle. |
| The display probe contains code adapted from papyrix-reader / FreeInk, while the notices described papyrix as documentation only. | Correct the attribution and preserve papyrix, FreeInk and FreeInk's Open X4 notices. |
| Montserrat and Font Awesome font data included by LVGL were not listed. Inter and Lucide already had notices. | Add their OFL terms, copyright attribution and provenance; retain Lucide's Feather attribution as well. Font data remain under their original licenses. |
| The QR generator and several SDK modules keep legal terms in source headers, or in a README. | Collect complete legal comment blocks and wpa_supplicant's license README. Supply TLSF's full BSD text in addition to its SPDX headers. |
| ESP Audio Codec's own license was present, but Opus attribution was missing. | Add Opus's notice and clarify the vendor's Espressif-only restriction. No additional codec functionality was enabled. |
| GCC/Newlib runtime terms were not copied with the firmware. | Include GPL-3.0, GCC Runtime Library Exception 3.1 and Newlib's notice collection. |
| The Mozilla CA collection compiled into the firmware lacked an explicit MPL notice and source-availability material. | Include MPL-2.0, the actual ESP-IDF public certificate inputs and the conversion script in the archive. |
| The Docker build context excluded the repository's root MIT text, and copied the uv build tool into the runtime image. | Add `bridge/LICENSE` and use a build stage so only the installed environment is copied into the runtime stage. Package license metadata is retained. |
| Future packaging could silently lose the same notices. | Add regression tests, an inventory of reviewed inputs, a SHA-256 notice index and source/bundle checks in CI. |

## Conditions that matter to reusers

The [ESP Audio Codec 2.3.0 license](https://components.espressif.com/components/espressif/esp_audio_codec/versions/2.3.0/license) permits redistribution with Espressif products and prohibits redistribution for use with other vendors' products. That fits this firmware's ESP32-S3 target. A non-Espressif port must replace the component; calling the entire dependency stack “MIT” would be inaccurate.

The GCC runtime has the [GCC Runtime Library Exception](https://gcc.gnu.org/onlinedocs/libstdc++/manual/license.html). The ordinary PlatformIO/GCC build uses that exception; linking these runtime libraries does not by itself require relicensing the application under GPL. esptool is a separately installed GPL command-line tool, invoked as a subprocess, and is not copied into the application or firmware archive.

The public CA collection is [MPL-2.0, according to its distributor curl](https://curl.se/docs/caextract.html). Its source inputs and full terms accompany the corrected firmware. Mozilla's [MPL FAQ](https://www.mozilla.org/en-US/MPL/2.0/FAQ/) explains the source-availability obligations and file-level scope: separate original application files can retain MIT. The Python development dependency certifi is also MPL-2.0; it is downloaded when installing development dependencies and is not included in the firmware.

OFL font data must keep their license and attribution, including when converted to C arrays. Font Awesome's font files use OFL; its SVG/JS icons have different terms, so those should not be confused with the glyphs included by LVGL. The demo media contain rendered text and UI graphics, not distributed Arial/system-font binaries. Repository media contain fictional fixtures and no music or stock footage.

## Reproducible checks

```sh
python3 scripts/audit_licenses.py
uv run --project bridge pytest bridge/tests
python scripts/package_firmware.py --output /tmp/sticky-release
python3 scripts/audit_licenses.py --bundle /tmp/sticky-release
```

The packaging command needs the documented PlatformIO build and esptool environment. It fails if essential license sources are absent. The checks deliberately require a fresh review when dependency locks, firmware build configuration, the server image recipe or installer input change. They cannot decide legal compatibility for a new dependency automatically.

Local validation passed all 21 server/tooling tests, including the three packaging regressions, and the source and packaged-notice checks. Docker image execution was not tested because the local Docker daemon was unavailable; no image is published as part of this correction.

The `v0.1.0` release receives a corrected firmware archive and a separate notices archive for previous downloaders. The `sticky-starter.bin` bytes and their SHA-256 digest are unchanged; this is a distribution-material correction and does not require reflashing. The original source tag is preserved. Its source archives predate these corrections and should be used with the accompanying notices supplement, or replaced with a checkout containing this audit.

Preserved public firmware SHA-256: `8606ee59d56d87bc0f579dc3fa812318c3e289b7d2fa798284119fbc339b8ada`. The corrected archive reuses that downloaded binary; it does not substitute a new local build.

## Limits

This is a technical review of the observable source, declared licenses and artifacts, not a legal opinion, patent clearance or verification of private ownership/employment agreements. It assumes the publisher can license the original application code. The upstream hardware example is offered under MIT; the audit does not independently establish its authors' chain of title.

Espressif does not identify the exact upstream Opus revision inside its codec binary; LVGL's generated fonts identify their families but not every original font revision. The notices use the available upstream attribution and document that limitation. Future dependencies, fonts, codecs, generated native binaries, a prebuilt server/container image or additional media require review of the actual artifacts being distributed. The current public release distributes firmware, source and documentation media, not a prebuilt server image. SDK notice collection includes optional modules and is intentionally broader than the linked-code inventory.
