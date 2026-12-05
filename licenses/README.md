# License sources

These are third-party notices, not additional terms for original Sticky Starter code. The firmware archive includes this directory plus notices collected from the actual ESP-IDF components and compiler runtime used to build it.

| Local file | Source checked on 2026-12-05 |
| --- | --- |
| `papyrix/LICENSE` | [papyrix-reader LICENSE](https://github.com/bigbag/papyrix-reader/blob/85e8f76ed4217d946b852cb1bf4fe1b9a0c4ae53/LICENSE), copyright 2026 Pavel Liashkov |
| `freeink/LICENSE`, `freeink/NOTICE` | [FreeInk commit 683fe03](https://github.com/Free-Ink/freeink-sdk/tree/683fe03009fdd03c725015d167da5362b01911c1), including its Open X4 attribution |
| `fonts/Montserrat-OFL.txt` | [Montserrat OFL](https://github.com/JulietaUla/Montserrat/blob/master/OFL.txt). Identified through LVGL's generated font headers and [font documentation](https://github.com/lvgl/lvgl/blob/v9.2.2/docs/overview/font.rst); LVGL does not state the original Montserrat revision. |
| `fonts/Font-Awesome-LICENSE.txt` | [Font Awesome 5.15.4 license summary](https://github.com/FortAwesome/Font-Awesome/blob/5.15.4/LICENSE.txt). LVGL embeds glyphs from the Font Awesome 5 font format; it does not identify a more precise upstream font version. |
| `fonts/Font-Awesome-OFL.txt` | Full SIL OFL 1.1, with the `Copyright (c) Font Awesome` notice from upstream font metadata. The [upstream license](https://fontawesome.com/license/free) assigns OFL to fonts. |
| `opus/COPYING` | [Opus COPYING](https://github.com/xiph/opus/blob/v1.3.1/COPYING), matching the attribution in [Espressif's codec copyright page](https://docs.espressif.com/projects/esp-adf/en/latest/COPYRIGHT.html). This identifies the notice source, not a claim that the vendor binary uses exactly Opus 1.3.1. |
| `tlsf/LICENSE` | Full legal header from [Matthew Conte's tlsf.h](https://github.com/mattconte/tlsf/blob/master/tlsf.h), copyright 2006–2016, matching ESP-IDF's SPDX attribution. |
| `mozilla-ca/LICENSE`, `mozilla-ca/NOTICE` | MPL-2.0 [standard text](https://github.com/spdx/license-list-data/blob/main/text/MPL-2.0.txt), [Mozilla's license](https://www.mozilla.org/MPL/2.0/), [curl's CA collection attribution](https://curl.se/docs/caextract.html), and the actual ESP-IDF 5.4.1 CA input files. Source data are included when packaging firmware. |

Other preserved repository notices live at `firmware/LICENSE.bunny`, `firmware/src/ui/fonts/LICENSE-Inter.txt` and `firmware/src/ui/images/LICENSE-Lucide.txt`.

`inventory.json` records the reviewed dependency set and required notices. `python scripts/audit_licenses.py` detects dependency/configuration changes requiring review. `python scripts/audit_licenses.py --bundle PATH` also verifies the packaged notice index and SHA-256 digests. These are regression checks, not an automatic legal opinion or a complete SPDX SBOM.
