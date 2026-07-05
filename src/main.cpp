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

// Controller instance
PlotterController ctrl;

// Thin wrappers — will be removed when dependent modules are migrated to Controller
void onSolenoid(bool on, float pressure) { ctrl.onSolenoid(on, pressure); }
void onReport() { ctrl.onReport(); }

// Thin wrappers for modules not yet migrated to Controller
void beep(int freq, int duration) { ctrl.beep(freq, duration); }
void usbError(const char* msg) { ctrl.usbError(msg); }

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
