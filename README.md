# Plotter — ESP32 Firmware Replacement

Open-source firmware for a CNC cutting machine. Drives two
stepper motors with TMC2209 drivers and S-curve jerk-limited motion, controls solenoid
pressure via MOSFET PWM, accepts G-code/HPGL/SVG over USB serial, USB flash drive, or
Wi-Fi upload, hosts a Wi-Fi WebSocket control interface, and emulates the original
machine UI on a 128×64 OLED display with the original membrane keyboard.
**Beware: not tested with hardware yet.** The pin map matches the new schematic, but other firmware changes are pending; see [Pending Firmware Changes](#pending-firmware-changes).

## Features

### Plotter UI Emulation
- **Full keyboard support** — all 120+ matrix keys: blade navigation (8-way), Shift/Shift
  Lock, text entry (A–Z, 0–9), Clear Display, Reset All, Repeat Last, Sound On/Off,
  Load/Unload Mat, Set Paper Size, Load Last
- **7 cutting modes**: Landscape (default), Portrait (90° CW rotation), Mix 'n Match,
  Quantity (stacked replay), Fit to Page (scale to mat), Fit to Length (scale to fit),
  Auto Fill (tiled grid, max 300 copies). Size modes mutually exclusive per manual.
- **5 functions**: Multi Cut (2/3/4 passes), Center Point (offset to blade position,
  Landscape only), Line Return (X return after file), Flip (mirror X), Paper Saver
- **7 settings menus**: Language (EN/FR/ES/DE), Units (in-1/4, in-1/10, cm, mm),
  Multi Cut passes, Default Mat Size (12×12 / 12×24), Character Images show/hide,
  WiFi SSID/Password (Plotter keyboard text entry, saved to NVS),
  Calibrate (Speed/Pressure pot detent wizard)
- **Potentiometer calibration**: Settings → Calibrate wizard steps through 5 physical
  detents per pot, snap radius ±5% of ADC value, persisted in NVS, fallback to equal
  5-way ADC split when uncalibrated
- **5-line Plotter-style OLED status view**: mode bar, blade X/Y position, Size dial
  value, Speed bars (1–5), Pressure bars (1–5), function toggle states, quantity/
  sound/language/units status
- **Buzzer/beep**: short keypress confirmation, long beep on stop, respects Sound On/Off
- **Multi-cut auto-replay**: replays the loaded file for each pass
- **Size dial**: defaults to 1.0″ on startup (input source: quadrature encoder)
- **WiFi credentials editor**: SSID/Password editable from Settings menu via Plotter keyboard text entry, saved to NVS, applied live
- **STOP button**: Dedicated GPIO pin, read by firmware (not a hardware emergency stop)

### Motion & Control
- **G-code**: G0/G1, G2/G3 (arcs with I,J,R), G4 (dwell), G28 (home), G90/G91,
  M3/M4/M5 (solenoid with S-value pressure), M92 (set position), M114 (report),
  M0/M1 (pause), M2/M30 (end), G20/G21 (inches/mm).
- **S-curve motion**: Jerk-limited motion profile (`motion_profile.h`). Every step is timed from the
  profile and sent by a hardware timer, so steps are evenly spaced. Position counts only steps really sent.
  Motors stay powered between moves (`MOTOR_IDLE_TIMEOUT_MS` = 60 s).
- **Look-ahead**: Curves are drawn without stopping between segments. The speed through each corner depends
  on how sharp it is (`CORNER_JUMP`), and the plotter can always stop within the moves it already knows.
- **Drag knife compensation**: Lift/pivot/lower corner sequence when direction change
  exceeds `KNIFE_ANGLE_THRESHOLD_DEG` (15°). Configurable offset (`KNIFE_OFFSET_MM` = 0.75 mm).
- **Ordered jobs**: `job.cpp` turns lines into actions and runs them in order. The blade, dwell, pause
  and homing always wait until the motion before them has finished.
- **HPGL**: IN, PU, PD, PA, PR, SP (pen-to-pressure mapping), LT, **SC** (user-unit
  scaling), **IP** (input P1/P2). Auto-detected or forced via `$hpgl`/`$gcode`.
  Compatible with Inkscape HPGL output.
- **SVG parsing**: On-device conversion of SVG `<path>` elements (M/L/H/V/C/S/Q/T/Z)
  plus primitives (`<rect>`, `<circle>`, `<ellipse>`, `<line>`, `<polyline>`,
  `<polygon>`). viewBox scaling and quadrature encoder zoom (0.1×–4.0×). Max 2 MB.
  Smooth bezier reflection (`S`/`T`) correctly mirrors previous control point.
  **Enhanced SVG `<g transform>` support**: scale, rotate, skew, matrix transforms.
- **Dual-core**: Core 0 plans the S-curve motion and buffers steps (stack 8192); a timer
  interrupt sends them; Core 1 handles UI, serial, Wi-Fi, file I/O, pots, display, keyboard.
- **Single endstop homing**: homes X axis (rightmost = X_MAX_MM), backs off, tracks
  position. Configurable timeout (`HOMING_MAX_STEPS` = 50000) prevents runaway on
  missing endstop.
- **Mode transforms**: Portrait (90° rotation), Flip (mirror X), Fit to Page/Length
  (scale from bounding box), Center Point (offset to blade position), Quantity (stack),
  Auto Fill (tile grid), Line Return (X → 0 after file). Applied to files only, in `job.cpp`.
  The cut area is measured by a dry run of the file, for every format.
- **Speed control**: potentiometer with 5-detent snap → feed rate 500–3000 mm/min
- **Pressure control**: potentiometer with 5-detent snap → solenoid PWM via MOSFET
  (5 kHz, 8-bit, LEDC). Priority: G-code S-value > potentiometer.
- **Non-blocking**: All beeps, button debouncing, and post-cut continuations use
  timestamp-based state machines — no `delay()` or `while(state==RUNNING)`busy-waits.
- **WiFi setup on the web page**: join an existing network or change the plotter's own network name and
  password from a browser. The plotter's own network always stays on. Credentials persist in NVS.

### Communication & Storage
- **Serial**: 115200 baud terminal
- **Wi-Fi AP**: AsyncWebServer + WebSocket, file upload to PSRAM, command log
- **Wi-Fi Station Mode**: Optional, alongside the plotter's own network. Set up on the web page,
  saved to NVS and applied live.
- **USB flash drive** (native ESP32-S3 OTG): file listing with directory navigation,
  streaming G-code/HPGL/SVG playback with pause/resume/stop. Full Speed (12 Mbps),
  MSC Bulk-Only Transport. GPIO 19 (D−) / 20 (D+), fixed. Periodic health checks
  with automatic state cleanup on disconnect. FSInfo-based free cluster hint for
  faster FAT32 writes.
- **PSRAM file buffer**: 4 MB pool; files larger than buffer show OLED error + beep
- **Menu system**: Browse USB (with **directory navigation** — enter/leave subdirectories),
  Settings (7 sub-pages — language, units, mat size, char images persisted to NVS),
  About. Navigate via keyboard, buttons, or `$menu` serial commands.
- **Firmware update**: Select a `.bin` file from the USB file browser → confirmation
  dialog → OTA flash to the inactive partition with OLED progress bar → automatic
  reboot. Streaming reads avoid PSRAM buffering. Validation via `Update.end()`.

## Hardware

| Part | Used |
|------|------|
| Controller | ESP32-S3-N16R8 development board (16 MB flash, 8 MB octal PSRAM) |
| Motors | 42HD4027-01, 1.8° NEMA 17, 1.5 A per phase, X and Y |
| Drivers | TMC2209 plug-in modules, 1/16 microstepping |
| Display | Original Cricut Expression OLED: UG-2864ASYDT01, 128×64, SSD1325, 4-wire SPI (to be confirmed) |
| Keyboard | Original Cricut Expression membrane keyboard |
| Supply | Original adapter, nominally 18 V (to be confirmed) |

The schematic, PDF and parts list are in [`Hardware/`](Hardware/). Design reasons, open measurements and the firmware
to-do list are in [`Upgrade_Plan.md`](Upgrade_Plan.md).

> **Not tested on hardware.** `src/config.h` matches the tables below, and `src/pin_check.h` stops the build if a pin is
> invalid or used twice. Keep the solenoid disconnected until the duty limit is added.

## Wiring

| Signal | GPIO | Notes |
|--------|------|-------|
| X STEP / X DIR | 4 / 5 | |
| Y STEP / Y DIR | 6 / 7 | |
| Driver enable | 15 | Active low, both drivers, pull-up keeps motors off at boot |
| Endstop | 17 | Switch to GND, pull-up and RC filter |
| Solenoid PWM | 16 | Gate driver + IRLZ44N |
| Pressure dial | 1 | ADC1, dial supplied from 3.3 V |
| Speed dial | 2 | ADC1, dial supplied from 3.3 V |
| Size encoder A / B | 18 / 8 | Through 74HC4050 |
| OLED SCK / MOSI | 12 / 11 | Through 74AHCT541 |
| OLED CS / DC / RESET | 10 / 9 / 13 | Through 74AHCT541 |
| Keyboard CLK / DATA | 14 / 21 | Through 74AHCT541 |
| Keyboard LED enable | 48 | Through 74AHCT541, active low |
| Keyboard ROW 0–3 | 39, 40, 41, 42 | Through 74HC4050 |
| Keyboard ROW 4 | 47 | Through 74HC4050 |
| STOP key | 38 | Through 74HC4050; read by firmware, not a hardware emergency stop |
| Buzzer | 46 | Boot-strap pin, held low at reset |
| USB D− / D+ | 19 / 20 | Fixed, USB drive port |
| UART TX / RX | 43 / 44 | Programming and serial console |
| Spare | 3 | Boot-strap pin |

No signal shares a pin. Leave GPIO 0 and 45 (boot-strap) and 35–37 (octal PSRAM) unconnected.

### Original-machine connectors (provisional)

These pinouts come from the FreeExpression project and must be confirmed on the machine before connecting anything.

| Pin | Display (J3) | Keyboard (J4) |
|-----|--------------|---------------|
| 1 | GND | GND |
| 2 | Supply: leave jumper JP2 open until its voltage is confirmed | +5 V |
| 3 | MOSI | STOP |
| 4 | SCK | ROW 4 |
| 5 | D/C | ROW 3 |
| 6 | – | ROW 2 |
| 7 | – | ROW 0 |
| 8 | RESET | LED enable |
| 9 | CS | ROW 1 |
| 10 | – (leave open) | CLK |
| 11 | | DATA |
| 12 | | Test output, not used |
| 13–14 | | – |

The keyboard is a shift-register matrix (24 columns × 5 rows). It runs at 5 V, so its outputs must never be wired
straight to the ESP32. See `src/keyboard.h` for the key map. `KBD_ENABLE 0` in `config.h` disables it.

## Quick Start

```bash
~/.platformio/penv/bin/pio run -t upload
~/.platformio/penv/bin/pio device monitor
```

**First flash of this version:** use a serial upload (`pio run -t upload`). The partition table changed from 8 MB to
16 MB, and a USB flash drive update cannot change it.

Each successful build produces a versioned binary `firmware_v{VER}_b{BUILD}.bin`
in `.pio/build/esp32s3dev/` — the build number auto-increments.

Run the test suite:

```bash
~/.platformio/penv/bin/pio test
```

Connect to the `PlotterAP` Wi-Fi network (password `plotter123`) and open `http://192.168.4.1` in a browser.
There you can connect the plotter to your own Wi-Fi and replace the default password. Do change it: anyone on the
plotter's network can control the machine. On your own Wi-Fi, open `http://cplotter.local` or `http://<ip>/CPlotter`.

## Configuration

Edit `src/config.h`:

- `STEP_PER_MM` — steps per mm. 63 is an estimate for the 1.8° motors at 1/16 microstepping; calibrate it on the machine
- `X_MAX_MM` / `Y_MAX_MM` — build area limits (default 304.8 / 609.6 mm for Cricut Expression)
- `MAX_FEEDRATE` / `ACCELERATION` — motion constraints
- `BUZZER_PIN` — buzzer output (GPIO 46), −1 to disable
- `KBD_STOP` — dedicated STOP button input (GPIO 38)
- `WIFI_SSID` / `WIFI_PASS` — default name and password of the plotter's own network (change them on the web page)
- `ENC_A_PIN` / `ENC_B_PIN` — quadrature encoder for zoom control
- `HPGL_UNITS_PER_MM` / `HPGL_PEN_PRESSURE` — HPGL scaling and pen mapping
- `USB_ENABLE` — 1 to enable USB OTG host, 0 for PSRAM-only (WiFi/serial uploads)

### Plotter UI parameters (edit config.h)

| Macro              | Default | Description                    |
|--------------------|---------|--------------------------------|
| `BUZZER_PIN`       | 46      | Passive buzzer GPIO (−1 = off) |
| `SIZE_MIN_INCHES`  | 0.25    | Size dial minimum (inches)     |
| `SIZE_MAX_INCHES`  | 11.5    | Size dial maximum (inches)     |
| `MAT_W_MM`         | 304.8   | Mat width (12″)                |
| `MAT_H_MM`         | 304.8   | Mat height (12″ or 24″)        |

## Commands

Standard G-code plus `$` system commands:

| Command               | Description                       |
|-----------------------|-----------------------------------|
| `$help`               | Print help                        |
| `$files`              | List USB drive files              |
| `$upload n:content`   | Upload content to PSRAM buffer    |
| `$pause`              | Pause playback                    |
| `$resume`             | Resume playback                   |
| `$stop`               | Stop at once, lift the blade      |
| `$cut`                | Start the loaded file, or resume  |
| `$menu`               | Toggle menu on/off                |
| `$menu up/down/select/back` | Navigate menu             |
| `$hpgl`               | Force HPGL mode                   |
| `$gcode`              | Force G-code mode (or auto-detect)|
| `$status`             | Dump PlotterState as JSON         |
| `?`                   | Report position + pressure        |

## Plotter UI

### Modes

Toggle via keyboard keys or `PlotterState.mode`:

| Mode          | Key          | Description                       |
|---------------|--------------|-----------------------------------|
| Landscape     | (default)    | No transform                      |
| Portrait      | PORTRAIT     | 90° CW rotation (swap X↔Y, mirror)|
| Mix 'n Match  | MIXMATCH     | Tracked; file alternation TBD     |
| Quantity      | QUANTITY     | Stack file N times vertically     |
| Fit to Page   | FITPAGE      | Scale to fill mat bounds (AR)     |
| Fit to Length | FITLENGTH    | Scale to fit longer mat dimension |
| Auto Fill     | AUTOFILL     | Tile grid to fill mat (≤ 300)     |

### Functions

| Function     | Key          | Effect                                |
|--------------|--------------|---------------------------------------|
| Multi Cut    | MULTICUT     | Cycles Off → 2× → 3× → 4× passes     |
| Center Point | CENTERPOINT  | Offset coordinates so blade position becomes design centre (Landscape only) |
| Line Return  | LINERETURN   | After file replay, X returns to 0     |
| Flip         | FLIP         | Mirror X coordinates (X′ = X_MAX − X)|
| Paper Saver  | MATERIALSAVER| Toggle tracked; layout opt not implemented |

### Settings

Access via **Settings** key or `$menu` → Settings. Seven items:

1. **Language** — EN, FR, ES, DE
2. **Units** — in (1/4), in (1/10), cm, mm
3. **Multi Cut** — default pass count: 2, 3, or 4
4. **Mat Size** — 12×12″ or 12×24″
5. **Character Images** — Show or Hide preview
6. **WiFi** — plotter's own network name and password via Plotter keyboard (the web page accepts every symbol)
7. **Calibrate** — Speed Cal / Pressure Cal / Reset Cal (step through 5 detents, save to NVS)

### Display — 128×64 OLED Status View

Status layout on the 128×64 OLED:

```
[Land] [MixN] [Qty] [FPG] [FTL] [AF]  Snd PS   ← mode bar
X:+0.0 Y:+0.0            Size: 1.00"            ← position + size dial
Speed [▣▣▣▣▣]   Press [▣▣▣▣▣]                  ← speed/pressure bars (1–5)
MC:Off CP:Off LR:Off F:Off                      ← function toggles
Qty:1 Snd:ON Lang:EN Unit:in-1/4               ← status line
```

### Key Bindings (Status Mode)

Blade navigation (8-way arrow keys) moves the virtual blade position. Letter keys
(A–Z) and number keys (0–9) enter text into the on-screen character buffer.
Shift/Shift Lock toggle case. **CUT** starts the loaded file with the current
multi-cut and mode settings. **STOP** (dedicated pin) aborts any running operation.

## Pressure Control

PWM solenoid via a gate driver and IRLZ44N MOSFET. 5 kHz, 8-bit, LEDC channel 0.

**Do not connect the solenoid yet:** the supply is about 18 V but the solenoid was described as 12 V. Its resistance must
be measured and a duty limit added to the firmware first.

- **Speed potentiometer** (GPIO 2): maps ADC to 5 discrete levels via calibration.
  Each level maps to a feed rate (500–3000 mm/min).
- **Pressure potentiometer** (GPIO 1): maps ADC to 5 discrete levels via calibration.
  Each level maps to 0–100% solenoid duty (0, 25, 50, 75, 100).
- **G-code**: `M3 S<0-100>` engages solenoid at given pressure; `M5` disengages.
- **Priority**: G-code S-value > potentiometer.
- **Calibration**: Settings → Calibrate wizard reads each physical detent and saves ADC
  values to NVS. Runtime snaps to ±5% band around calibrated values. Fallback: equal
  5-way ADC split when uncalibrated.

## OLED Display

The original display is documented as a UG-2864ASYDT01 (SSD1325, 128×64, yellow on black, 4-wire SPI, 4 MHz maximum),
mounted upside down. The ESP32 drives it directly through a 5 V buffer; no Arduino is needed.

The firmware uses the U8g2 driver `U8G2_SSD1325_NHD_128X64_F_4W_HW_SPI` over hardware SPI, rotated 180° (`U8G2_R2`). Refresh rate is 4 Hz in status mode; the menu system
draws at its own pace.

## Dual-Core Architecture

| Core | Task                    | Responsibility                        |
|------|-------------------------|---------------------------------------|
| 0    | `motionTask`            | S-curve motion planner, fills the step |
|      |                         | buffer (stack 8192), no busy-wait     |
| 1    | Step timer interrupt    | Sends each step at its time           |
| 1    | Arduino `loop()`        | Serial, Wi-Fi, file I/O, pots,        |
|      |                         | keyboard, display, state machine      |

Communication between cores: `std::atomic<State>` `state`, a private member of
`PlotterController`, and the locked move queue in `StepperControl`. Solenoid PWM (LEDC) is
hardware-driven; keyboard scanning, beeps, and buttons use non-blocking timestamp-based state machines.

### Controller Architecture

All application state and logic lives in the `PlotterController` class (`plotter_controller.h/cpp`).
`main.cpp` is a thin shell (~26 lines) that instantiates `PlotterController ctrl;` and delegates
everything to it. The single `ctrl` global instance (defined in `main.cpp`) is declared
`extern` in the few modules that still need to call into it directly (`serial_cmd.cpp`,
`ota_update.cpp`, `knife_comp.cpp`). The old `src/globals.h` extern bridge has been
eliminated — all state is now private to `PlotterController` and accessed through
public accessor methods.

## File Formats

### SVG Parsing

On-device SVG `<path>` → G-code conversion. Supported commands:
`M`/`m`, `L`/`l`, `H`/`h`, `V`/`v`, `C`/`c`, `S`/`s`, `Q`/`q`, `T`/`t`, `Z`/`z`.

Bezier curves are approximated with line segments (configurable via
`SVG_CURVE_STEPS`). viewBox scaling preserves aspect ratio. Max file size 2 MB.
Magnification defaults to 1.0x on startup, adjustable via quadrature encoder in 0.1x steps up to 4.0x.

### HPGL (HP Graphics Language)

Auto-detected by two uppercase letters at line start. Alternatively force with
`$hpgl` or `$gcode`.

| Command | Action                                           |
|---------|--------------------------------------------------|
| `IN;`   | Initialise, pen up, position (0,0)               |
| `PU;`   | Pen up                                            |
| `PU x,y;` | Pen up + move to (x,y)                         |
| `PD;`   | Pen down (current pressure)                      |
| `PD x,y;` | Pen down + draw to (x,y)                       |
| `PA x,y;` | Plot absolute                                   |
| `PR x,y;` | Plot relative                                   |
| `SP n;` | Select pen (maps to pressure %, see config)      |
| `SC x1,y1,x2,y2;` | Set user-unit scaling (Inkscape compat)  |
| `IP x1,y1,x2,y2;` | Set input P1/P2 extents                       |

Scale: 1016 HPGL units per inch (40 units/mm). Override via `HPGL_UNITS_PER_MM`.
User-unit scaling via `SC`/`IP` is applied automatically when present in the file.

## Pending Firmware Changes

| Item | Now in the code | Needed for the new hardware |
|------|-----------------|-----------------------------|
| `STEP_PER_MM` | 63, estimated | Calibrate with a measured line |
| Solenoid | Up to 100% duty | Duty limit from the measured resistance |

Details are in [`Upgrade_Plan.md`](Upgrade_Plan.md), section 3.

## Project Structure

```
├── include/
│   ├── plotter_ui.h         Plotter UI spec constants, enums, PlotterState struct
├── src/
│   ├── config.h            Pin definitions, motion params, feature toggles, FIRMWARE_VERSION
│   ├── main.cpp            Entry point: thin shell (setup/loop/motionTask)
│   ├── plotter_controller.h/cpp   Central controller: all state, G-code/SVG/HPGL handlers, UI, mode transforms
│   ├── motion_profile.h    S-curve maths, no hardware access
│   ├── stepper.h/cpp       Move queue, timer-driven step output, homing
│   ├── gcode_parser.h/cpp  G-code interpreter (G0–G4, G28, G90/91, M3–M5, M92, M114 + arcs)
│   ├── hpgl_parser.h/cpp   HPGL interpreter (IN/PU/PD/PA/PR/SP/LT + SC/IP)
│   ├── job.h/cpp           Runs files and typed commands in order, modes, copies, pause
│   ├── knife_comp.h/cpp    Drag knife compensation (lift/pivot/lower corner sequence)
│   ├── usb_drive.h/cpp     Native USB OTG MSC driver + FAT32 reader + streaming read
│   ├── psram_buffer.h/cpp  PSRAM file buffer (4 MB pool, overflow error)
│   ├── svg_parser.h/cpp    SVG → G-code converter (paths + primitives + transforms)
│   ├── wifi_server.h/cpp   Async web server + WebSocket
│   ├── display.h/cpp       OLED (SSD1325 driver) — Plotter status view + menu + error + FW progress
│   └── menu.h/cpp          Plotter-style menu (Browse USB [dir nav], Settings [NVS], About, FW confirm)
├── scripts/
│   └── versioning.py       PlatformIO extra script: auto build number + versioned bin
├── test/
│   ├── test_hpgl_scanning/     HPGL bounding box scanner tests (unity)
│   ├── test_pause_functionality/ M0/M1 pause state machine tests (unity)
│   ├── test_svg_transforms/    SVG transform parsing tests (unity)
│   └── test_wifi_fallback/     WiFi station fallback tests (unity)
├── Hardware/               KiCad 10 schematic, project library, PDF, BOM
├── Upgrade_Plan.md         Hardware plan, pin map, open measurements, firmware to-do
├── platformio.ini          PlatformIO config, PSRAM, extra_scripts
├── version.txt             SemVer + build counter (auto-managed)
├── CHANGELOG.md            Release history per Keep a Changelog
├── AGENTS.md               Session context, architecture notes, open issues
├── PROJECTS.md             Per-project registry (commands, pins, gates, allowlists)
├── LESSONS.md              Portfolio-specific anti-patterns and gotchas
├── pipeline_checklist.md   Pipeline checklist template (§0/§2/§5)
├── envelope_template.md    ArtifactEnvelope template (§3)
└── README.md
```

## Development Workflow

This project follows the [ORCHESTRATION.agnostic.md](ORCHESTRATION.agnostic.md)
framework for task decomposition and subagent orchestration. Key files:

| File | Purpose |
|------|---------|
| `PROJECTS.md` | Build/test commands, pin table, verification ladder, permission allowlist, commit format, gate rules |
| `LESSONS.md` | 10 anti-patterns and gotchas from project history |
| `pipeline_checklist.md` | Copy-paste template for tracking pipeline phases per work unit |
| `envelope_template.md` | ArtifactEnvelope schema for Medium/Large tasks (§3 handoff) |
| `ORCHESTRATION.agnostic.md` | Framework rules (internal, not version-controlled) |

### Build & Test

```bash
# Build
~/.platformio/penv/bin/pio run

# Test
~/.platformio/penv/bin/pio test

# Upload
~/.platformio/penv/bin/pio run -t upload
```

### Pipeline Depth (per §0)

| Task Size | Pipeline |
|-----------|----------|
| Trivial | code → build → commit |
| Small | explore → code → build → test → commit |
| Medium/Large | Full pipeline with artifact envelope |

## Dependencies

- [ESPAsyncWebServer-esphome](https://github.com/esphome/ESPAsyncWebServer-esphome)
- [U8g2](https://github.com/olikraus/u8g2)

## License

MIT
