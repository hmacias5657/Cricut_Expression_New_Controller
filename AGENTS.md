# AGENTS.md — C_Cut_E-plotter (ESP32 GCode/HPGL/SVG Plotter)

## Part I: Project Overview

ESP32-S3-driven G-code/HPGL/SVG pen plotter with Plotter keyboard, OLED display, dual-core operation, SVG parsing, USB flash drive storage, and PSRAM buffering.

- **Language**: C++ (Arduino framework on ESP32-S3)
- **Build**: `~/.platformio/penv/bin/pio run`
- **Board**: esp32-s3-devkitc-1 (8MB flash + 8MB PSRAM)

## Part II: Build, Test & Verify

| Phase | Command |
|-------|---------|
| Build | `~/.platformio/penv/bin/pio run` |
| Test | None (hardware-dependent) |
| Verify | PIO compile check |

### Verification Ladder
- **Level 1 (Always)**: PlatformIO build succeeds

## Part III: Subagent Role Mapping

| Role | What to do |
|------|------------|
| **explore** | Read source, headers, config.h; understand architecture |
| **coder** | Edit .cpp/.h files; run `pio run` for syntax check only |
| **builder** | Run `~/.platformio/penv/bin/pio run` |
| **verifier** | Check includes, function signatures, pin conflicts |
| **docs** | Update AGENTS.md, README.md, CHANGELOG.md |

## Part IV: Key Architecture Notes

### Dual-Core Split
- Core 0: motionTask (AccelStepper.run() / S-curve step gen)
- Core 1: loop() (serial, WiFi, display, menu, parsing, USB, pots)

### File Map (key files)

| File | Purpose |
|------|---------|
| `src/config.h` | All pin definitions, motion params, feature toggles |
| `src/main.cpp` | Entry point, state machine, dual-core |
| `src/stepper.h/cpp` | S-curve motion planner + step generation |
| `src/gcode_parser.h/cpp` | G-code interpreter |
| `src/hpgl_parser.h/cpp` | HPGL interpreter |
| `src/usb_drive.h/cpp` | Native USB host MSC driver + FAT32 |
| `src/psram_buffer.h/cpp` | PSRAM file buffer (4 MB pool) |
| `src/svg_parser.h/cpp` | SVG path → G-code converter |
| `src/display.h/cpp` | SSD1322 OLED (U8G2) |
| `src/menu.h/cpp` | Plotter-style menu system |
| `src/keyboard.h/cpp` | Plotter shift-register matrix scanning |
| `src/wifi_server.h/cpp` | Async web server + WebSocket |
| `include/plotter_ui.h` | Plotter UI spec constants |

### Key Known Issues
- GPIO 34 dedicated to ENDSTOP only
- USB OTG Full Speed only (12 Mbps)
- PSRAM must be enabled in platformio.ini
- U8G2 constructor must use `U8G2_SSD1322_NHD_128X64_F_4W_SW_SPI`
- HPGL bounding box not handled by scanBoundingBox()

## Part V: Framework References

- **Central Orchestration**: `AGENTS.md` (OpenCode Config hub)
- **Commands Registry**: `PROJECTS.md`
- **Lessons**: `LESSONS.md`
- **Agent Definitions**: `~/.config/opencode/agents/*.md`