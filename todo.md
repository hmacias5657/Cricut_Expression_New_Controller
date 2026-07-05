# Session 19 — Priority Todo

> ⚠️ Items 1.0-1.3 and 2.1-2.3 were already implemented in prior sessions
> (merged from session-17-improvements). Updated to reflect actual state.

> Generated: 2026-07-05  
> Codebase: Sessions 1–17 (firmware v1.0.0, build 4)
> [Phase 0 complete — PlotterController extracted, build passes]

## Intake

- **User request**: "Phase 0 — Extract PlotterController, refactoring foundation"
- **Clear**: yes
- **Affected projects**: C_Cut_E-plotter (firmware)
- **Size**: Large (Phases 1–3 individually are Medium)
- **Dependency graph**: Phase 0 → Phase 1 → Phase 2 → Phase 3 (sequential dependencies)

## Execute

---

## ✅ Phase 0 — Complete (commit 3ba3637)

### 0.1 — Audit & adapt `plotter_controller.h`
- Added 5 missing state variables (svgPlotting, svgPrevX/Y, svgBbValid, smoothPot, lastKbdScan)
- Header grew from 207→213 lines

### 0.2 — Create `plotter_controller.cpp`
- 339 lines with `initialize()` and `run()` methods
- Delegates to global functions in main.cpp via `::` scope resolution

### 0.3 — Create `globals.h` extern bridge
- 114 lines, extern declarations for all globals and module functions
- Enables transitional phase while modules are extracted

### 0.4 — Create `types.h`
- Shared type definitions: State enum, PostCutAction, ModeXForm
- Resolved triple-definition conflicts

### 0.5 — Build fixes (30+ errors → 0)
- Removed `static` from globals in main.cpp
- Removed duplicate methods from svg_parser.h
- Fixed callback lambda signatures (onMove takes 3 params)
- Fixed pre-existing bugs (showMessage→showError, currentFeed scope)

### Stats
- main.cpp: 1800 → 1491 lines
- Build: RAM 17.9% (58 KB), Flash 26.4% (882 KB)
- 7 files changed, +740/−379 lines

---

## 🔴 Phase 1 — Must Have (Quick Wins) — **ALL DONE**

### 1.0 · ✅ Implement stub/placeholder key actions

Real implementations in `src/main.cpp` `handlePlotterKey()`: `KEY_LOADMAT`,
`KEY_UNLOADMAT`, `KEY_SETCUTAREA`, `KEY_LOADLAST` all have real sequences.

### 1.1 · ✅ Wire STOP button to GPIO

`KBD_STOP` defined as GPIO 37 in `config.h`. Handled in
`plotter_controller.cpp` via `kbd.stopPressed()`.

### 1.2 · ✅ Fix HPGL bounding box for Fit to Page / Center Point

`scanBoundingBox()` in `main.cpp` auto-detects HPGL commands.

### 1.3 · ✅ G-code M0/M1 pause — wire to state machine

`gcode_parser.cpp` handles both M0 and M1, sets `state=PAUSED`.

---

## 🔴 Phase 1 — Active Priority (Pending Extraction)

### 1.4 · Split `main.cpp` into focused modules

Extract remaining modules into separate `.h/.cpp` files:

| # | Task | Target File | Status |
|---|------|-------------|--------|
| 1 | pot_reader extraction | `src/pot_reader.cpp/h` | ✅ Done (build verified) |
| 2 | calibration extraction | `src/calibration.cpp/h` | ✅ Done |
| 3 | serial_cmd extraction | `src/serial_cmd.cpp/h` | ✅ Done (build verified) |
| 4 | ota_update extraction | `src/ota_update.cpp/h` | ✅ Done (build verified) |

Phase 3 module extraction complete. Phase 4.2 globals.h cleanup done (removed redundant loadCalibration decl). Remaining backlog items in Phase 3/4.

Next: **[deferred]** global cleanup of `globals.h` extern bridge once all Phase 1 modules are extracted.

---

## 🟠 P2 — Should Have — **ALL DONE**

### 2.1 · ✅ WiFi station mode fallback

`wifi_server.cpp` supports both `WIFI_AP` and `WIFI_STA`.

### 2.2 · ✅ Size dial applied to output

`applyMoveTransform()` applies `sizeScale` to output paths.

### 2.3 · ✅ SVG `<g transform>` — support scale/rotate/skew

`svg_parser.h` has full `TransformMatrix` with scale/rotate/skew support.

---

## 🟡 P3 — Nice to Have

### 3.1a · G-code motion planner — ring buffer queue ✅
**Pipeline: Medium — Phase A complete**

`PLANNER_BUFFER` (16) was defined but unused. Phase A adds a 16-slot ring
buffer to `StepperControl`. `setTarget()` flushes + queues a single move
(backward compat). `queueMove()` adds to the queue without flushing.
`playFileFromBuffer()` fills the queue until full before yielding.
Knife compensation uses `setTarget()` for pivot sequences and `queueMove()`
for normal moves.

**RAM:** 18.2% (+0.3% from queue struct), **Flash:** 26.4% (no regression)

**Files:** `src/stepper.h`, `src/stepper.cpp`, `src/knife_comp.cpp`, `src/main.cpp`

### 3.1b · G-code motion planner — corner speed optimization ✅
**Pipeline: Medium — complete**

Adds `vEntry`/`vExit` to `PlannerMove` and `computeJunctionSpeed()` free
function. Junction speed is computed from the dot product of consecutive
move direction vectors. `vEntry` and `vEnd` cap `Vmax` in `planProfile()`,
reducing peak speed at sharp corners. Full continuous-velocity S-curve
refactoring (non-zero start/end velocity) deferred — speed capping alone
provides most practical benefit.

| Metric | Before | After |
|--------|--------|-------|
| RAM | 18.2% (59.5 KB) | 18.2% (59.7 KB) |
| Flash | 26.4% (882 KB) | 26.4% (883 KB) |

**Files:** `src/stepper.h`, `src/stepper.cpp`

### 3.2 · Paper Saver layout optimisation ✅
**Pipeline: Medium — complete (commit 9760d5e)**

When `plotter.funcs.paperSaver` is enabled, copy gaps in Quantity and
AutoFill modes are reduced from `COPY_GAP_MM` (2.0mm) to `PAPER_SAVER_GAP_MM`
(0.8mm). This packs more copies per mat.

- **config.h**: Added `PAPER_SAVER_GAP_MM 0.8f`
- **main.cpp** `setupModeTransforms()`: Replaced 5 hardcoded `2.0f` literals
  with a computed `float gap` variable that respects `paperSaver`
- Display already shows `PS`/`ps` on mode bar — no display changes needed

| Metric | Before | After |
|--------|--------|-------|
| RAM | 18.2% (59.7 KB) | 18.2% (59748 B, +44 B) |
| Flash | 26.4% (883 KB) | 26.4% (883249 B, unchanged) |

**Files:** `src/config.h`, `src/main.cpp`

### 3.3 · Mix 'n Match file alternation
**Pipeline: Medium**

Toggle is tracked but alternation between two loaded files not implemented.
Require two files loaded in PSRAM, alternate per cut.

**Files:** `src/main.cpp`, `src/menu.cpp`

### 3.4 · Encrypt WiFi password in NVS
**Pipeline: Medium**

Plaintext in NVS. Use `nvs_flash` encryption or at minimum obfuscate.

**File:** `src/main.cpp`

---

## 🔵 P4 — Polish / Hardening

### 4.1 · Hardware bring-up checklist
**Pipeline: Trivial**

- [ ] Verify keyboard matrix scanning (all 120+ keys)
- [ ] Test endstop homing with timeout
- [ ] Tune `STEP_PER_MM` for belt/pulley/microstepping
- [ ] Verify solenoid PWM (5 kHz, 8-bit, MOSFET)
- [ ] Test buzzer beep patterns
- [ ] Test USB flash drive enumeration + FAT32 reads
- [ ] Test HPGL with Inkscape output
- [ ] Test SVG with smooth curves (`S`/`T` commands)
- [ ] Test G2/G3 arcs
- [ ] Test knife compensation (square → clean corners)
- [ ] Test quad encoder zoom adjustment (0.1x–4.0x)
- [ ] Test pot calibration wizard
- [ ] Test OTA firmware update from USB

### 4.2 · Non-blocking firmware update
**Pipeline: Medium**

`performFirmwareUpdate()` blocks Core 1. Stream in the background and update
OLED from the loop.

**File:** `src/main.cpp`

---

## Build Verification

After each change, run:
```bash
~/.platformio/penv/bin/pio run
```

Target: RAM: 58 KB (17.9%), Flash: 882 KB (26.4%).

Baseline after Phase 0: RAM 58 KB / 327 KB, Flash 882 KB / 3264 KB

## Reference

Full detailed plan: `plan.md` (v4)

(End of file - total 160 lines)