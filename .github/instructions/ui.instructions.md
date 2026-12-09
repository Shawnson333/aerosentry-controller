---
applyTo: "src/ui*.cpp,include/ui.h,src/display.cpp,include/display.h,src/lvgl_v8_port.cpp,include/lvgl_v8_port.h,include/lv_conf.h"
---
# UI and display rules
- UI logic never touches relays. The UI reads `stateMachine` getters. One screen per `src/ui_*.cpp`, declared in `include/ui.h`. LVGL calls only from the main loop. Names: UI functions `ui*`, LVGL callbacks `cb*`, colors `UI_*_COLOR`.
- `displayWritePixels()` in `src/display.cpp` is restored byte-for-byte to `bench-2026-11-18`. The flashes are PSRAM starvation (byte-swapped frames); the lever is `DISPLAY_PCLK_HZ`. Do not edit it without the display in front of you.
- Do not call `SD.begin()`: the SD logger is disabled on purpose (no TF slot on those pins, and it stalled LVGL).
- `src/logo_img.c` is generated (4.7 MB). Never open or hand-edit it; use `tools/make_logo.py --input <image>`.
- A stop message stays on screen until OK (`uiShowWarning()` / `uiWarningActive()`).
