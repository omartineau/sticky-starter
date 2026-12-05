# Third-party notices

Original Sticky Starter code is MIT licensed. Third-party code, fonts, icons and data retain the licenses below; the root MIT license does not replace them. Keep these notices and the accompanying license texts when redistributing the source or firmware. This is an independent community project, not an official Seeed Studio firmware.

## Code and assets included in the repository

| Component | Origin and changes | License text |
| --- | --- | --- |
| Board, power, display, touch, input and drawing foundations; `seeed_epaper`, `gt911`, `debug_logging`, 5×7 bitmap font | [reTerminal_Sticky_Bunny](https://github.com/limengdu/reTerminal_Sticky_Bunny/tree/084ad9c0218544e250f11d96a1de9061db9f1f0c), commit `084ad9c`. Adapted for this application: panel detection and SSD1677 refresh, SPI settings, power and touch recovery, storage, networking and UI differ. | MIT: `firmware/LICENSE.bunny` |
| Panel detection in `firmware/src/display/sticky_display.cpp` | Adapted from [papyrix-reader's StickyDisplayProbe](https://github.com/bigbag/papyrix-reader/blob/85e8f76ed4217d946b852cb1bf4fe1b9a0c4ae53/lib/EInkDisplay/src/StickyDisplayProbe.cpp), which credits [FreeInk `683fe03`](https://github.com/Free-Ink/freeink-sdk/tree/683fe03009fdd03c725015d167da5362b01911c1). FreeInk also credits Open X4. | MIT: `licenses/papyrix/LICENSE`, `licenses/freeink/LICENSE` and `licenses/freeink/NOTICE` |
| Inter fonts converted/subsetted into LVGL font data | [Inter](https://github.com/rsms/inter) | OFL-1.1: `firmware/src/ui/fonts/LICENSE-Inter.txt` |
| Lucide icons rasterized into LVGL image data | [Lucide](https://github.com/lucide-icons/lucide); includes the upstream Feather attribution | ISC and MIT: `firmware/src/ui/images/LICENSE-Lucide.txt` |

## Components incorporated into the firmware

Exact managed-component versions are in `firmware/dependencies.lock`. Full standalone notices, source-header notices and compiler-runtime terms are copied into the release's `licenses/` directory and indexed in `LICENSES.json`.

| Component | Reviewed version | License and distribution notes |
| --- | --- | --- |
| ESP-IDF | 5.4.1 via PlatformIO espressif32 6.11.0 | Apache-2.0 plus [component-specific licenses](https://docs.espressif.com/projects/esp-idf/en/v5.4.1/esp32s3/COPYRIGHT.html). Preserve all applicable notices. |
| LVGL | 9.2.2 | MIT. Its root file is spelled `LICENCE.txt`. |
| Montserrat and Font Awesome font glyphs supplied by LVGL | The font data included in LVGL 9.2.2 | OFL-1.1. Texts in `licenses/fonts/`; these are font glyphs, not Font Awesome SVG/JS assets. Do not relicense the font data under MIT. |
| QR Code generator in LVGL | Project Nayuki implementation supplied by LVGL 9.2.2 | MIT, with copyright and full terms retained from `src/libs/qrcode/qrcodegen.c` in the bundle's `HEADER_NOTICES.txt`. |
| LittleFS integration / littlefs | joltwallet/littlefs 1.14.8 | MIT wrapper, BSD-3-Clause filesystem. Both notices are packaged. |
| Button / CMake utilities | 4.1.6 / 1.4.1 | Apache-2.0; CMake utilities are build support. |
| ESP Audio Codec | 2.3.0 | [Espressif Modified MIT](https://components.espressif.com/components/espressif/esp_audio_codec/versions/2.3.0/license), `LicenseRef-Espressif-Modified-MIT`: use and redistribution **exclusively with Espressif products**. This permits the ESP32-S3 target but is not unrestricted MIT. Replace this component before porting audio to non-Espressif hardware. |
| Opus inside ESP Audio Codec | Vendor implementation in 2.3.0; upstream revision unspecified | BSD-3-Clause and the accompanying patent-license references, preserved in `licenses/opus/COPYING`. [Espressif lists its codec attributions](https://docs.espressif.com/projects/esp-adf/en/latest/COPYRIGHT.html). |
| FreeRTOS, cJSON, http-parser | Versions supplied by ESP-IDF 5.4.1 | MIT and retained component notices. |
| lwIP, wpa_supplicant, FatFs, SD/MMC, TLSF, Xtensa support | Versions supplied by ESP-IDF 5.4.1 | BSD-style, ISC or MIT terms as identified by each source. Full terms are retained, including the wpa_supplicant README and source-header-only notices. TLSF's full BSD-3-Clause text is also in `licenses/tlsf/LICENSE`. |
| Mbed TLS | Version supplied by ESP-IDF 5.4.1 | Apache-2.0 and upstream component notices. |
| Mozilla CA certificate collection | ESP-IDF 5.4.1 input, Mozilla date 2024-09-24 | MPL-2.0. The archive's `licenses/mozilla-ca/` supplies the exact public CA input files, conversion script, license and source-availability notice. This file-level license does not relicense the separate application. |
| GCC libgcc / libstdc++ runtime | Xtensa GCC 14.2.0, package 20241119 | GPL-3.0 with GCC Runtime Library Exception 3.1. The exception permits distribution of the application produced by the ordinary GCC build under its own terms. Both GPL and exception texts are packaged. |
| Newlib runtime | Supplied by the Xtensa toolchain above | Multiple permissive notices, preserved in `licenses/toolchain/newlib/COPYING.NEWLIB`. |

The SDK notice collection deliberately includes optional modules as well. A license appearing in the archive does not, by itself, mean the corresponding implementation is linked into this firmware.

## Server, installer and development tools

The bridge's locked dependency inventory is in `licenses/inventory.json`. Python packages are downloaded by `uv sync`, not vendored in this repository or included in the firmware. They use MIT, BSD, Apache-2.0, PSF-2.0 and, for the development dependency certifi, MPL-2.0. Pillow and cryptography also carry notices for native libraries in their wheel distributions. Preserve the packages' `dist-info` license files and source references when redistributing an installed environment. `bridge/LICENSE` preserves this project's MIT text in the Docker context; the build tool uv is kept out of the final image. No prebuilt server image is part of the current release.

The optional browser installer loads [ESP Web Tools 10.1.1](https://github.com/esphome/esp-web-tools) (Apache-2.0) from its upstream CDN. It is not vendored here. PlatformIO (Apache-2.0), esptool (GPL-2.0-or-later), font/icon conversion tools and FFmpeg are separately installed tools. esptool is invoked as an external program; none of its implementation is linked into the firmware. Running a generator does not itself assign that tool's license to the generated images or application.

## Demo images and video

The documentation media are computer-rendered views of this project's UI with fictional fixtures. Inter, Montserrat, Font Awesome and Lucide retain the asset notices above. Caption text is rasterized using a locally installed Arial or DejaVu Sans font; no system-font file is distributed in the repository or release. No stock footage, music or recorded private content is included. Keep the media's demo/rendering attribution when reusing it. The product and company names identify the supported hardware and services; they do not imply endorsement.

See the [distribution audit](https://github.com/omartineau/sticky-starter/blob/main/docs/license-audit.md) for the scope, evidence and release corrections.
