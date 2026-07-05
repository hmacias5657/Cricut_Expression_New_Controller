// plotter_controller.cpp — PlotterController skeleton implementation

#include "plotter_controller.h"
#include <cstring>
#include "globals.h"
#include "calibration.h"
#include "pot_reader.h"
#include "serial_cmd.h"
#include "knife_comp.h"
#include <Preferences.h>

PlotterController::PlotterController() {}

PlotterController::~PlotterController() {}

void PlotterController::initialize() {
    Serial.begin(115200);
    Serial.printf("\nPlotter Firmware v%s (build %d)\n", FIRMWARE_VERSION, FIRMWARE_BUILD);
    Serial.println("Type $help for commands");

    pinMode(ENDSTOP_PIN, INPUT_PULLUP);
#if !KBD_ENABLE
  #if BTN_UP_PIN < 255
    pinMode(BTN_UP_PIN, INPUT_PULLUP);
  #endif
  #if BTN_DOWN_PIN < 255
    pinMode(BTN_DOWN_PIN, INPUT_PULLUP);
  #endif
  #if BTN_SELECT_PIN < 255
    pinMode(BTN_SELECT_PIN, INPUT_PULLUP);
  #endif
  #if BTN_BACK_PIN < 255
    pinMode(BTN_BACK_PIN, INPUT_PULLUP);
  #endif
#endif

    ledcSetup(SOLENOID_PWM_CH, SOLENOID_PWM_FREQ, SOLENOID_PWM_RES);
    ledcAttachPin(SOLENOID_PIN, SOLENOID_PWM_CH);
    ledcWrite(SOLENOID_PWM_CH, 0);

    stepper.init();

    // PSRAM buffer for file operations
    if (!psramBuf.begin()) {
        Serial.printf("error: %s\n", psramBuf.errorMsg());
    } else {
        Serial.printf("PSRAM buffer ready (%u bytes)\n", psramBuf.capacity());
    }

    // USB flash drive
    if (usbDrive.begin()) {
        Serial.println("USB host started");
    } else {
        Serial.println("USB host init failed");
    }

    GCodeParser::Callbacks cb;
    cb.onMove = [this](float x, float y, float f){ ::onMove(x, y, f); };
    cb.onSetSpeed = [this](float f){ ::onSetSpeed(f); };
    cb.onHome = [this](){ ::onHome(); };
    cb.onSolenoid = [this](bool on, float pressure){ ::onSolenoid(on, pressure); };
    cb.onReport = [this](){ ::onReport(); };
    cb.onDwell = [this](unsigned long ms){ ::onDwell(ms); };
    cb.onFile = [this](const char* filename){ ::onFile(filename); };
    cb.onPause = [this](){ ::state.store(PAUSED); ::beep(BEEP_FREQ, BEEP_SHORT_MS); };
    cb.onError = [this](const char* msg){ ::onError(msg); };
    parser.begin(cb);

    {
        HPGLParser::Callbacks hcb;
        hcb.onMove = [this](float x, float y, float f){ ::onMove(x, y, f); };
        hcb.onSolenoid = [this](bool on, float pressure){ ::onSolenoid(on, pressure); };
        hcb.onReport = [this](){ ::onReport(); };
        hcb.onError = [this](const char* msg){ ::onError(msg); };
        hpgl.begin(hcb);
        Serial.println("HPGL ready");
    }

    // Wire Plotter UI state
    display.setPlotterState(&plotter);
    menu.setPlotterState(&plotter);

    // Initialize WiFi credentials from config.h defaults, then NVS override
    strncpy(plotter.wifiSSID, WIFI_SSID, sizeof(plotter.wifiSSID) - 1);
    strncpy(plotter.wifiPass, WIFI_PASS, sizeof(plotter.wifiPass) - 1);
    {
        Preferences prefs;
        prefs.begin("plotter", true);
        String ssid = prefs.getString("wifi_ssid", "");
        String pass = prefs.getString("wifi_pass", "");
        if (ssid.length() > 0) {
            strncpy(plotter.wifiSSID, ssid.c_str(), sizeof(plotter.wifiSSID) - 1);
        }
        if (pass.length() > 0) {
            strncpy(plotter.wifiPass, pass.c_str(), sizeof(plotter.wifiPass) - 1);
        }
        prefs.end();
    }

    // Load calibration from NVS
    loadCalibration(plotter);

    memset(&modeXform, 0, sizeof(modeXform));

    display.begin();
    display.setState("IDLE");
    display.setPressure(DEFAULT_PRESSURE);
    display.setZoom(currentZoom);
    display.setSpeedLevel(plotter.speedLevel);
    display.setPressureLevel(plotter.pressureLevel);
    display.setSizeInches(plotter.sizeInches);

#if BUZZER_PIN >= 0
    ledcSetup(BUZZER_PWM_CH, BUZZER_PWM_FREQ, BUZZER_PWM_RES);
    ledcAttachPin(BUZZER_PIN, BUZZER_PWM_CH);
#endif
    ::beep(BEEP_FREQ, BEEP_SHORT_MS);
    delay(100);
    ::beep(BEEP_FREQ, BEEP_LONG_MS);

#if KBD_ENABLE
    kbd.begin();
    Serial.println("Keyboard OK");
#endif

    menu.begin();
    menu.setPlotCb(onMenuPlot);
    menu.setFwUpdateCb(onFwUpdate);
    menu.setUSBDrive(&usbDrive);

    // Quadrature encoder for zoom
    pinMode(ENC_A_PIN, INPUT_PULLUP);
    pinMode(ENC_B_PIN, INPUT_PULLUP);
    encPrev = (digitalRead(ENC_A_PIN) << 1) | digitalRead(ENC_B_PIN);

    // Speed pot initial read
    pinMode(SPEED_PIN, INPUT);
    updateSpeed(plotter, display, currentFeed, stepper);

    wifiServer.begin(plotter.wifiSSID, plotter.wifiPass, WIFI_AP_MODE);
    wifiServer.setCmdCallback(onWiFiCmd);

    display.setIP(WiFi.softAPIP().toString().c_str());

    xTaskCreatePinnedToCore(
        motionTask,
        "motion",
        8192,
        NULL,
        1,
        NULL,
        0
    );
}

void PlotterController::run() {
    handleSerial();
    updatePressure(plotter, display, solenoidOn, gcodePressure);
    updateSpeed(plotter, display, currentFeed, stepper);
    updateEncoder(currentZoom, encPrev, display);
#if !KBD_ENABLE
    handleButtons();
#else
    handleKeyboard();
#endif
    wifiServer.handleClient();

    // Poll USB host stack (required for native USB OTG host)
    pollUSB();

    // Restart WiFi if credentials changed via menu
    if (plotter.wifiChanged) {
        plotter.wifiChanged = false;
        Serial.printf("// restarting WiFi with SSID: %s\n", plotter.wifiSSID);
        wifiServer.begin(plotter.wifiSSID, plotter.wifiPass, WIFI_AP_MODE);
        display.setIP(WiFi.softAPIP().toString().c_str());
    }

    updateBeep();

    // Update display (fw update > error > menu > status)
    if (display.isFwUpdateMode()) {
        display.update();
    } else if (display.isErrorMode()) {
        display.update();
    } else if (menuActive) {
        display.drawMenu(menu);
    } else {
        display.update();
    }

    // STOP button check (dedicated pin, not in matrix)
#if KBD_ENABLE
    if (kbd.stopPressed()) {
        State s = state.load();
        if (s == RUNNING || s == PLAYING_SD || s == PAUSED) {
            psramBuf.clear();
            state.store(IDLE);
            stepper.stop();
            ::beep(BEEP_FREQ, BEEP_LONG_MS);
            Serial.println("// stopped");
        }
    }
#endif

    bool mc = moveComplete.exchange(false);
    if (mc) {
        display.setPosition(stepper.currentX(), stepper.currentY());
        Serial.println("ok");
    }

    // KNIFE_PIVOT: after pivot move completes, lower blade and continue
    if (state.load() == KNIFE_PIVOT && mc) {
        knifeExecutePending();
        if (!knifeHasPendingMove()) {
            state.store(RUNNING);
        }
    }

    switch (state.load()) {
        case DWELL:
            if (millis() >= dwellUntil) {
                state.store(IDLE);
                Serial.println("ok");
            }
            break;

        case PLAYING_SD: {
            ::playFileFromBuffer();
            // File finished — apply post-cut transforms + replay (non-blocking)
            if (state.load() == IDLE) {
                // Line Return: go back to X origin
                if (plotter.funcs.lineReturn && stepper.isHomed()) {
                    stepper.setTarget(0, stepper.currentY(), DEFAULT_FEED);
                    state.store(RUNNING);
                    postCutAction = POST_LINE_RETURN;
                    break;
                }

                // Multi-cut pass
                if (plotter.cutsRemaining > 0) {
                    plotter.cutsRemaining--;
                    if (plotter.cutsRemaining > 0 && currentFilePath[0]) {
                        bool ok = false;
                        if (usbDrive.isReady()) {
                            ok = usbDrive.loadFile(currentFilePath, psramBuf);
                        }
                        if (ok) {
                            filePlayOffset = 0;
                            postCutAction = POST_MULTI_CUT;
                            state.store(PLAYING_SD);
                            Serial.printf("// multi-cut pass %d/%d\n",
                                          plotter.cutsRemaining,
                                          plotter.funcs.multiCut + 1);
                            break;
                        }
                    }
                }

                // Quantity / Auto Fill replay
                if (modeXform.replayRemaining > 0 && currentFilePath[0]) {
                    modeXform.replayRemaining--;
                    bool ok = false;
                    if (usbDrive.isReady()) {
                        ok = usbDrive.loadFile(currentFilePath, psramBuf);
                    }
                    if (ok) {
                        ::onSolenoid(false, 0);
                        float copyOffX = 0, copyOffY = modeXform.replayOffY;
                        if (plotter.mode == MODE_AUTOFILL && modeXform.autoFillCols > 1) {
                            modeXform.autoFillCol++;
                            if (modeXform.autoFillCol >= modeXform.autoFillCols) {
                                modeXform.autoFillCol = 0;
                                modeXform.autoFillRow++;
                            }
                            copyOffX = modeXform.autoFillCol * modeXform.autoFillOffX;
                            copyOffY = modeXform.autoFillRow * modeXform.replayOffY;
                        }
                        float targetX = copyOffX;
                        float targetY = constrain(stepper.currentY() + copyOffY, 0, Y_MAX_MM);
                        stepper.setTarget(constrain(targetX, 0, X_MAX_MM), targetY, DEFAULT_FEED * 2);
                        state.store(RUNNING);
                        postCutAction = POST_REPLAY_COPY;
                        break;
                    }
                }
                plotter.cutsRemaining = 0;
                modeXform.replayRemaining = 0;
                postCutAction = POST_NONE;
            }
            break;
        }

        case PAUSED:
            stepper.enable(false);
            break;

        default:
            break;
    }

    // Non-blocking post-cut continuation
    if (mc && postCutAction != POST_NONE) {
        if (postCutAction == POST_LINE_RETURN) {
            postCutAction = POST_NONE;
            if (plotter.cutsRemaining > 0 && currentFilePath[0]) {
                bool ok = usbDrive.isReady() ? usbDrive.loadFile(currentFilePath, psramBuf) : false;
                if (ok) {
                    filePlayOffset = 0;
                    state.store(PLAYING_SD);
                    return;
                }
            }
            if (modeXform.replayRemaining > 0 && currentFilePath[0]) {
                bool ok = usbDrive.isReady() ? usbDrive.loadFile(currentFilePath, psramBuf) : false;
                if (ok) {
                    ::onSolenoid(false, 0);
                    float offY = modeXform.replayOffY;
                    float ty = constrain(stepper.currentY() + offY, 0, Y_MAX_MM);
                    stepper.setTarget(0, ty, DEFAULT_FEED * 2);
                    state.store(RUNNING);
                    postCutAction = POST_REPLAY_COPY;
                    return;
                }
            }
            plotter.cutsRemaining = 0;
            modeXform.replayRemaining = 0;
        } else if (postCutAction == POST_REPLAY_COPY) {
            postCutAction = POST_NONE;
            filePlayOffset = 0;
            state.store(PLAYING_SD);
            Serial.printf("// replay copy %d\n", modeXform.replayRemaining + 1);
        }
    }
}

void PlotterController::setCurrentFilePath(const char* path) {
    strncpy(currentFilePath, path, sizeof(currentFilePath) - 1);
    currentFilePath[sizeof(currentFilePath) - 1] = '\0';
}

void PlotterController::setupCallbacks() {}