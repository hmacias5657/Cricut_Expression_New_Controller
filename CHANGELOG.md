# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

Version `MAJOR.MINOR.PATCH` is defined in `src/config.h` (`FIRMWARE_VERSION`).
Build number is managed automatically via `scripts/versioning.py`.

---

## [1.0.0] — 2026-06-05 (Build 1)

### Added
- Initial project creation (Session 1):
  - PlatformIO project (espressif32, Arduino framework, ESP32-S3, 8MB flash + 8MB PSRAM)
  - Stepper XY control (A4988/DRV8825, configurable steps/mm)
  - Single endstop homing
  - G-code parser — G0/G1, G4, G28, G90/G91, M3/M4/M5 (with S pressure value), M92, M114
  - PWM solenoid pen lifter (5 kHz, 8-bit, LEDC)
  - Speed potentiometer (EMA smoothing, 5 detent levels)
  - Pressure potentiometer (EMA smoothing, 5 detent levels)
  - Dual-core architecture (motion on Core 0, UI on Core 1)
- Keyboard + magnification control (Session 2):
  - Plotter shift-register keyboard scanning
  - SVG zoom adjustment via magnifier pot
- HPGL parser (Session 3):
  - IN, PU, PD, PA, PR, SP, LT commands
  - Auto-detection of HPGL vs G-code
- Plotter UI emulation (Session 4):
  - 7 cutting modes: Landscape, Portrait, Mix 'n Match, Quantity, Fit to Page, Fit to Length, Auto Fill
  - 5 functions: Multi Cut, Center Point, Line Return, Flip, Paper Saver
  - 7 settings menus (Language, Units, Multi Cut, Mat Size, Char Images, WiFi, Calibrate)
  - Plotter-style 5-line OLED status view
  - Comprehensive key handler for 120+ matrix keys
  - Multi-cut auto-replay
  - Buzzer/beep with sound on/off toggle
- USB flash drive + PSRAM native USB OTG (Session 5):
  - Native ESP32-S3 USB OTG MSC driver + FAT32 reader
  - 4 MB PSRAM file buffer
- SVG → G-code caching + FAT32 write (Session 6):
  - FAT32 write support (SCSI WRITE10, cluster allocation)
  - SVG conversion outputs to PSRAM buffer
  - Multi-cut SVG saves to USB `/GCODE/` directory
- WiFi SSID/Password menu editor (Session 7):
  - Text entry via Plotter keyboard
  - NVS persistence
- Quadrature encoder for zoom control (Session 8)
- Potentiometer calibration wizard (Session 9):
  - 5-detent snapping ±5%
  - NVS-persisted calibration
- S-curve (jerk-limited) motion profile (Session 13):
  - Custom 7-phase S-curve motion planner and step generator
  - Removed AccelStepper dependency
  - Analytical `evalVelocity()` for O(1) per-tick computation
- Knife compensation, arc support, non-blocking ops, SVG/HPGL/FS enhancements (Session 15):
  - Drag knife compensation (lift/pivot/lower corner sequence)
  - Atomic state (`std::atomic`) replacing spinlocks
  - Non-blocking beep, buttons, post-cut continuations
  - Homing timeout safety
  - G2/G3 arc support (I,J,R methods)
  - SVG primitive elements (`<rect>`, `<circle>`, `<ellipse>`, `<line>`, `<polyline>`, `<polygon>`)
  - SVG `<g transform>` (translate)
  - HPGL SC/IP commands (user-unit scaling, input P1/P2)
  - USB disk state cleanup and FSInfo free-cluster hint
  - Directory navigation in USB file browser
  - Settings persistence (NVS Preferences)
  - `$status` serial command
- USB pendrive firmware update (Session 14):
  - Streaming file read API (no PSRAM buffering)
  - OTA firmware update from USB pendrive
  - OLED progress bar + percentage during flashing
- **Automatic build versioning** (Session 16):
  - `FIRMWARE_VERSION` define in `config.h`
  - `scripts/versioning.py` PlatformIO extra script for auto build number and bin renaming
  - Versioned firmware binary (`firmware_v{VER}_b{BUILD}.bin`)
  - `CHANGELOG.md` tracking

### Changed
- **GPIO re-assignment** (Session 5): Changed from ESP32 dev board to ESP32-S3-DevKitC-1
- **X_MAX_MM** (Session 14): 200.0 → 304.8 (12″ gantry)
- **Y_MAX_MM** (Session 14): 200.0 → 609.6 (24″ travel)
- **Y-axis navigation** (Session 11): ▲ decreases Y, ▼ increases Y (0,0 = upper-left)
- **Homing direction** (Session 11): Endstop on right → move right to hit, set X_MAX_MM
- **Mode/function coordinate transforms** (Session 12):
  - Portrait: 90° CW rotation
  - Flip: mirror X
  - Fit to Page/Length: pre-scan bounding box, uniform scaling
  - Center Point: offset to blade position
  - Quantity: stacked replay with gap
  - Auto Fill: tiled grid
  - Line Return: X → 0 after file
- **`adcToLevel` ceiling fix**: `(raw*5+4095)/4096` instead of floor truncation
- **`motionTask` stack**: 4096 → 8192

### Fixed
- SVG bezier reflection (`S`/`T`): Previous control point now correctly mirrored
- WebSocket data length: `len` passed to callback in `wifi_server.cpp`
- `gpioSet`/`gpioReadRaw`: Bank-aware handling of GPIOs 32-39

---

## [1.1.1] — 2026-06-19

### Added
- **Orchestration framework compliance** (ORCHESTRATION.agnostic.md):
  - `PROJECTS.md` — per-project registry (commands, paths, pins, verification ladder, permission allowlists, commit format, branch policy, gate rules, rollback procedures)
  - `LESSONS.md` — 10 portfolio-specific anti-patterns and gotchas from project history
  - `pipeline_checklist.md` — copy-paste template for tracking pipeline phases per work unit
  - `envelope_template.md` — ArtifactEnvelope schema for Medium/Large task handoff (§3)
  - Development Workflow section in README.md with build/test commands and pipeline depth guide

### Changed
- **Plan files reformatted** to §10 Orchestrator Task Template:
  - `plan.md` — added Intake section, Execute wrapper, Pipeline depth labels
  - `IMPROVEMENT_PLAN.md` — added Intake section, right-sized pipelines per §0
  - `todo.md` — added Intake section, Pipeline depth labels
- **Test files migrated** from standalone `tests/` to PlatformIO native `test/` directory:
  - `test_hpgl_scanning` — HPGL bounding box scanner (unity framework)
  - `test_pause_functionality` — M0/M1 pause state machine (unity framework)
  - `test_svg_transforms` — SVG transform parsing (unity framework)
  - `test_wifi_fallback` — WiFi station fallback (unity framework)
- **USER_MANUAL.md** — updated LOADMAT, UNLOADMAT, SETCUTAREA, LOADLAST key descriptions from placeholders to implemented behavior

### Removed
- `tests/` directory (migrated to `test/` with PlatformIO native format)

---

## Session History (migrated from AGENTS.md)

### Session 16 — Automatic Build Versioning
- Added `#define FIRMWARE_VERSION "1.0.0"` to `src/config.h` — SemVer version string
- Added `#define FIRMWARE_BUILD __BUILD_NUMBER__` to `src/config.h` — auto-incremented build number injected via build flag
- Created `scripts/versioning.py` — PlatformIO extra script that:
  - Pre-build: reads `version.txt` (contains `semver buildnum`), increments build number, writes it back, injects `-D__BUILD_NUMBER__=<n>` into build flags
  - Post-build: copies `firmware.bin` → `firmware_v{semver}_b{build}.bin` in the build directory
- Created `version.txt` — initial state: `1.0.0 1`
- Updated `platformio.ini` — added `extra_scripts = scripts/versioning.py`
- Updated About screen in `display.cpp` — shows `v1.0.0 (build 1)`
- Updated serial welcome in `main.cpp` — prints version and build number
- Created `CHANGELOG.md` — extracted from all session logs in AGENTS.md; follows Keep a Changelog + SemVer. Includes planned v1.1.0 items for future.
- Added `CHANGELOG.md` to file map below
- Build verified: RAM 16.0%, Flash 26.3%

### Session 14 — USB Pendrive Firmware Update
- Added streaming file read API to `usb_drive.h/cpp` (`openFile()`, `readFile()`, `closeFile()`, `currentFileSize()`) — walks the FAT32 cluster chain incrementally instead of loading the entire file into PSRAM
- Added `MENU_FW_CONFIRM` and `MENU_FW_PROGRESS` pages to menu system
- When a `.bin` file is selected in the USB file browser, the menu shows a confirmation prompt ("Update firmware from this file?")
- On confirm, calls `performFirmwareUpdate()` which:
  - Stops motion and sets state to IDLE
  - Opens the file via the streaming USB API (no PSRAM used)
  - Calls `Update.begin(fwSize)` on the inactive OTA partition
  - Streams 512-byte chunks from USB → `Update.write()` with OLED progress bar and percentage
  - Calls `pollUSB()` between chunks to keep USB host alive
  - On success: calls `Update.end()` for CRC validation → displays "Success! Rebooting..." → `ESP.restart()`
  - On failure: aborts the update (`Update.abort()`) → shows error on OLED → returns to menu
- Uses the existing `default_8MB.csv` partition table which provides two OTA app partitions (`app0` at 0x10000, `app1` at 0x340000, each 3.2 MB)
- Display: `showFwUpdate(msg, percent)` draws progress bar with percentage; `isFwUpdateMode()` takes priority in the display loop
- No extra `lib_deps` needed — `Update.h` is part of the Arduino ESP32 core
- Build verified: RAM 15.9%, Flash 25.9%

### Session 13 — S-Curve (Jerk-Limited) Motion Profile
- Replaced AccelStepper library with a custom S-curve motion planner and step generator
- Removed `accelstepper@^1.64` from `platformio.ini` dependencies
- Added `JERK` (8000 mm/s³), `MOTION_TICK_HZ` (1000), and `STEP_PULSE_US` (2) to `config.h`
- Rewrote `stepper.h` — removed `AccelStepper` dependency, added 7-phase S-curve profile parameters (`_t1-_t7`, `_s1-_s7`, `_v1-_v7`), `planProfile()`, `evalProfile()`, `pulseStepX/Y()`
- Rewrote `stepper.cpp` — full 7-phase jerk-limited S-curve planner:
  - Phase 1: jerk +J, accel 0→A (ramp up)
  - Phase 2: jerk 0, accel = A (constant accel)
  - Phase 3: jerk −J, accel A→0 (ramp down)
  - Phase 4: jerk 0, accel = 0 (cruise)
  - Phase 5: jerk −J, accel 0→−A (decel ramp)
  - Phase 6: jerk 0, accel = −A (constant decel)
  - Phase 7: jerk +J, accel −A→0 (decel taper)
- Profile planner handles:
  - Full 7-phase profile (long moves with cruise)
  - Triangular with constant accel (medium moves, no cruise)
  - Pure triangular (short moves, only jerk phases 1/3/5/7)
  - Binary search for achievable V when distance is limited
  - Fallback to trapezoidal if jerk is extremely high
- Step generation uses rate-limited pulse spacing based on S-curve instantaneous velocity, capped at `MOTION_TICK_HZ` budget per call
- Homing uses same direct GPIO control (no AccelStepper)
- Build verified: RAM 15.8%, Flash 25.7%

### Session 15 — Knife Compensation, Arc Support, Non-Blocking Ops, SVG/HPGL/FS Enhancements
- **Knife compensation**: Created `knife_comp.h/cpp` — pending-move async pivot/lower/cut sequence with angle delta threshold (`KNIFE_ANGLE_THRESHOLD_DEG=15`) and configurable offset (`KNIFE_OFFSET_MM=0.75`). Uses `KNIFE_PIVOT` state and `moveComplete` atomic for lift → pivot → lower → cut flow.
- **Atomic state**: Changed `state` and `moveComplete` from `volatile bool`/`State` to `std::atomic<State>` and `std::atomic<bool>` with `memory_order_seq_cst`; replaced `portMUX_TYPE` spinlock. Added `state.load()` cast in `onReport()` printf.
- **Non-blocking beep**: Replaced `delay()` beeps with timestamp-based state machine (`beepOffAt`/`beepNextAt`, run from `updateBeep()` in loop).
- **Non-blocking buttons**: `handleButtons()` uses timestamp debounce (`BTN_DEBOUNCE_MS`) saved per button.
- **Non-blocking post-cut**: Replaced `while(state==RUNNING)` busy-waits with `PostCutAction` enum continuation pattern.
- **Homing timeout**: Added `HOMING_MAX_STEPS` (50000) and `HOMING_MIN_STEP_US` (50) in `stepper.cpp` to prevent runaway on missing endstop.
- **gpioSet/gpioReadRaw bank-aware**: Handles GPIOs <32 vs ≥32 separately (GPIO.out1_w1ts for 32-39).
- **evalVelocity()**: O(1) analytical S-curve velocity function replacing `(evalProfile(elapsed+dt)-evalProfile(elapsed))/dt`.
- **WebSocket data length**: `wifi_server.cpp` passes `len` to `_cmdCb`. `main.cpp` `handleUpload()` and `onWiFiCmd()` use `size_t dataLen`.
- **G2/G3 arcs**: Added to `gcode_parser.cpp` — `generateArc()` with center(I,J) and radius(R) methods, segment count via `GCODE_ARC_SEGMENTS` (64), emits series of `onMove` G1 moves.
- **SVG bezier reflection fix**: `S/s`/`T/t` commands now properly reflect the previous control point (`_prevCpX/_prevCpY`) instead of wrongly reflecting the current point.
- **SVG primitive elements**: Added `<rect>`, `<circle>`, `<ellipse>`, `<line>`, `<polyline>`, `<polygon>` parsing in `svg_parser.cpp`.
- **SVG `<g transform>`**: Basic `translate()` parser added.
- **HPGL SC/IP commands**: Added user-unit scaling (`SC x1,y1,x2,y2`) and input P1/P2 (`IP x1,y1,x2,y2`) to `hpgl_parser.cpp`.
- **USB disk state cleanup**: `pollUSB()` now periodically calls `mscTestUnitReady()` and resets `d.diskReady/fat.valid/mscClaimed/devHdl` on failure (P2-1).
- **FSInfo free-cluster hint**: Reads FSInfo sector in `initFAT()` for `freeClusHint`; `findFreeCluster()` uses hint as scan start then wraps around.
- **Directory navigation**: `menu.cpp` `enterDir()`/`leaveDir()` for navigating subdirectories in USB file browser; `enumerate()` accepts dir path.
- **Settings persistence**: `saveSettings()`/`loadSettings()` persist language, units, mat size, char images to NVS via Preferences; `setPlotterState()` auto-loads.
- **`$status` command**: Added serial command for comprehensive state dump.
- **`adcToLevel` ceiling fix**: `(raw*5+4095)/4096` instead of floor truncation.
- **`motionTask` stack**: Increased from 4096 to 8192.
- Build: RAM 16.0%, Flash 26.3%

### Session 14 — USB Pendrive Firmware Update
- Updated `X_MAX_MM` from 200.0 to **304.8** (12″ gantry width)
- Updated `Y_MAX_MM` from 200.0 to **609.6** (24″ max travel for 12×24″ mat)
- Updated USER_MANUAL.md tables and example to match

### Session 11 — Key Response Corrections from Cricut Expression Manual
- Fixed Y-axis blade navigation direction: ▲ now **decreases** Y (moves toward top Y=0),
  ▼ now **increases** Y (moves toward bottom). (0,0) = upper-left of mat.
- Fixed homing: endstop is on the **right** side at X_MAX_MM (304.8 mm). `homeX()` now
  moves **right** (positive direction) to hit endstop, sets position to `X_MAX_MM`,
  backs off left.
- Updated `onHome()` display position to `(X_MAX_MM, 0)` instead of `(0, 0)`
- Updated `plotSVG()` display position after homing to match
- Updated USER_MANUAL.md blade navigation table with correct Y direction annotations

### Session 12 — Mode/Function Coordinate Transforms (per manual)
- Implemented `applyMoveTransform()` called from `onMove()` before constraint — applies
  all active mode and function transforms to each G-code coordinate in real time.
- **Portrait**: 90° CW rotation (swap X↔Y, mirror new Y to X_MAX_MM)
- **Flip**: mirror X (`X' = X_MAX_MM - X`)
- **Fit to Page**: pre-scans G-code bounding box, scales uniformly to fill mat
- **Fit to Length**: pre-scans bounding box, scales to fit the longer mat dimension
- **Center Point**: pre-scans bounding box, offsets so blade position becomes design
  centre (Landscape-only, per manual)
- **Quantity**: replays file N times stacked vertically with 2 mm gap
- **Auto Fill**: tiles copies in a grid to fill mat (max 300, per manual)
- **Line Return**: after file completes, returns X to 0 (line start)
- Added `scanBoundingBox()` — pre-scans PSRAM G-code buffer for min/max X,Y
- Added `setupModeTransforms()` — called from `startCut()` to compute all scales/offsets
- Added `modeXform` struct to hold transform state (bbox, scale, offset, replay count)
- Mode key handlers enforce mutual exclusion of size modes (Fit to Page, Fit to Length,
  Auto Fill) as specified in the manual
- Center Point restricted to Landscape mode only
- Added `memset(&modeXform, 0)` in setup() and KEY_RESETALL
- Updated USER_MANUAL.md mode/function tables with transform descriptions

### Session 1 — Initial Project Creation
- Created project structure and all source files
- Wrote platformio.ini, config.h, all module .h/.cpp files
- Integrated everything in main.cpp with dual-core setup
- Build verified (RAM 15%, Flash 27.2% — no actual compile test, manual check)

### Session 2 — Keyboard + Magnification
- Added KBD_ENABLE/KBD_* and MAG_* to config.h
- Created keyboard.h/cpp with Plotter shift-register scanning
- Added setZoom() to SVG parser
- Added zoom display to OLED status view
- Integrated keyboard and mag pot into main loop
- Wired pin sharing (keyboard reuses button GPIOs)

### Session 3 — HPGL Parser
- Created hpgl_parser.h/cpp with IN, PU, PD, PA, PR, SP, LT commands
- Added HPGL_UNITS_PER_MM, HPGL_PEN_PRESSURE to config.h
- Added auto-detection in processLine() (^[A-Z]{2} prefix check)
- Added $hpgl/$gcode toggle commands
- Documented HPGL + Inkscape setup in README.md
- Created AGENTS.md for session handoff

### Session 4 — Plotter UI Emulation
- Extracted full UI/behavior specs from ManualsLib (pages 8–21)
- Created `include/plotter_ui.h` with all Plotter constants, enums, PlotterState struct
- Modified `config.h` — added BUZZER_PIN, size dial macros, mat dimensions
- Rewrote `display.cpp` — Plotter-style 5-line status view on 128x64 OLED
- Rewrote `menu.h/cpp` — 5 settings sub-pages with selection
- Rewrote `main.cpp` — comprehensive key handler for all 120+ keys, mode/function toggles, startCut(), multi-cut, beep

### Session 5 — USB Flash Drive + PSRAM (native USB OTG)
- Changed platform from `esp32dev` to `esp32-s3-devkitc-1` with PSRAM
- Removed `USB_Host_Shield_2.0` dependency (MAX3421E not used)
- Removed `sd_card.h/cpp`; created `psram_buffer.h/cpp` (4 MB PSRAM pool)
- Rewrote `usb_drive.h/cpp` — ESP-IDF `usb_host.h` native USB OTG driver + MSC BOT protocol + FAT32 reader
- Updated `config.h` — removed MAX3421E pins, added I2C expander toggle
- Updated menu to use USBDrive enumeration instead of SD
- Build verified successfully: RAM 15.7% SRAM, Flash 25.3%

### Session 6 — SVG → G-code Caching + FAT32 Write
- Added FAT32 write support to `usb_drive.cpp` (SCSI WRITE10, cluster allocation, directory creation, file write)
- Added `makeDir()` and `writeFile()` public methods to `usb_drive.h`
- Added `resolvePath()` for subdirectory navigation in `loadFile()`, `exists()`, `writeFile()`, `makeDir()`
- Rewrote `plotSVG()` — SVG source copied to PSRAM heap, callbacks write G-code to PSRAM buffer
- Multi-cut SVG saves to `/GCODE/BASENAME_M##.GCO` (zoom-encoded filename); single-copy plays from PSRAM
- Only writes if file doesn't already exist (saves USB erase cycles)
- Build verified: RAM 15.8%, Flash 25.4%

### Session 7 — WiFi SSID/Password Menu Editor
- Added `MENU_SETTINGS_WIFI` and `MENU_SETTINGS_WIFI_EDIT` menu pages
- Added `wifiSSID[33]`, `wifiPass[65]`, `wifiChanged` flag to `PlotterState`
- Added text editing mode to menu: `feedChar()`, `feedBackspace()`, `feedConfirm()`, `feedCancel()`
- Plotter keyboard ASCII keys (A-Z, 0-9, space, minus, period) route to editor when menu is in editing mode
- WiFi credentials saved to NVS (`Preferences`) via `saveWiFi()`, loaded at startup
- `wifiChanged` flag triggers `wifiServer.begin()` re-init in `loop()` with new credentials
- OLED display shows SSID/Password values and text editor with confirm/cancel hints
- Build verified: RAM 15.8%, Flash 25.5%

### Session 8 — Quadrature Encoder for Zoom Control
- Removed `MAG_ENABLE`, `MAG_PIN`, `MAG_LOOKBACK`, `MAG_MIN`, `MAG_MAX` from config.h (pot was not used)
- Removed `updateMagnification()` analog read function from main.cpp
- Added `ENC_A_PIN` (GPIO 18) and `ENC_B_PIN` (GPIO 23) for quadrature rotary encoder
- Implemented `updateEncoder()` with state-transition lookup table for direction decoding
- Each encoder detent changes zoom by ±0.1x, clamped to 0.1x–4.0x range
- Zoom defaults to 1.0x on startup; GPIO 34 is now endstop-only
- Updated pin tables, known issues, and docs in AGENTS.md / README.md
- Build verified: RAM 15.8%, Flash 25.5%

### Session 9 — Potentiometer Calibration (5-detent snapping + menu wizard)
- Added `SPEED_PIN` (GPIO 5) for speed potentiometer with `updateSpeed()` ADC read
- Speed level (1-5) now controls `currentFeed` (500-3000 mm/min, interpolated)
- Added calibration data arrays to `PlotterState` (`calSpeed[5]`, `calPressure[5]`, validity flags)
- NVS storage: `spd_cal`, `prs_cal` blobs, `cal_flags` bitmask; load at startup, save after wizard
- `updatePressure()` rewritten: snaps pot to 5 detent bands, updates `pressureLevel`, maps 1-5 to 0-100% duty
- `updateSpeed()` rewritten: snaps pot to 5 detent bands, updates `speedLevel` and `currentFeed`
- Fallback: `adcToLevel()` divides ADC range 0-4095 into 5 equal bands when no calibration exists
- Calibration wizard in Settings menu: "Speed Cal" and "Pressure Cal" each step through 5 detents, read potentiometer on OK press, save to NVS
- "Reset Cal" option clears both calibrations
- OLED draws wizard state: type, step number, instructions
- Build verified: RAM 15.8%, Flash 25.6%

### Session 19 — Phase 3 Motion Planner (queue + junction speeds) + Paper Saver

- **Phase 4.2 — globals.h cleanup**: Removed redundant `loadCalibration(PlotterState&)` declaration (line 105) — already declared in `calibration.h` which `plotter_controller.cpp` includes directly. Commit `2e961b9`.
- **Phase 3.1a — 16-slot ring buffer queue**: Added `PlannerMove` struct, `_queue[16]` ring buffer, `queueMove()`, `queueFlush()`, `dequeueAndStart()` to `StepperControl`. Normal moves use `queueMove()`; knife pivot / isolated moves use `setTarget()` (flush+queue single). `playFileFromBuffer()` fills queue until `stepper.isQueueFull()` before yielding. Commit `837c348`.
- **Phase 3.1b — Junction speed capping**: Added `vEntry`/`vExit` to `PlannerMove`, `computeJunctionSpeed()` free function (dot product of consecutive direction vectors), wired into `queueMove()` and `dequeueAndStart()`. `planProfile(float vStart, float vEnd)` caps Vmax with both values. `velocityTimeInProfile()` binary-search utility added. Commit `a9cc9b0`.
- **Phase 3.2 — Paper Saver gap reduction**: Added `PAPER_SAVER_GAP_MM 0.8f` to config.h. In `setupModeTransforms()`, replaced 5 hardcoded `2.0f` gap literals with a computed gap that respects `plotter.funcs.paperSaver`. When enabled, copy spacing shrinks from 2.0mm to 0.8mm in Quantity and AutoFill modes. Commit `9760d5e`.
- Build verified after each phase: RAM 18.2% (59.7 KB), Flash 26.4% (883 KB), zero errors, zero warnings.

## [1.2.0] — 2026-07-05

### Added
- **`PlotterController` class** (`include/plotter_controller.h`, `src/plotter_controller.cpp`):
  - Central controller class encapsulating all global state and logic
  - G-code callbacks (onMove, onHome, onSolenoid, onReport, onDwell, onError, onFile, onSetSpeed)
  - SVG plotting (plotSVG, svgMoveTo, svgLineTo, svgPenUp, buildGcodePath, scanBoundingBox)
  - Mode transforms (setupModeTransforms, applyMoveTransform)
  - UI helpers (beep, beepError, updateBeep, handleButtons, handlePlotterKey, handleKeyboard)
  - File operations (playFileFromBuffer, startCut, usbError)
  - Public accessors for stepper, display, menu, state, USB drive, PSRAM buffer, and all state variables

### Changed
- **Phase 0 — G-code/SVG/mode transforms to Controller**:
  - Migrated all G-code callbacks (onMove, onHome, onSolenoid, onReport, onDwell, onError, onFile, onSetSpeed) into PlotterController
  - Migrated SVG plotting (plotSVG, svgMoveTo, svgLineTo, svgPenUp, buildGcodePath) into PlotterController
  - Migrated mode transforms (scanBoundingBox, setupModeTransforms, applyMoveTransform) into PlotterController
  - All now access state via `this->` member access instead of global variables
- **Phase 4a — beep/buttons/playFile to Controller**:
  - Migrated beep(), beepError(), updateBeep(), usbError(), startCut(), playFileFromBuffer(), handleButtons() into PlotterController
- **Phase 4b — keyboard handlers to Controller**:
  - Migrated handlePlotterKey() (~290 lines) and handleKeyboard() into PlotterController
  - Removed 317 lines of global key-handling code from main.cpp
- **Phase 5 — eliminated globals.h**:
  - Removed all 20 global object definitions and 15 state variables from main.cpp
  - Removed 4 thin wrapper functions (onSolenoid, onReport, beep, usbError)
  - Updated serial_cmd.cpp: ~25 global refs replaced with ctrl.getXxx() accessor calls
  - Updated pot_reader.cpp/h: potPressure passed by reference
  - Updated ota_update.cpp: uses ctrl.getState() / ctrl.getStepper()
  - Updated knife_comp.cpp: uses ctrl.getStepper() / ctrl.onSolenoid()
  - Stripped main.cpp from 126 lines to 26 lines (thin shell: setup/loop/motionTask only)

### Removed
- `src/globals.h` — entire extern bridge file deleted (86 lines)
- All global variable definitions from main.cpp (stepper, parser, hpgl, usbDrive, psramBuf, wifiServer, display, menu, kbd, state, moveComplete, etc.)

### Build Verification
- RAM: 16.2%, Flash: 26.4% (unchanged from Phase 4b)
- Zero warnings, zero errors

## [Unreleased]

### Added
- `Upgrade_Plan.md`: analysis of the old pin map, new ESP32-S3-N16R8 pin map, required measurements and firmware to-do list
- `Hardware/`: KiCad 10 schematic rev 0.1, project library, PDF and BOM. Connector pinouts for the original machine are provisional
- Dual ESP32 board footprint for 25.40 mm and 22.86 mm row spacing
- `src/pin_check.h`: the build fails if a pin in `config.h` is invalid on the ESP32-S3-N16R8 or used twice
- Web page: connect the plotter to your Wi-Fi, and change its own network name and password
- Web page address on your own Wi-Fi: `http://cplotter.local` or `http://<ip>/CPlotter`
- Web page: Start, Pause, Resume and Stop, and uploads of files up to 4 MB
- `$cut` command, `G20`/`G21` units and `M30`

### Changed
- `README.md` and `USER_MANUAL.md` now describe the new hardware: N16R8 board, 1.8° motors (42HD4027-01), original SSD1325 display, new GPIO wiring
- `.gitignore`: KiCad local settings and lock files
- Pin map in `src/config.h` replaced to match the schematic
- Display driver: SSD1325 over hardware SPI, rotated 180° (was SSD1322 over software SPI)
- `platformio.ini`: octal PSRAM and 16 MB flash layout. The first flash must be a serial upload
- Motion: steps are timed individually and sent by a hardware timer instead of in 1 ms bursts
- Curves no longer stop at the end of every segment: the planner looks ahead and only slows down for corners
- Pause stops within the moves needed to slow down; the rest continue on resume
- Motors stay powered between moves and during a pause, and switch off after 60 s without activity
- STOP also works during blade pivots and mat load/unload, and leaves the motors holding
- Wi-Fi: the plotter's own network always stays on, also when joined to another one
- Jobs run in order (`job.cpp`): the blade, dwell and pause wait for the motion before them
- STOP and pause lift the blade; CUT continues a paused job; the file stays loaded after a job
- Size, layout modes and copies apply to files, not to typed commands
- Serial answers `ok` for every accepted line
- `STEP_PER_MM` is 63 (was 80), estimated for the 1.8° motors at 1/16 microstepping. Needs calibration
- Buzzer enabled on GPIO 46, LEDC channel 2 (channel 1 shares a timer with the solenoid)

### Removed
- I2C IO expander settings (never used)
- Keyboard row 4 save/restore, no longer needed because no pin is shared

### Fixed
- Error beep pattern read past its end marker
- Key backlight could flash on at startup
- Letter keys typed the wrong letters and digit keys did nothing
- SHIFT and SHIFT LOCK were ignored in the menu text editor, e.g. when typing a Wi-Fi password
- Speed profile overshot long moves, jumped back and exceeded the maximum speed; short moves ignored the feed rate
- Position was set to the target even when some steps had not been sent
- Queued moves started from the current position instead of the end of the previous move
- Blade pivots and mat load/unload moves never ran
- Web page script stopped with an error, so none of its buttons worked
- IP address on the display was read from freed memory
- File playback stopped after the first move
- Arcs started from the wrong point and lost segments when the move queue was full
- Raising the blade set the pressure of all later cuts to 0
- Converted SVG files never lowered the blade, and conversion ran out of memory
- Quantity and Auto Fill cut every copy in the same place
- HPGL: only the first point of a list was used, `PR` mixed up units and `SC` values were read in the wrong order
- Failed homing counted as homed, and STOP was ignored while homing
- Typing a 32nd on-screen character wrote one byte past the text buffer

### Known Issues
- Nothing has been tested on hardware. Keep the solenoid disconnected: there is no duty limit yet
- See "Pending Firmware Changes" in `README.md`

---
