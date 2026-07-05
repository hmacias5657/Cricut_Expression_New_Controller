// globals.h — Temporary extern bridge during refactoring transition
// All globals defined in main.cpp are exposed here for access by 
// functions not yet extracted into modules.
// During Phase 3 (module extraction), these are removed one by one.
// During Phase 4.2 (global cleanup), this file is deleted.
#pragma once

#include <Arduino.h>
#include <atomic>
#include "types.h"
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
#if KBD_ENABLE
#include "keyboard.h"
#endif



// Global object instances (will be migrated into Controller during Phase 3)
extern StepperControl stepper;
extern GCodeParser parser;
extern HPGLParser hpgl;
extern USBDrive usbDrive;
extern PSRAMBuffer psramBuf;
extern PlotterServer wifiServer;
extern PlotterDisplay display;
extern PlotterMenu menu;
#if KBD_ENABLE
extern PlotterKeyboard kbd;
#endif

// State variables (will be migrated into Controller during Phase 3)
extern float currentZoom;
extern uint8_t encPrev;
extern PlotterState plotter;

// State machine
extern std::atomic<State> state;
extern std::atomic<bool> moveComplete;
extern unsigned long dwellUntil;
extern bool solenoidOn;
extern int potPressure;
extern int gcodePressure;
extern int smoothSpeed;
extern float currentFeed;
extern char serialBuf[GCODE_LINE_MAX];
extern size_t serialIdx;
extern bool menuActive;
extern bool hpglMode;

// File playback
extern size_t filePlayOffset;
extern char currentFilePath[80];

// Multi-cut tracking
extern int multiCutPass;

// Beep state
extern bool beeping;
extern unsigned long beepOffAt;
extern unsigned long beepNextAt;
extern int beepPatternIdx;
extern const int* beepPatternPtr;

// Post-cut action
extern PostCutAction postCutAction;

// Shift mode
extern int shiftMode;

// Mode/Function Transform State
extern ModeXForm modeXform;

// SVG plotting globals
extern bool svgPlotting;
extern float svgPrevX, svgPrevY;
extern char gcodePath[64];
extern float svgBbMinX, svgBbMinY, svgBbMaxX, svgBbMaxY;
extern bool svgBbValid;

// Parser function declarations for access from Controller
void onMove(float x, float y, float f);
void onSetSpeed(float f);
void onHome();
void onSolenoid(bool on, float pressure);
void onReport();
void onDwell(unsigned long ms);
void onError(const char* msg);
void onFile(const char* filename);
void onMenuPlot(const char* path);
void onFwUpdate(const char* path);
void onWiFiCmd(const char* cmd, size_t len);

// Module function declarations for access from Controller  
void handleSerial();
void updatePressure();
void updateSpeed();
void updateEncoder();
void handleButtons();
void handleKeyboard();
void updateBeep();
void pollUSB();
void loadCalibration();
void motionTask(void* param);
void beep(int freq, int duration);
void playFileFromBuffer();