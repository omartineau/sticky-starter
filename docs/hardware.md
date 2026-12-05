# Target hardware

The initial target is the **Seeed reTerminal Sticky**, ESP32-S3R8 with 32 MB flash and 8 MB octal PSRAM. The display is 800 × 480 at the controller, presented as 480 × 800 portrait in the UI.

| Function | GPIO |
| --- | --- |
| E-paper SPI | SCK 13, MOSI 14, CS 15, DC 16, RST 17, BUSY 18 |
| Display power | 47, active high |
| GT911 touch, dedicated I²C | SDA 3, SCL 2, INT 21, RST 41, power 42 |
| Sensor I²C | SDA 1, SCL 0 |
| microSD, shared SPI | MISO 12, CS 8, power 10, detect 11 |
| Voice / power button | 4, active low |
| Side buttons | 5 and 6, active low |
| Battery power latch | 45 and 46, maintained high |
| Charger | status 40, enable 39 active low |
| PDM microphone power | 38 |
| Buzzer | 48 |
| USB voltage measurement | ADC 9 |
| UART console | TX 43, RX 44; 115200 baud |

Battery gauge: BQ27220 at I²C `0x55`. The board also has a SHT40 at `0x44` and a PCF8563 at `0x51`; the demo does not expose all sensors as application features. See `firmware/src/board/pin_config.h` for the complete board definition, including microphone clock/data.

Two e-paper controllers are handled by the driver code: SSD1677 and SSD2677, with different BUSY polarity and commands. The board probes the controller before initializing shared SPI and falls back to the idle BUSY level. Touch coordinates require the portrait transform in `input/sticky_touch.cpp`.

The baseline hardware modules derive from [reTerminal_Sticky_Bunny](https://github.com/limengdu/reTerminal_Sticky_Bunny). Additional hardware references: [papyrix-reader specifications](https://github.com/bigbag/papyrix-reader/blob/main/docs/sticky-specifications.md) and [Seeed hardware overview](https://www.seeedstudio.com/sticky/docs/en/device-guide/hardware-overview/). Confirm your board revision before changing pin definitions.

The source partition table reserves 64 KiB NVS, two 6 MiB application slots and a LittleFS data partition. `storage.cpp` uses the independent `sticky_starter` NVS namespace. A clean install is still required when first installing this starter because its internal filesystem and partition layout can overlap another application.
