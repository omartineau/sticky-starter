# Third-party notices

Original Sticky Starter code is MIT licensed; bundled components keep their own licenses.
This project is independent of Seeed Studio and is not an official firmware.

| Component | Origin | License |
| --- | --- | --- |
| Board, power, display, touch, input and drawing foundations; `seeed_epaper`, `gt911`, `debug_logging` | [reTerminal_Sticky_Bunny](https://github.com/limengdu/reTerminal_Sticky_Bunny), commit `084ad9c` | MIT, preserved in `firmware/LICENSE.bunny` |
| Inter fonts, compiled into LVGL font data | [Inter](https://github.com/rsms/inter) | SIL Open Font License 1.1, preserved in `firmware/src/ui/fonts/LICENSE-Inter.txt` |
| Lucide icons, rasterized into LVGL image data | [Lucide](https://github.com/lucide-icons/lucide) | ISC, preserved in `firmware/src/ui/images/LICENSE-Lucide.txt` |
| ESP-IDF | [Espressif ESP-IDF](https://github.com/espressif/esp-idf), installed by PlatformIO | Apache-2.0 and component-specific notices |
| LVGL | [LVGL](https://github.com/lvgl/lvgl), locked in `firmware/dependencies.lock` | MIT |
| LittleFS integration | [esp_littlefs](https://github.com/joltwallet/esp_littlefs) | MIT; littlefs uses BSD-3-Clause |
| Button component | [Espressif button](https://components.espressif.com/components/espressif/button) | Apache-2.0 |
| ESP Audio Codec | [Espressif esp_audio_codec](https://components.espressif.com/components/espressif/esp_audio_codec) | Espressif Modified MIT (`LicenseRef-Espressif-Modified-MIT`): use and redistribution exclusively with Espressif products; see its bundled LICENSE |
| ESP Web Tools | [ESP Web Tools](https://github.com/esphome/esp-web-tools) | Apache-2.0, loaded by the optional browser installer |

Hardware behavior was also checked against the public [papyrix-reader](https://github.com/bigbag/papyrix-reader) hardware documentation.

The hardware code has been adapted: panel detection and SSD1677 refresh handling, SPI configuration, battery and touch recovery, offline storage, networking and application screens differ from the upstream example. Keep the upstream notices when redistributing these files.

PlatformIO and Python dependencies are downloaded at build/install time. The release packaging script includes the license files found in managed ESP-IDF components alongside the binaries. Consult those files for bundled codec and library notices; the root MIT license does not replace them.
