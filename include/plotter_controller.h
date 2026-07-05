#pragma once

#include "types.h"

#include <Arduino.h>
#include <atomic>
#include <functional>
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

class PlotterController {
public:
    // Constructor and Destructor
    PlotterController();
    ~PlotterController();

    // Initialization method
    void initialize();

    // Main loop method
    void run();

    // Accessor methods for components when needed
    StepperControl& getStepper() { return stepper; }
    GCodeParser& getGCodeParser() { return parser; }
    HPGLParser& getHPGLParser() { return hpgl; }
    USBDrive& getUSBDrive() { return usbDrive; }
    PSRAMBuffer& getPSRAMBuffer() { return psramBuf; }
    PlotterServer& getWiFiServer() { return wifiServer; }
    PlotterDisplay& getDisplay() { return display; }
    PlotterMenu& getMenu() { return menu; }
#if KBD_ENABLE
    PlotterKeyboard& getKeyboard() { return kbd; }
#endif

    // State accessors
    std::atomic<State>& getState() { return state; }
    std::atomic<bool>& getMoveComplete() { return moveComplete; }
    unsigned long getDwellUntil() const { return dwellUntil; }
    void setDwellUntil(unsigned long value) { dwellUntil = value; }
    unsigned long getLastKbdScan() const { return lastKbdScan; }
    void setLastKbdScan(unsigned long value) { lastKbdScan = value; }
    bool getSolenoidOn() const { return solenoidOn; }
    void setSolenoidOn(bool value) { solenoidOn = value; }
    int getPotPressure() const { return potPressure; }
    void setPotPressure(int value) { potPressure = value; }
    int getGCodePressure() const { return gcodePressure; }
    void setGCodePressure(int value) { gcodePressure = value; }
    int getSmoothSpeed() const { return smoothSpeed; }
    void setSmoothSpeed(int value) { smoothSpeed = value; }
    int getSmoothPot() const { return smoothPot; }
    void setSmoothPot(int value) { smoothPot = value; }
    float getCurrentFeed() const { return currentFeed; }
    void setCurrentFeed(float value) { currentFeed = value; }
    const char* getSerialBuf() const { return serialBuf; }
    size_t getSerialIdx() const { return serialIdx; }
    void setSerialIdx(size_t value) { serialIdx = value; }
    bool getMenuActive() const { return menuActive; }
    void setMenuActive(bool value) { menuActive = value; }
    bool getHpglMode() const { return hpglMode; }
    void setHpglMode(bool value) { hpglMode = value; }

    // SVG plotting accessors
    bool getSvgPlotting() const { return svgPlotting; }
    void setSvgPlotting(bool value) { svgPlotting = value; }
    float getSvgPrevX() const { return svgPrevX; }
    void setSvgPrevX(float value) { svgPrevX = value; }
    float getSvgPrevY() const { return svgPrevY; }
    void setSvgPrevY(float value) { svgPrevY = value; }
    bool getSvgBbValid() const { return svgBbValid; }
    void setSvgBbValid(bool value) { svgBbValid = value; }

    // File playback accessors
    size_t getFilePlayOffset() const { return filePlayOffset; }
    void setFilePlayOffset(size_t value) { filePlayOffset = value; }
    const char* getCurrentFilePath() const { return currentFilePath; }
    void setCurrentFilePath(const char* path);

    // Multi-cut tracking
    int getMultiCutPass() const { return multiCutPass; }
    void setMultiCutPass(int value) { multiCutPass = value; }

    // Beep state
    bool getBeeping() const { return beeping; }
    void setBeeping(bool value) { beeping = value; }
    unsigned long getBeepOffAt() const { return beepOffAt; }
    void setBeepOffAt(unsigned long value) { beepOffAt = value; }
    unsigned long getBeepNextAt() const { return beepNextAt; }
    void setBeepNextAt(unsigned long value) { beepNextAt = value; }
    int getBeepPatternIdx() const { return beepPatternIdx; }
    void setBeepPatternIdx(int value) { beepPatternIdx = value; }
    const int* getBeepPatternPtr() const { return beepPatternPtr; }
    void setBeepPatternPtr(const int* value) { beepPatternPtr = value; }

    // Post cut action
    PostCutAction getPostCutAction() const { return postCutAction; }
    void setPostCutAction(PostCutAction value) { postCutAction = value; }

    // Shift mode
    int getShiftMode() const { return shiftMode; }
    void setShiftMode(int value) { shiftMode = value; }

    // Mode transform state
    const ModeXForm& getModeXform() const { return modeXform; }
    void setModeXform(const ModeXForm& value) { modeXform = value; }

    // Exposed for serial_cmd.cpp (write access to serial buffer)
    char* getSerialBuf() { return serialBuf; }
    PlotterState& getPlotterState() { return plotter; }
    float getCurrentZoom() const { return currentZoom; }
    void setCurrentZoom(float value) { currentZoom = value; }

    // Public callbacks
    void onSolenoid(bool on, float pressure);
    void onReport();
    void setupModeTransforms();

    // Public helpers
    void beep(int freq, int duration);
    void startCut();
    void usbError(const char* msg);

private:
    // Global object instances
    StepperControl stepper;
    GCodeParser parser;
    HPGLParser hpgl;
    USBDrive usbDrive;
    PSRAMBuffer psramBuf;
    PlotterServer wifiServer;
    PlotterDisplay display;
    PlotterMenu menu;
#if KBD_ENABLE
    PlotterKeyboard kbd;
#endif

    // Plotter Expression UI runtime state
    PlotterState plotter;

    // State machine
    std::atomic<State> state{IDLE};
    std::atomic<bool> moveComplete{false};
    unsigned long dwellUntil = 0;

    // Keyboard scan timing
    unsigned long lastKbdScan = 0;
    bool solenoidOn = false;
    int potPressure = DEFAULT_PRESSURE;
    int gcodePressure = -1;
    int smoothSpeed = -1;
    int smoothPot   = -1;
    float currentFeed = DEFAULT_FEED;
    char serialBuf[GCODE_LINE_MAX];
    size_t serialIdx = 0;
    bool menuActive = false;
    bool hpglMode = false;  // explicit HPGL mode; auto-detect when false

    // SVG plotting state
    bool svgPlotting = false;       // tracks whether SVG plotting is in progress
    float svgPrevX = 0, svgPrevY = 0; // last SVG pen position
    bool svgBbValid = false;        // whether SVG bounding box has been computed

    char gcodePath[64] = "";           // G-code filename generated from SVG
    float svgBbMinX = 0, svgBbMinY = 0, svgBbMaxX = 0, svgBbMaxY = 0; // SVG bbox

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

    // Magnification (SVG zoom) — defaults to 1.0x on startup
    float currentZoom = MAG_DEFAULT;

    // Quadrature encoder state
    uint8_t encPrev = 0;

    // Forward declarations for callback implementations
    void setupCallbacks();
    
    // G-code callback implementations
    void onMove(float x, float y, float f);
    void onSetSpeed(float f);
    void onHome();
    void onDwell(unsigned long ms);
    void onError(const char* msg);
    void onFile(const char* filename);
    
    // Helper functions
    void processLine(const char* line, size_t len = 0);
    void handleUpload(const char* data, size_t dataLen);
    void plotSVG(const char* path);
    void handleButtons();
    void handlePlotterKey(int key);
    void beepError();
    void updateBeep();
    void handleKeyboard();
    void playFileFromBuffer();
    void applyMoveTransform(float &x, float &y);
    void buildGcodePath(const char* svgPath, float zoom, char* out, size_t outSize);
    void svgMoveTo(float x, float y);
    void svgLineTo(float x, float y);
    void svgPenUp();
    void scanBoundingBox();
    void onMenuPlot(const char* path);
    void onFwUpdate(const char* path);
};