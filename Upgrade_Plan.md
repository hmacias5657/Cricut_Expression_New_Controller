# Upgrade Plan: Original Cricut Expression Display + Prototype Schematic

Status: **APPROVED 2026-12-27.** Schematic rev 0.1 is in `Hardware/`. Waiting for measurements M1–M3 and the connector
pinouts. Firmware: pin map, display driver, PSRAM/flash settings and buzzer channel are updated and build; not tested on
hardware. The key lookup and step generation are also fixed. Steps per mm is set to
the estimate of 63 and needs calibration. The solenoid duty limit is pending.

## 1. Summary

1. **An Arduino is probably not needed.** The original display is documented as a UG-2864ASYDT01 OLED with an
   SSD1325 controller on 4-wire SPI. The ESP32-S3 can drive it directly through a 5 V buffer chip, and the U8g2
   library already used by this project supports the SSD1325.
2. **The current pin map cannot work on the ESP32-S3.** 11 of the GPIOs in `src/config.h` do not exist, or are not
   usable, on your ESP32-S3-N16R8 board. It looks like a classic-ESP32 map carried over to the S3.
3. **A complete new pin map fits** without an I/O expander or a second microcontroller (section 4).
4. **Three things must be measured on your machine** before anything is powered (section 7).
5. **All original-machine connectors are provisional** until you finish reverse-engineering them. The schematic will be
   corrected afterwards, and no PCB will be designed yet.

## 2. The original display

| Item | Finding | Source |
|---|---|---|
| Module | UG-2864ASYDT01, 128×64 OLED, SSD1325 | FreeExpression `display_oled.c` |
| Interface | 4-wire SPI, write-only (SCLK, SDIN, D/C#, CS#, RES#) | same |
| Max SPI clock | 4 MHz (250 ns minimum cycle) | module datasheet |
| Bare panel supplies | Logic 2.4–3.5 V (4 V absolute max), panel 14.25–15.75 V | module datasheet |
| Orientation | Mounted upside down; FreeExpression rotates 180° | `display_oled.c` |

Display header, 10-pin:

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 1 | GND | 6 | NC |
| 2 | Vcc | 7 | NC |
| 3 | D1 / SDIN (MOSI) | 8 | RES# |
| 4 | D0 / SCLK | 9 | CS# |
| 5 | D/C# | 10 | NC (see note) |

- **The bare panel does not accept 5 V logic, but the original 5 V ATmega1281 drove this header directly.** The
  display's carrier board must therefore handle level conversion and generate the 15 V. This is an inference, so
  it is measurement M1.
- **Pin 10:** hand-drawn notes for the related Cake board show a switched ~5 V rail here. Leave it unconnected.
- This pinout comes from one reverse-engineering project, and board revisions exist.

### Options

| | A. Direct SPI + 5 V buffer (recommended) | B. Arduino as display co-processor |
|---|---|---|
| Extra parts | One 74AHCT541 (also serves the keyboard) | ATmega328P/Nano, level shifting, second firmware |
| Firmware work | Change the U8g2 constructor and rotation | New protocol on both sides, two images to update |
| ESP32 pins | 5 | 3–4 |
| Benefit | Simplest and fastest | Only useful if the display turns out to be different |

Option B stays as the fallback if M1 shows that your display is not the SSD1325 version.

## 3. Conflicts in the original firmware

This section describes the firmware before the pin map update.

### 3.1 Unusable GPIOs (critical)

The installed SDK marks GPIO 22–25 as nonexistent on the S3. GPIO 26–32 serve the flash/PSRAM bus, 33–37 serve the
octal PSRAM on N16R8 (same as N8R8), and GPIO 22–34 are not on standard DevKitC-1 headers.

| Current function | GPIO | Problem |
|---|---|---|
| ENC_B | 23 | Does not exist |
| KBD_DATA / BTN_DOWN | 25 | Does not exist |
| KBD_ROW2 / BTN_SELECT | 22 | Does not exist |
| ENABLE | 26 | Flash/PSRAM bus; driving it can crash the chip |
| Y_DIR | 27 | Flash/PSRAM bus; same risk |
| SOLENOID | 32 | Flash/PSRAM bus; same risk |
| KBD_CLK / BTN_UP | 33 | Octal PSRAM, not on header |
| ENDSTOP | 34 | Octal PSRAM, not on header |
| POT (pressure) | 35 | Octal PSRAM, and not an ADC pin on the S3 |
| KBD_ROW0 | 36 | Octal PSRAM |
| KBD_STOP | 37 | Octal PSRAM; **the STOP button would not work** |

### 3.2 Other conflicts

| # | Conflict | Resolution |
|---|---|---|
| 1 | GPIO 4 is both OLED reset and KBD_ROW4. A pressed key could reset the display or short two outputs. | Separate pins |
| 2 | The driver class is for the SSD1322; the original display is an SSD1325 | `U8G2_SSD1325_NHD_128X64_F_4W_HW_SPI`, `U8G2_R2` |
| 3 | The display uses software SPI, which blocks the main loop, including the STOP check | Hardware SPI on GPIO 10–12 |
| 4 | `board_build.psram = enable` does not select octal PSRAM. The build defaults to quad mode, so the 4 MB buffer allocation would fail on N16R8. | `board_build.arduino.memory_type = qio_opi` |
| 4b | The project is configured for 8 MB flash; your board has 16 MB. It should still run, but half the flash is unused. | 16 MB flash size and `default_16MB.csv` |
| 5 | Solenoid (LEDC channel 0) and buzzer (channel 1) share one hardware timer. Every beep would change the solenoid PWM frequency. Hidden today because the buzzer is disabled. | Buzzer to channel 2 |
| 6 | The keyboard runs at 5 V and its shift register can drive 5 V onto a row line. ESP32 pins are not 5 V tolerant. | 74HC4050 on the inputs |
| 7 | `KBD_LED_EN` is not wired, so the key backlights stay off | Assigned a pin |

### 3.3 Related software bug (fixed)

The A–Z and 0–9 handling assumes key codes are consecutive, but they follow the keyboard layout. For example, S
types "B" and the digits never register. This affects text entry and the Wi-Fi editor
(`src/plotter_controller.cpp`, lines 988, 994, 1210 and 1219). Fixed with a lookup table,
`keyToChar()` in `src/keyboard.h`.

### 3.4 Motion problems to fix before cutting (fixed)

Found by reading `src/stepper.cpp`; not yet tested on hardware. Step rates below are for 1.8° motors at 1/16.

| # | Problem | Effect |
|---|---|---|
| 1 | Steps are generated in a task that runs once per millisecond, so they come in bursts instead of evenly spaced | Rough motion and possible stalls. At 63 steps/mm and 50 mm/s the motor needs about 3,150 even steps/s, but bursts can reach about 18,000/s. |
| 2 | When a move's time runs out, the position is set to the target even if some steps were never sent | Position error that builds up unnoticed |
| 3 | The motors are switched off after every move or queue of moves | The carriage or mat can shift between cuts |

Fixed: a hardware timer sends the steps, only steps actually sent are counted, and the motors switch off after an
idle timeout. This does not affect the schematic.

## 4. Proposed pin map (ESP32-S3-N16R8)

| GPIO | Signal | Dir | Notes |
|---|---|---|---|
| 1 | Pressure pot | In | ADC1, works with Wi-Fi on |
| 2 | Speed pot | In | ADC1 |
| 4 / 5 | X_STEP / X_DIR | Out | |
| 6 / 7 | Y_STEP / Y_DIR | Out | |
| 15 | Driver ENABLE | Out | 10 kΩ pull-up: motors off at boot |
| 16 | Solenoid PWM | Out | Pull-down: blade up at boot |
| 17 | Endstop | In | 10 kΩ pull-up + RC filter |
| 18 / 8 | ENC_A / ENC_B | In | Through 74HC4050 |
| 9 | OLED D/C# | Out | Through 74AHCT541 |
| 10 | OLED CS# | Out | Through 74AHCT541, pull-up |
| 11 | OLED MOSI | Out | Through 74AHCT541 |
| 12 | OLED SCK | Out | Through 74AHCT541 |
| 13 | OLED RES# | Out | Through 74AHCT541 |
| 14 / 21 | KBD_CLK / KBD_DATA | Out | Through 74AHCT541 |
| 48 | KBD_LED_EN | Out | Through 74AHCT541, pull-up: LEDs off at boot. RGB LED pin on v1.0 boards |
| 39, 40, 41, 42, 47 | KBD_ROW0–4 | In | Through 74HC4050. 39–42 are also external JTAG, which is given up |
| 38 | STOP button | In | Through 74HC4050. RGB LED pin on v1.1 boards |
| 46 | Buzzer | Out | Boot-strap pin; must stay low at reset, ensured by a pull-down |
| 19 / 20 | USB D− / D+ | I/O | Fixed |
| 43 / 44 | UART0 TX / RX | I/O | Programming and serial console |
| 3 | Spare | – | Boot-strap pin. The SPI driver parks its unused MISO input here (`OLED_MISO_UNUSED`) |
| 0, 45 | Do not use | – | Boot-strap pins |

No signal shares a pin. The four optional navigation buttons are dropped, since the original keyboard replaces them.
There is effectively **one spare pin**, so TMC2209 UART tuning is not included; microstepping is set by jumpers.

## 5. Proposed circuit (all through-hole)

DevKit and driver modules plug into sockets.

| Block | Main parts | Purpose |
|---|---|---|
| Power input | Barrel jack, fuse, reverse-polarity protection, TVS, bulk capacitor | Original adapter, nominally 18 V / 2.5 A per reseller listings |
| 5 V supply | R-78B5.0-2.0 (SIP-3, 2 A) | My load estimate is about 1.5 A worst case |
| Controller | ESP32-S3-N16R8 board in 2 × 22 sockets, dual footprint: right row at 25.40 mm (measured) or 22.86 mm (standard board) | 5 V feed through a Schottky diode and jumper, so USB and board supply cannot fight |
| 5 V outputs | 74AHCT541 (DIP-20) | Exactly 8 channels: 5 OLED + 3 keyboard |
| 5 V inputs | 2 × CD74HC4050E (DIP-16) at 3.3 V | #1: 5 rows + STOP. #2: encoder A/B, spare inputs grounded |
| Motors | 2 × TMC2209 StepStick modules, 100 µF each, MS1/MS2 jumpers | X and Y |
| Solenoid | DIP-8 MOSFET driver (TC4427A class) at 5 V, IRLZ44N, flyback diode | 3.3 V alone is marginal for driving an IRLZ44N gate |
| Dials | 3.3 V supply to pots, RC filters | Keeps the ADC inputs within range |
| Buzzer | PN2222A, passive buzzer, diode | |
| USB drive | USB-A socket, resettable fuse on 5 V | |
| Connectors | OLED 10-pin, keyboard 14-pin, dials, encoder, endstop, motors, solenoid | Final types depend on M2 |

Keyboard connector, from FreeExpression `keypad.c`: 1 GND, 2 Vcc, 3 STOP, 4 ROW4, 5 ROW3, 6 ROW2, 7 ROW0,
8 LED_EN (low = on), 9 ROW1, 10 CLK, 11 DATA, 12 test output, 13–14 NC.

### Design cautions

- **Motors:** the installed NEMA 17s are kept. Their label reads 42HD4027-01: 2-phase bipolar, **1.8°**, 1.5 A per phase,
  about 0.40–0.45 N·m (they were sold as 0.9°). They suit the TMC2209 directly. Start with the module current at about
  0.8 A RMS and raise it only if steps are lost; do not exceed the rating of the motor or the module.
- **Steps per mm:** the original firmware used about 400 steps/inch at quarter-stepping. Assuming 1.8° original motors
  and unchanged pulleys and gearing, 1.8° motors at 1/16 step give about **63 steps/mm** (about 0.016 mm per
  microstep). The firmware is now set to 63 (it was 80, which would give parts about 27% too large). Confirm by
  calibration.
- **Homing:** at 63 steps/mm the full 304.8 mm travel takes about 19,200 steps, within the 50,000-step limit.
- **Solenoid:** FreeExpression describes 12 V drive, but the supply is about 18 V. The firmware's 100% setting could
  overheat the coil, so a duty limit is needed once its resistance is known.
- **STOP is handled in software only.** Keep the power switch within reach during first tests.

## 6. KiCad deliverables

KiCad 10.0.9 is installed here, and I will target that version.

```
Hardware/
├── C_Cut_E-plotter.kicad_pro
├── C_Cut_E-plotter.kicad_sch   Top sheet
├── power.kicad_sch             Input, 5 V, protection
├── controller.kicad_sch        ESP32-S3 DevKit, USB-A
├── display_keyboard.kicad_sch  Buffers, OLED and keyboard connectors
├── motion.kicad_sch            TMC2209 modules, endstop, solenoid
├── controls.kicad_sch          Dials, encoder, buzzer
├── lib/                        Custom symbols: DevKitC-1, TMC2209 module
├── C_Cut_E-plotter.pdf         Printable schematic
└── BOM.csv
```

**Provisional connectors.** Each original-machine connector (display, keyboard, USB drive, pots, encoder) is
marked "PROVISIONAL" and connects by named signals only. Correcting a pinout then means moving labels at that connector,
not redrawing the circuit. You can send corrections as a simple table: connector, pin number, signal, voltage.


Through-hole footprints will be assigned to every part. PCB layout is not included.

**Checks:** KiCad's electrical rules check with no unexplained errors, plus a comparison of the exported netlist against
the section 4 pin map.

**Result, rev 0.1:** KiCad's electrical rules check reports 0 violations. The netlist matches the section 4 pin map, and
every display, keyboard, dial, encoder, endstop and USB signal was traced from GPIO to connector pin. This checks the
drawing against this plan; it cannot confirm the original machine's pinouts.

Details chosen while drawing:

- JP1 feeds the ESP32 from the 5 V supply; remove it when powering the board over USB.
- JP2 feeds the display; **leave it open until M1 is done.**
- JP3 and JP4 set microstepping for both axes; both open = 1/16.
- Reverse-polarity protection is an IRF9540N P-channel MOSFET with a 12 V gate clamp.
- 47 Ω series resistors on the display and keyboard clocks reduce ringing on the ribbon cables.
- The ESP32 board has a dual footprint. The left row is shared; the right row exists at 25.40 mm (your board) and
  22.86 mm (standard board), wired in parallel. Fit only one right-hand socket.
- TMC2209 module pins 12–14 differ between makers. Compare your module's labels with the symbol.

## 7. Measurements needed from you

The schematic can be drawn first, but **do not connect the display or motors until these are done.**

| # | Measure | Why |
|---|---|---|
| M1 | Display board: photos of both sides, part markings, and pin 1/pin 2 continuity to GND/Vcc. If the original board still works, the voltage on pin 2 and the high level on pins 3, 4, 5, 8 and 9. | Confirms controller, pinout and 5 V. If it is a 3.3 V interface, the OLED lines bypass the 5 V buffer. |
| M2 | Photos and pin pitch of the display, keyboard, dial, motor and solenoid connectors. Whether the size dial is a pot or an encoder (both exist). | Connector choice and wiring |
| M3 | Adapter voltage and polarity, solenoid resistance. **Motor done:** 42HD4027-01, 1.8°, 1.5 A | Protection, current limits, solenoid duty limit |
| M4 | **Done:** ESP32 board pin labels match the schematic; row spacing 25.40 mm | N16R8 boards come from several makers; confirms pin order |

## 8. Work sequence

1. You review this plan and answer section 9.
2. I create the KiCad project, run the checks and export the PDF and BOM.
3. You review the schematic and provide M1–M3 and the connector pinouts; I revise it if needed.
4. Firmware update, as a separate approval: pin map, SSD1325 driver, PSRAM and flash settings, buzzer channel, key
   lookup, step generation (3.4).
5. Breadboard bring-up in this order: 5 V supply, ESP32, display, keyboard, dials, motors, solenoid.

## 9. Decisions

| # | Question | Status |
|---|---|---|
| D1 | Drive the display directly, without the Arduino? | **Decided:** yes, option A |
| D2 | Motors | **Decided:** keep the installed NEMA 17s (42HD4027-01, 1.8°) |
| D3 | Controller board | **Decided:** ESP32-S3-N16R8; pin map unchanged |
| D4 | Motor drivers | **Decided:** TMC2209 on through-hole modules |
| D5 | PCB layout | **Decided:** none until the connectors are confirmed |

## 10. Sources

- [FreeExpression](https://github.com/markawilliamson/FreeExpression): `display_oled.c`, `keypad.c`, `dial.c`,
  `stepper.c`, `Connector pinout.txt`, `hackNotes.PDF`
- [UG-2864ASYDT01 datasheet](https://cdn-shop.adafruit.com/datasheets/UG-2864ASYDT01.pdf)
- [Cricut Hacking log](https://hackaday.io/project/187535/logs): independently reports the Expression V1 display
  working with the U8glib NHD 2.7" OLED driver
- [ESP32-S3-DevKitC-1 user guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/user_guide.html)
- Installed SDK (`soc_caps.h`, `adc_channel.h`, `esp32-hal-ledc.c`) and PlatformIO build scripts
