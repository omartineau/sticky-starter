# Capture the firmware UI for documentation

This headless tool renders **the production LVGL screens** with fictional fixtures. It compiles the existing UI, fonts, icons, model and task queue. Hardware, clock, audio, network and persistence are stubbed. It never connects to a device or a server, and is not a hardware emulator or an integration test.

The firmware build does not use this directory. `capture.cpp` includes `screens.cpp` to access its internal screen-selection functions without adding capture APIs to production. If a UI layout changes, update the capture selectors and inspect the output again.

## Requirements

- macOS or Linux, a C/C++17 compiler and CMake 3.16+.
- The dependencies fetched by a normal PlatformIO firmware build: LVGL 9.2 and ESP-IDF's cJSON source.
- Python with Pillow (already included in the bridge environment), FFmpeg with libx264, and Arial or DejaVu Sans fonts.

From the repository root, after building the firmware once:

```sh
cmake -S scripts/ui_capture -B /tmp/sticky-ui-build -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/sticky-ui-build --parallel
/tmp/sticky-ui-build/capture /tmp/sticky-frames
uv run --project bridge python scripts/ui_capture/compose.py /tmp/sticky-frames /tmp/sticky-video
```

If the dependencies are elsewhere, pass `-DLVGL_DIR=/path/to/lvgl` and `-DCJSON_DIR=/path/to/cJSON` to CMake. The defaults use `firmware/managed_components/lvgl__lvgl` and `~/.platformio/packages/framework-espidf/components/json/cJSON`.

The capture exports native 480 × 800 PGM images, with the same monochrome/dotted conversion used by `ui/lv_port.cpp`, before physical panel rotation. Badge screens are shown in the reader's orientation. The script creates captioned PNG slides, a timeline, a 55-second H.264 MP4 and a looping GIF. Font metrics can vary slightly across platforms.

Review every scene before copying the chosen assets into `docs/media`. Keep generated intermediates outside the repository. The public media must keep their **computer-rendered / demo fixtures** attribution; timers, battery charge, Wi-Fi and recording state are not measurements. Task clicks use the actual UI handler and local queue, with in-memory storage. There is no audio capture or server acknowledgement in this tool.

The storyboard lives in `compose.py`. It deliberately presents device features first and Wi-Fi / pairing near the end. Captions describe Google Calendar and transcription as server-side extensions, never as supplied integrations.
