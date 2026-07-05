#include <Arduino.h>
#include <ctype.h>
#include <atomic>
#include <Preferences.h>
#include <Update.h>
#include "config.h"
#include "plotter_ui.h"
#include "stepper.h"
#include "gcode_parser.h"
#include "hpgl_parser.h"
#include "usb_drive.h"
#include "psram_buffer.h"
#include "wifi_server.h"
#include "display.h"
#include "menu.h"
#include "ota_update.h"
#include "svg_parser.h"
#include "knife_comp.h"
#if KBD_ENABLE
#include "keyboard.h"
#endif
#include "globals.h"
#include "serial_cmd.h"
#include "pot_reader.h"
#include "calibration.h"
#include "plotter_controller.h"

StepperControl stepper;
GCodeParser parser;
HPGLParser hpgl;
USBDrive   usbDrive;
PSRAMBuffer psramBuf;
PlotterServer wifiServer;
PlotterDisplay display;
PlotterMenu menu;

#if KBD_ENABLE
PlotterKeyboard kbd;
#endif

// Magnification (SVG zoom) — defaults to 1.0x on startup
float currentZoom = MAG_DEFAULT;

// Quadrature encoder state
uint8_t encPrev = 0;

// Plotter Expression UI runtime state
PlotterState plotter;

// State machine

std::atomic<State> state{IDLE};
std::atomic<bool> moveComplete{false};
unsigned long dwellUntil = 0;
bool solenoidOn = false;
int potPressure = DEFAULT_PRESSURE;
int gcodePressure = -1;
float currentFeed = DEFAULT_FEED;
char serialBuf[GCODE_LINE_MAX];
size_t serialIdx = 0;
bool menuActive = false;
bool hpglMode = false;  // explicit HPGL mode; auto-detect when false

// File playback from PSRAM buffer
size_t filePlayOffset = 0;   // current read position in psramBuf
char currentFilePath[80] = "";

// Multi-cut tracking
int multiCutPass = 0;

// Non-blocking beep state
bool beeping = false;
unsigned long beepOffAt = 0;
unsigned long beepNextAt = 0;
int beepPatternIdx = 0;
const int* beepPatternPtr = nullptr;

// Non-blocking post-cut action state

PostCutAction postCutAction = POST_NONE;

// Shift/character sequencing
int shiftMode = 0; // 0=normal, 1=shift, 2=shift-lock

// --- Mode/Function Transform State ---
ModeXForm modeXform;

// Forward declarations
void handleButtons();
void handlePlotterKey(int key);
void beep(int freq, int duration);
void beepError();
void startCut();
void playFileFromBuffer();
void usbError(const char* msg);

// Controller instance
PlotterController ctrl;

// Thin wrappers — will be removed when dependent modules are migrated to Controller
void onSolenoid(bool on, float pressure) { ctrl.onSolenoid(on, pressure); }
void onReport() { ctrl.onReport(); }

// --- Command routing ---

// ─── Non-blocking Beeper ────────────────────────────────────
#if BUZZER_PIN >= 0
void beep(int freq, int duration) {
    if (!plotter.soundOn) return;
    ledcWriteTone(BUZZER_PWM_CH, freq);
    beepOffAt = millis() + duration;
    beeping = true;
}

void beepError() {
    if (!plotter.soundOn) return;
    beepPatternPtr = (const int[]) BEEP_ERROR_PATTERN;
    beepPatternIdx = 0;
    beepNextAt = 0;
    beeping = true;
}

void updateBeep() {
    if (!beeping) return;
    unsigned long now = millis();

    if (beepPatternPtr) {
        // Multi-beep pattern mode
        if (now >= beepNextAt) {
            if (beepPatternPtr[beepPatternIdx] > 0) {
                ledcWriteTone(BUZZER_PWM_CH, BEEP_FREQ);
                beepOffAt = now + beepPatternPtr[beepPatternIdx];
                beepPatternIdx++;
                if (beepPatternPtr[beepPatternIdx] > 0) {
                    beepNextAt = beepOffAt + beepPatternPtr[beepPatternIdx];
                    beepPatternIdx++;
                } else {
                    beepNextAt = beepOffAt;
                    beepPatternIdx++;
                }
            } else {
                beeping = false;
                beepPatternPtr = nullptr;
                ledcWriteTone(BUZZER_PWM_CH, 0);
            }
        } else if (beepOffAt > 0 && now >= beepOffAt) {
            ledcWriteTone(BUZZER_PWM_CH, 0);
            beepOffAt = 0;
        }
    } else {
        // Single beep mode
        if (now >= beepOffAt) {
            ledcWriteTone(BUZZER_PWM_CH, 0);
            beeping = false;
        }
    }
}
#else
void beep(int, int) {}
void beepError() {}
void updateBeep() {}
#endif

// ─── Show error on display + sound beep pattern ─────────────
void usbError(const char* msg) {
    Serial.printf("error: %s\n", msg);
    display.setState(msg);
    display.showError(msg);
    beepError();
}

// ─── Start cut (applies multi-pass, modes, functions) ───────
void startCut() {
    if (state == RUNNING || state == PLAYING_SD) return;
    beep(BEEP_FREQ, BEEP_SHORT_MS);
    multiCutPass = 0;
    int passes = (plotter.funcs.multiCut > 0) ? (plotter.funcs.multiCut + 1) : 1;
    plotter.cutsRemaining = passes;
    Serial.printf("// cut started passes=%d mode=%d\n", passes, plotter.mode);
    if (currentFilePath[0] && (usbDrive.isReady() || psramBuf.isReady())) {
        if (usbDrive.isReady()) {
            usbDrive.loadFile(currentFilePath, psramBuf);
        }
        // Pre-compute mode transforms before playback
        ctrl.setupModeTransforms();
        filePlayOffset = 0;
        if (psramBuf.size() > 0) {
            state = PLAYING_SD;
        }
    }
}

// --- File playback from PSRAM buffer ---

void playFileFromBuffer() {
    if (!psramBuf.isReady() || psramBuf.size() == 0) {
        state = IDLE;
        return;
    }
    size_t end = psramBuf.size();
    char line[GCODE_LINE_MAX];

    while (filePlayOffset < end) {
        int i = 0;
        while (filePlayOffset < end && i < GCODE_LINE_MAX - 1) {
            char c = (char)psramBuf.at(filePlayOffset++);
            if (c == '\n') break;
            if (c == '\r') continue;
            line[i++] = c;
        }
        line[i] = '\0';

        const char* p = line;
        while (*p == ' ') p++;
        if (!*p || *p == ';' || *p == '(') continue;

        processLine(line);

        // Fill queue — yield only when queue is full or non-move state change
        if (stepper.isQueueFull()) return;
        if (state != PLAYING_SD) return;
    }

    // File fully consumed
    psramBuf.clear();
    state = IDLE;
    Serial.println("// done");
    wifiServer.broadcast("// done");
}

// --- Non-blocking Button handling ---

void handleButtons() {
    static unsigned long lastBtnTime = 0;
    unsigned long now = millis();
    if (now - lastBtnTime < BTN_DEBOUNCE_MS) return;

#if BTN_UP_PIN < 255
    static bool lastUp = HIGH;
    bool up = digitalRead(BTN_UP_PIN);
    if (up == LOW && lastUp == HIGH) {
        if (menuActive) menu.up();
        lastBtnTime = now;
    }
    lastUp = up;
#endif

#if BTN_DOWN_PIN < 255
    static bool lastDown = HIGH;
    bool down = digitalRead(BTN_DOWN_PIN);
    if (down == LOW && lastDown == HIGH) {
        if (menuActive) menu.down();
        lastBtnTime = now;
    }
    lastDown = down;
#endif

#if BTN_SELECT_PIN < 255
    static bool lastSel = HIGH;
    bool sel = digitalRead(BTN_SELECT_PIN);
    if (sel == LOW && lastSel == HIGH) {
        if (menuActive) menu.select();
        lastBtnTime = now;
    }
    lastSel = sel;
#endif

#if BTN_BACK_PIN < 255
    static bool lastBack = HIGH;
    bool back = digitalRead(BTN_BACK_PIN);
    if (back == LOW && lastBack == HIGH) {
        if (menuActive) menu.back();
        else { menuActive = true; display.showMenu(true); menu.begin(); }
        lastBtnTime = now;
    }
    lastBack = back;
#endif
}

// --- Keyboard handling (Plotter Expression full keymap) ---

#if KBD_ENABLE
static unsigned long lastKbdScan = 0;

void handlePlotterKey(int key) {
    beep(BEEP_FREQ, BEEP_SHORT_MS);

    // ── Global keys (work even in menu) ──
    switch (key) {
        case KEY_SOUNDONOFF:
            plotter.soundOn = !plotter.soundOn;
            Serial.printf("// sound %s\n", plotter.soundOn ? "ON" : "OFF");
            return;
        case KEY_SETTINGS:
            menuActive = !menuActive;
            display.showMenu(menuActive);
            if (menuActive) menu.begin();
            return;
        default:
            break;
    }

    // ── Menu mode: route navigation keys ──
    if (menuActive) {
        // If menu is in text editing mode, route ASCII keys
        if (menu.isEditing()) {
            if (key == KEY_OK || key == KEY_MOVERIGHT) {
                menu.feedConfirm();
            } else if (key == KEY_MOVELEFT || key == KEY_SETTINGS) {
                menu.feedCancel();
            } else if (key == KEY_BACKSPACE) {
                menu.feedBackspace();
            } else if (key >= KEY_A && key <= KEY_Z) {
                char c = 'A' + (key - KEY_A);
                if (shiftMode) c = tolower(c);
                menu.feedChar(c);
                if (shiftMode == 1) shiftMode = 0;
                plotter.shiftState = shiftMode;
            } else if (key >= KEY_0 && key <= KEY_9) {
                menu.feedChar('0' + (key - KEY_0));
            } else if (key == KEY_SPACE) {
                menu.feedChar(' ');
            } else if (key == KEY_MINUS) {
                menu.feedChar('-');
            } else if (key == KEY_PERIOD) {
                menu.feedChar('.');
            }
            return;
        }
        switch (key) {
            case KEY_MOVEUP:        menu.up();     break;
            case KEY_MOVEDN:        menu.down();   break;
            case KEY_MOVELEFT:      menu.back();   break;
            case KEY_MOVERIGHT:
            case KEY_CUT:
            case KEY_OK:            menu.select(); break;
            default:                                  break;
        }
        return;
    }

    // ── Status mode: Plotter Expression key actions ──
    switch (key) {
        // ── Blade Navigation (8-way) ──
        // (0,0) = upper-left; ▲ decreases Y, ▼ increases Y
        case KEY_MOVEUPLEFT:
            plotter.bladeX -= 1.0f; plotter.bladeY -= 1.0f; break;
        case KEY_MOVEUP:
            plotter.bladeY -= 1.0f; break;
        case KEY_MOVEUPRIGHT:
            plotter.bladeX += 1.0f; plotter.bladeY -= 1.0f; break;
        case KEY_MOVELEFT:
            plotter.bladeX -= 1.0f; break;
        case KEY_MOVERIGHT:
            plotter.bladeX += 1.0f; break;
        case KEY_MOVEDNLEFT:
            plotter.bladeX -= 1.0f; plotter.bladeY += 1.0f; break;
        case KEY_MOVEDN:
            plotter.bladeY += 1.0f; break;
        case KEY_MOVEDNRIGHT:
            plotter.bladeX += 1.0f; plotter.bladeY += 1.0f; break;

        // ── Shift / Shift Lock ──
        case KEY_SHIFT:
            shiftMode = (shiftMode == 1) ? 0 : 1;
            plotter.shiftState = shiftMode;
            break;
        case KEY_CUT_SHIFTLOCK:
            shiftMode = (shiftMode == 2) ? 0 : 2;
            plotter.shiftLock = (shiftMode == 2);
            plotter.shiftState = shiftMode;
            break;

        // ── Text entry ──
        case KEY_SPACE:
            if (plotter.charCount < MAX_ONSCREEN_CHARS) {
                plotter.chars[plotter.charCount++] = ' ';
                plotter.chars[plotter.charCount] = '\0';
            }
            break;
        case KEY_BACKSPACE:
            if (plotter.charCount > 0) {
                plotter.charCount--;
                plotter.chars[plotter.charCount] = '\0';
            }
            break;
        case KEY_CHARDISPLAY:
            memset(plotter.chars, 0, MAX_ONSCREEN_CHARS);
            plotter.charCount = 0;
            plotter.cursorPos = 0;
            Serial.println("// display cleared");
            break;
        case KEY_RESETALL:
            memset(plotter.chars, 0, MAX_ONSCREEN_CHARS);
            plotter.charCount = 0;
            plotter.cursorPos = 0;
            plotter.mode = MODE_LANDSCAPE;
            plotter.funcs = PlotterFunctions{};
            plotter.quantityCopies = 1;
            plotter.sizeInches = SIZE_DEFAULT_INCHES;
            memset(&modeXform, 0, sizeof(modeXform));
            shiftMode = 0;
            plotter.shiftState = 0;
            plotter.shiftLock = false;
            Serial.println("// all reset");
            break;
        case KEY_REPEATLAST:
            // Re-execute last file from buffer
            if (psramBuf.size() > 0) {
                filePlayOffset = 0;
                state = PLAYING_SD;
            }
            break;

        // ── Paper / Mat handling ──
        case KEY_LOADMAT:
            if (state == IDLE) {
                stepper.homeX();
                stepper.setTarget(0, 0, currentFeed);
                plotter.bladeX = 0;
                plotter.bladeY = 0;
                beep(BEEP_FREQ, BEEP_SHORT_MS);
                display.showError("Mat loaded");
            }
            break;
        case KEY_UNLOADMAT:
            if (state == IDLE) {
                stepper.setTarget(X_MAX_MM / 2, 0, currentFeed);
                beep(BEEP_FREQ, BEEP_SHORT_MS);
                display.showError("Remove mat");
            }
            break;
        case KEY_MATSIZE:
            plotter.matSize = (plotter.matSize == MAT_12X12) ? MAT_12X24 : MAT_12X12;
            Serial.printf("// mat size: %s\n", MAT_LABELS[plotter.matSize]);
            break;
        case KEY_SETCUTAREA:
            plotter.cutAreaX = plotter.bladeX;
            plotter.cutAreaY = plotter.bladeY;
            beep(BEEP_FREQ, BEEP_SHORT_MS);
            display.showError("Cut area set");
            break;
        case KEY_LOADLAST:
            if (currentFilePath[0] && (usbDrive.isReady() || psramBuf.isReady())) {
                if (usbDrive.isReady()) {
                    usbDrive.loadFile(currentFilePath, psramBuf);
                }
                startCut();
            } else {
                display.showError("No last file");
                beep(BEEP_FREQ, BEEP_SHORT_MS);
            }
            break;

        // ── Mode keys ──
        // Per manual: size modes (Fit to Page, Fit to Length, Auto Fill)
        // are mutually exclusive; Portrait, Mix 'n Match, Quantity can combine.
        case KEY_PORTRAIT:
            plotter.mode = (plotter.mode == MODE_PORTRAIT) ? MODE_LANDSCAPE : MODE_PORTRAIT;
            Serial.printf("// mode: %s\n", MODE_LABELS[plotter.mode]);
            break;
        case KEY_FITPAGE:
            if (plotter.mode != MODE_FITPAGE) {
                plotter.mode = MODE_FITPAGE;
                // Deselect other size modes
                plotter.quantityCopies = 1;
                plotter.autoFillCopies = AUTOFILL_MAX_COPIES;
            } else {
                plotter.mode = MODE_LANDSCAPE;
            }
            Serial.printf("// mode: %s\n", MODE_LABELS[plotter.mode]);
            break;
        case KEY_FITLENGTH:
            if (plotter.mode != MODE_FITLENGTH) {
                plotter.mode = MODE_FITLENGTH;
                plotter.quantityCopies = 1;
                plotter.autoFillCopies = AUTOFILL_MAX_COPIES;
            } else {
                plotter.mode = MODE_LANDSCAPE;
            }
            Serial.printf("// mode: %s\n", MODE_LABELS[plotter.mode]);
            break;
        case KEY_MIXMATCH:
            plotter.mode = (plotter.mode == MODE_MIXMATCH) ? MODE_LANDSCAPE : MODE_MIXMATCH;
            Serial.printf("// mode: %s\n", MODE_LABELS[plotter.mode]);
            break;
        case KEY_QUANTITY:
            if (plotter.mode != MODE_QUANTITY) {
                plotter.mode = MODE_QUANTITY;
                if (plotter.quantityCopies < 2) plotter.quantityCopies = 2;
                // Size modes off when using Quantity
                plotter.autoFillCopies = AUTOFILL_MAX_COPIES;
            } else {
                plotter.mode = MODE_LANDSCAPE;
            }
            Serial.printf("// mode: %s qty=%d\n", MODE_LABELS[plotter.mode], plotter.quantityCopies);
            break;
        case KEY_AUTOFILL:
            if (plotter.mode != MODE_AUTOFILL) {
                plotter.mode = MODE_AUTOFILL;
                // Size modes are mutually exclusive
                plotter.quantityCopies = 1;
            } else {
                plotter.mode = MODE_LANDSCAPE;
            }
            Serial.printf("// mode: %s\n", MODE_LABELS[plotter.mode]);
            break;
        case KEY_MATERIALSAVER:
            plotter.funcs.paperSaver = !plotter.funcs.paperSaver;
            Serial.printf("// paper saver %s\n", plotter.funcs.paperSaver ? "ON" : "OFF");
            break;

        // ── Function keys ──
        case KEY_MULTICUT:
            {
                uint8_t next = (plotter.funcs.multiCut + 1) % 4; // 0→1→2→3→0
                plotter.funcs.multiCut = next;
                const char* labels[] = {"Off", "2x", "3x", "4x"};
                Serial.printf("// multi cut: %s\n", labels[next]);
            }
            break;
        case KEY_CENTERPOINT:
            // Center Point only available in Landscape mode (per manual)
            if (plotter.mode == MODE_LANDSCAPE) {
                plotter.funcs.centerPoint = !plotter.funcs.centerPoint;
                Serial.printf("// center point %s\n", plotter.funcs.centerPoint ? "ON" : "OFF");
            } else {
                Serial.println("// center point requires landscape mode");
            }
            break;
        case KEY_LINERETURN:
            plotter.funcs.lineReturn = !plotter.funcs.lineReturn;
            break;
        case KEY_FLIP:
            plotter.funcs.flip = !plotter.funcs.flip;
            break;

        // ── Cut / Execute ──
        case KEY_CUT:
            startCut();
            break;

        // ── Menu / OK ──
        case KEY_OK:
            menuActive = true;
            display.showMenu(true);
            menu.begin();
            break;

        // ── Unmapped keys ──
        default:
            // Letter keys (A-Z, 0-9) go into character buffer
            if (key >= KEY_A && key <= KEY_Z) {
                char c = 'A' + (key - KEY_A);
                if (shiftMode) c = tolower(c);
                if (plotter.charCount < MAX_ONSCREEN_CHARS) {
                    plotter.chars[plotter.charCount++] = c;
                    plotter.chars[plotter.charCount] = '\0';
                }
                if (shiftMode == 1) shiftMode = 0; // momentary shift
                plotter.shiftState = shiftMode;
            } else if (key >= KEY_0 && key <= KEY_9) {
                char c = '0' + (key - KEY_0);
                if (plotter.charCount < MAX_ONSCREEN_CHARS) {
                    plotter.chars[plotter.charCount++] = c;
                    plotter.chars[plotter.charCount] = '\0';
                }
            }
            break;
    }

    // Constrain blade position to mat bounds
    float maxX = MAT_WIDTH_MM[plotter.matSize];
    float maxY = MAT_HEIGHT_MM[plotter.matSize];
    plotter.bladeX = constrain(plotter.bladeX, 0, maxX);
    plotter.bladeY = constrain(plotter.bladeY, 0, maxY);
    display.setPosition(plotter.bladeX, plotter.bladeY);
}

void handleKeyboard() {
    unsigned long now = millis();
    if (now - lastKbdScan < KBD_DEBOUNCE_MS) return;
    lastKbdScan = now;

    int key = kbd.scan();
    if (key < 0) return;

    handlePlotterKey(key);
}
#endif

// --- Core 0: Motion control task ---

void motionTask(void *pvParameters) {
    while (true) {
        if (state.load() == RUNNING) {
            stepper.run();
            if (!stepper.isRunning()) {
                state.store(IDLE);
                moveComplete.store(true);
            }
        }
        vTaskDelay(1);
    }
}

// --- Menu plot callback ---

// --- Setup ---

void setup() {
    ctrl.initialize();
}

// --- Main loop (Core 1) ---

void loop() {
    ctrl.run();
}
