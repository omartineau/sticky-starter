# Firmware

Build from the repository root with `.venv/bin/pio run -d firmware`.
See [flashing](../docs/flashing.md), [hardware](../docs/hardware.md) and [extension guide](../docs/extending.md).

The default build has no Wi-Fi credentials or server URL. Configure both through the device's setup portal. Project name, fallback card and example screens are in `src/app_config.h`, `src/ui/card_content.h` and `src/ui/screens.cpp`.

Upstream hardware foundations retain their MIT notice in `LICENSE.bunny`. Inter and Lucide notices are kept with the assets. The two e-paper panel variants are supported by the inherited drivers; on-device testing of this extracted starter remains to be done.
