// plotter_controller.cpp — PlotterController skeleton implementation

#include "plotter_controller.h"
#include <cstring>
#include <ctype.h>
#include "svg_parser.h"
#include "calibration.h"
#include "pot_reader.h"
#include "serial_cmd.h"
#include "knife_comp.h"
#include "ota_update.h"
#include <Preferences.h>

extern void motionTask(void* param);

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
    cb.onMove = [this](float x, float y, float f){ this->onMove(x, y, f); };
    cb.onSetSpeed = [this](float f){ this->onSetSpeed(f); };
    cb.onHome = [this](){ this->onHome(); };
    cb.onSolenoid = [this](bool on, float pressure){ this->onSolenoid(on, pressure); };
    cb.onReport = [this](){ this->onReport(); };
    cb.onDwell = [this](unsigned long ms){ this->onDwell(ms); };
    cb.onFile = [this](const char* filename){ this->onFile(filename); };
    cb.onPause = [this](){ this->state.store(PAUSED); this->beep(BEEP_FREQ, BEEP_SHORT_MS); };
    cb.onError = [this](const char* msg){ this->onError(msg); };
    parser.begin(cb);

    {
        HPGLParser::Callbacks hcb;
        hcb.onMove = [this](float x, float y, float f){ this->onMove(x, y, f); };
        hcb.onSolenoid = [this](bool on, float pressure){ this->onSolenoid(on, pressure); };
        hcb.onReport = [this](){ this->onReport(); };
        hcb.onError = [this](const char* msg){ this->onError(msg); };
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
    this->beep(BEEP_FREQ, BEEP_SHORT_MS);
    delay(100);
    this->beep(BEEP_FREQ, BEEP_LONG_MS);

#if KBD_ENABLE
    kbd.begin();
    Serial.println("Keyboard OK");
#endif

    menu.begin();
    menu.setPlotCb([this](const char* path){ this->onMenuPlot(path); });
    menu.setFwUpdateCb([this](const char* path){ this->onFwUpdate(path); });
    menu.setUSBDrive(&usbDrive);

    // Quadrature encoder for zoom
    pinMode(ENC_A_PIN, INPUT_PULLUP);
    pinMode(ENC_B_PIN, INPUT_PULLUP);
    encPrev = (digitalRead(ENC_A_PIN) << 1) | digitalRead(ENC_B_PIN);

    // Speed pot initial read
    pinMode(SPEED_PIN, INPUT);
    updateSpeed(plotter, display, currentFeed, stepper);

    wifiServer.setCmdCallback(onWiFiCmd);
    wifiServer.begin(plotter.wifiSSID, plotter.wifiPass);
    display.setIP(wifiServer.address().c_str());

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
    updatePressure(plotter, display, solenoidOn, gcodePressure, potPressure);
    updateSpeed(plotter, display, currentFeed, stepper);
    updateEncoder(currentZoom, encPrev, display);
#if !KBD_ENABLE
    handleButtons();
#else
    handleKeyboard();
#endif
    if (wifiServer.handleClient()) display.setIP(wifiServer.address().c_str());

    // The plotter's own network was changed on the web page
    WifiCredentials ap;
    if (wifiServer.takeApChange(ap)) {
        strlcpy(plotter.wifiSSID, ap.ssid, sizeof(plotter.wifiSSID));
        strlcpy(plotter.wifiPass, ap.pass, sizeof(plotter.wifiPass));
        menu.saveWiFi();  // stores it and sets wifiChanged
    }

    // Poll USB host stack (required for native USB OTG host)
    pollUSB();

    // Restart WiFi if credentials changed via menu
    if (plotter.wifiChanged) {
        plotter.wifiChanged = false;
        Serial.printf("// restarting WiFi with SSID: %s\n", plotter.wifiSSID);
        wifiServer.begin(plotter.wifiSSID, plotter.wifiPass);
        display.setIP(wifiServer.address().c_str());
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
        if (s == RUNNING || s == PLAYING_SD || s == PAUSED || s == KNIFE_PIVOT || stepper.isRunning()) {
            psramBuf.clear();
            state.store(IDLE);
            stepper.stop();
            knifeCompReset();  // drop a waiting cut and track the real position
            this->beep(BEEP_FREQ, BEEP_LONG_MS);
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
            this->playFileFromBuffer();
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
                        this->onSolenoid(false, 0);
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
                    this->onSolenoid(false, 0);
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

// ─── G-code callback implementations ────────────────────────

void PlotterController::onMove(float x, float y, float f) {
    if (!stepper.isHomed()) {
        Serial.println("error: not homed");
        return;
    }
    applyMoveTransform(x, y);
    x = constrain(x, 0, X_MAX_MM);
    y = constrain(y, 0, Y_MAX_MM);
    bool penDown = solenoidOn;
    knifeMove(x, y, f, penDown);
    if (!knifeHasPendingMove()) {
        state = RUNNING;
    } else {
        state = KNIFE_PIVOT;
    }
    display.setPosition(x, y);
}

void PlotterController::onSetSpeed(float f) {
}

void PlotterController::onHome() {
    state = HOMING;
    stepper.homeX();
    state = IDLE;
    display.setPosition(X_MAX_MM, 0);
    Serial.println("ok");
}

void PlotterController::onSolenoid(bool on, float pressure) {
    solenoidOn = on;
    if (pressure >= 0) {
        gcodePressure = constrain((int)pressure, 0, 100);
    }
    int pct = (gcodePressure >= 0) ? gcodePressure : potPressure;
    pct = constrain(pct, 0, 100);
    int duty = on ? map(pct, 0, 100, 0, 255) : 0;
    ledcWrite(SOLENOID_PWM_CH, duty);
    display.setPressure(pct);
    Serial.printf("// solenoid %s  pressure:%d%%  duty:%d\n", on ? "DOWN" : "UP", pct, duty);
}

void PlotterController::onReport() {
    int pct = (gcodePressure >= 0) ? gcodePressure : potPressure;
    Serial.printf("X:%.2f Y:%.2f P:%d%% State:%d\n", stepper.currentX(), stepper.currentY(), pct, (int)state.load());
    char buf[96];
    snprintf(buf, sizeof(buf), "<X%.2f Y%.2f P:%d%%>", stepper.currentX(), stepper.currentY(), pct);
    wifiServer.broadcast(buf);
}

void PlotterController::onDwell(unsigned long ms) {
    dwellUntil = millis() + ms;
    state = DWELL;
}

void PlotterController::onError(const char* msg) {
    Serial.printf("error: %s\n", msg);
}

void PlotterController::onFile(const char* filename) {
    ::knifeCompReset();
    strncpy(currentFilePath, filename, sizeof(currentFilePath) - 1);

    if (usbDrive.isReady()) {
        if (usbDrive.loadFile(filename, psramBuf)) {
            filePlayOffset = 0;
            state = PLAYING_SD;
            Serial.printf("// playing %s from USB (%u bytes)\n", filename, psramBuf.size());
            return;
        }
    }

    if (psramBuf.isReady() && psramBuf.size() > 0) {
        filePlayOffset = 0;
        state = PLAYING_SD;
        Serial.printf("// playing from PSRAM buffer (%u bytes)\n", psramBuf.size());
        return;
    }

    Serial.printf("error: cannot open %s\n", filename);
}

// ─── Menu callback implementations ───────────────────────

void PlotterController::onMenuPlot(const char* path) {
    strncpy(currentFilePath, path, sizeof(currentFilePath) - 1);
    const char* ext = strrchr(path, '.');
    if (ext && (strcasecmp(ext, ".svg") == 0)) {
        plotSVG(path);
    } else {
        onFile(path);
    }
}

void PlotterController::onFwUpdate(const char* path) {
    menuActive = false;
    display.showMenu(false);
    ::performFirmwareUpdate(path, usbDrive, display);
    menuActive = true;
    display.showMenu(true);
    menu.begin();
}

// ─── Mode transform implementations ─────────────────────

void PlotterController::applyMoveTransform(float &x, float &y) {
    // 1. Flip (mirror X)
    if (plotter.funcs.flip) {
        x = X_MAX_MM - x;
    }

    // 2. Portrait (90° CW rotation around origin)
    if (plotter.mode == MODE_PORTRAIT) {
        float tmp = x;
        x = y;
        y = X_MAX_MM - tmp;
    }

    // 3. Fit to Page / Fit to Length scaling
    if (plotter.mode == MODE_FITPAGE || plotter.mode == MODE_FITLENGTH) {
        x *= modeXform.scaleX;
        y *= modeXform.scaleY;
    }

    // 4. Size dial scaling
    float sizeScale = plotter.sizeInches * 25.4f / 25.4f;
    x *= sizeScale;
    y *= sizeScale;

    // 5. Center Point offset
    if (plotter.funcs.centerPoint) {
        x += modeXform.centerOffX;
        y += modeXform.centerOffY;
    }
}

void PlotterController::scanBoundingBox() {
    bool isHPGL = false;
    size_t end = psramBuf.size();
    size_t off = 0;
    char line[GCODE_LINE_MAX];
    
    while (off < end && off < 200) {
        int i = 0;
        while (off < end && i < GCODE_LINE_MAX - 1) {
            char c = (char)psramBuf.at(off++);
            if (c == '\n') break;
            if (c == '\r') continue;
            line[i++] = c;
        }
        line[i] = '\0';
        const char* p = line;
        while (*p == ' ') p++;
        if (strlen(p) >= 2 && isalpha(p[0]) && isalpha(p[1])) {
            isHPGL = true;
            break;
        }
    }
    
    if (isHPGL) {
        HPGLParser::HPGLBBox hb = hpgl.hpglScanBBox(psramBuf.buffer(), psramBuf.size());
        if (hb.valid) {
            modeXform.bbMinX = hb.minX;
            modeXform.bbMaxX = hb.maxX;
            modeXform.bbMinY = hb.minY;
            modeXform.bbMaxY = hb.maxY;
            modeXform.bbValid = true;
            Serial.printf("// HPGL bbox: %.1f-%.1f X  %.1f-%.1f Y\n",
                          modeXform.bbMinX, modeXform.bbMaxX,
                          modeXform.bbMinY, modeXform.bbMaxY);
            return;
        }
    }
    
    modeXform.bbMinX = 1e10f; modeXform.bbMinY = 1e10f;
    modeXform.bbMaxX = -1e10f; modeXform.bbMaxY = -1e10f;
    size_t file_end = psramBuf.size();
    size_t file_off = 0;
    while (file_off < file_end) {
        int i = 0;
        while (file_off < file_end && i < GCODE_LINE_MAX - 1) {
            char c = (char)psramBuf.at(file_off++);
            if (c == '\n') break;
            if (c == '\r') continue;
            line[i++] = c;
        }
        line[i] = '\0';
        const char* p = line;
        while (*p == ' ') p++;
        if (p[0] != 'G' || (p[1] != '0' && p[1] != '1')) continue;
        float x = 0, y = 0;
        while (*p) {
            if ((*p == 'X' || *p == 'x')) { x = strtof(p + 1, (char**)&p); }
            else if ((*p == 'Y' || *p == 'y')) { y = strtof(p + 1, (char**)&p); }
            else { p++; }
        }
        if (x < modeXform.bbMinX) modeXform.bbMinX = x;
        if (x > modeXform.bbMaxX) modeXform.bbMaxX = x;
        if (y < modeXform.bbMinY) modeXform.bbMinY = y;
        if (y > modeXform.bbMaxY) modeXform.bbMaxY = y;
    }
    modeXform.bbValid = (modeXform.bbMaxX >= modeXform.bbMinX &&
                         modeXform.bbMaxY >= modeXform.bbMinY);
    Serial.printf("// bbox: %.1f-%.1f X  %.1f-%.1f Y\n",
                  modeXform.bbMinX, modeXform.bbMaxX,
                  modeXform.bbMinY, modeXform.bbMaxY);
}

void PlotterController::setupModeTransforms() {
    modeXform.scaleX = modeXform.scaleY = 1.0f;
    modeXform.centerOffX = modeXform.centerOffY = 0;

    bool needBBox = (plotter.mode == MODE_FITPAGE ||
                     plotter.mode == MODE_FITLENGTH ||
                     plotter.funcs.centerPoint);
    if (needBBox) scanBoundingBox();

    if (plotter.mode == MODE_FITPAGE && modeXform.bbValid) {
        float dw = modeXform.bbMaxX - modeXform.bbMinX;
        float dh = modeXform.bbMaxY - modeXform.bbMinY;
        if (dw > 0 && dh > 0) {
            float sx = MAT_WIDTH_MM[plotter.matSize] / dw;
            float sy = MAT_HEIGHT_MM[plotter.matSize] / dh;
            float s = (sx < sy) ? sx : sy;
            modeXform.scaleX = modeXform.scaleY = s;
            Serial.printf("// fit-to-page scale: %.3f\n", s);
        }
    }

    if (plotter.mode == MODE_FITLENGTH && modeXform.bbValid) {
        float dw = modeXform.bbMaxX - modeXform.bbMinX;
        float dh = modeXform.bbMaxY - modeXform.bbMinY;
        float matW = MAT_WIDTH_MM[plotter.matSize];
        float matH = MAT_HEIGHT_MM[plotter.matSize];
        float matLen = (matW > matH) ? matW : matH;
        float designLen = (dw > dh) ? dw : dh;
        if (designLen > 0) {
            float s = matLen / designLen;
            modeXform.scaleX = modeXform.scaleY = s;
            Serial.printf("// fit-to-length scale: %.3f\n", s);
        }
    }

    if (plotter.funcs.centerPoint && modeXform.bbValid) {
        float cx = (modeXform.bbMinX + modeXform.bbMaxX) / 2.0f;
        float cy = (modeXform.bbMinY + modeXform.bbMaxY) / 2.0f;
        modeXform.centerOffX = plotter.bladeX - cx * modeXform.scaleX;
        modeXform.centerOffY = plotter.bladeY - cy * modeXform.scaleY;
        Serial.printf("// center offset: %.1f, %.1f\n",
                      modeXform.centerOffX, modeXform.centerOffY);
    }

    if (plotter.mode == MODE_QUANTITY && plotter.quantityCopies > 1) {
        float gap = plotter.funcs.paperSaver ? PAPER_SAVER_GAP_MM : COPY_GAP_MM;
        modeXform.replayRemaining = plotter.quantityCopies - 1;
        if (modeXform.bbValid) {
            float h = (modeXform.bbMaxY - modeXform.bbMinY) * modeXform.scaleY;
            modeXform.replayOffY = h + gap;
        } else {
            modeXform.replayOffY = 10.0f;
        }
        Serial.printf("// quantity: %d copies, Y-offset %.1f\n",
                      plotter.quantityCopies, modeXform.replayOffY);
    }

    if (plotter.mode == MODE_AUTOFILL) {
        float gap = plotter.funcs.paperSaver ? PAPER_SAVER_GAP_MM : COPY_GAP_MM;
        modeXform.replayRemaining = AUTOFILL_MAX_COPIES;
        modeXform.autoFillCol = 0;
        modeXform.autoFillRow = 0;
        if (modeXform.bbValid) {
            float cw = (modeXform.bbMaxX - modeXform.bbMinX) * modeXform.scaleX;
            float ch = (modeXform.bbMaxY - modeXform.bbMinY) * modeXform.scaleY;
            if (cw < 1) cw = 10; if (ch < 1) ch = 10;
            modeXform.autoFillCols = (int)(MAT_WIDTH_MM[plotter.matSize] / (cw + gap));
            if (modeXform.autoFillCols < 1) modeXform.autoFillCols = 1;
            int rows = (int)(MAT_HEIGHT_MM[plotter.matSize] / (ch + gap));
            if (rows < 1) rows = 1;
            int total = modeXform.autoFillCols * rows;
            if (total > AUTOFILL_MAX_COPIES) total = AUTOFILL_MAX_COPIES;
            modeXform.replayRemaining = total - 1;
            modeXform.replayOffY = ch + gap;
            modeXform.autoFillOffX = cw + gap;
            Serial.printf("// auto-fill: %dx%d = %d copies\n",
                          modeXform.autoFillCols, rows, total);
        } else {
            modeXform.replayOffY = 10.0f;
            modeXform.autoFillOffX = 10.0f;
            modeXform.autoFillCols = 1;
        }
    }
}

// ─── SVG callback implementations ────────────────────────

void PlotterController::svgMoveTo(float x, float y) {
    svgPrevX = x; svgPrevY = y;
    if (x < svgBbMinX) svgBbMinX = x;
    if (x > svgBbMaxX) svgBbMaxX = x;
    if (y < svgBbMinY) svgBbMinY = y;
    if (y > svgBbMaxY) svgBbMaxY = y;
    svgBbValid = true;
    char line[64];
    int n = snprintf(line, sizeof(line), "G0 X%.3f Y%.3f\n", x, y);
    psramBuf.write((uint8_t*)line, n);
}

void PlotterController::svgLineTo(float x, float y) {
    svgPrevX = x; svgPrevY = y;
    if (x < svgBbMinX) svgBbMinX = x;
    if (x > svgBbMaxX) svgBbMaxX = x;
    if (y < svgBbMinY) svgBbMinY = y;
    if (y > svgBbMaxY) svgBbMaxY = y;
    svgBbValid = true;
    char line[64];
    int n = snprintf(line, sizeof(line), "G1 X%.3f Y%.3f F%.0f\n", x, y, (float)currentFeed);
    psramBuf.write((uint8_t*)line, n);
}

void PlotterController::svgPenUp() {
    psramBuf.write((uint8_t*)"M5\n", 3);
}

void PlotterController::buildGcodePath(const char* svgPath, float zoom, char* out, size_t outSize) {
    const char* slash = strrchr(svgPath, '/');
    const char* base = slash ? slash + 1 : svgPath;
    char baseName[9];
    int bi = 0;
    while (*base && *base != '.' && bi < 8)
        baseName[bi++] = toupper((unsigned char)*base++);
    while (bi < 8) baseName[bi++] = ' ';
    baseName[8] = '\0';
    while (bi > 0 && baseName[bi - 1] == ' ') bi--;
    baseName[bi] = '\0';

    int passes = (plotter.funcs.multiCut > 0) ? (plotter.funcs.multiCut + 1) : 1;
    if (passes > 1) {
        int zoomCode = (int)(zoom * 10.0f + 0.5f);
        if (zoomCode > 99) zoomCode = 99;
        if (zoomCode < 0) zoomCode = 0;
        int maxBase = 5;
        if (bi > maxBase) bi = maxBase;
        baseName[bi] = '\0';
        snprintf(out, outSize, "/GCODE/%.5sM%02d.GCO", baseName, zoomCode);
    } else {
        snprintf(out, outSize, "/GCODE/%.8s.GCO", baseName);
    }
}

void PlotterController::plotSVG(const char* path) {
    bool loaded = false;
    if (usbDrive.isReady()) {
        loaded = usbDrive.loadFile(path, psramBuf);
    }
    if (!loaded && psramBuf.isReady() && psramBuf.size() > 0) {
        loaded = true;
    }
    if (!loaded) {
        Serial.printf("error: cannot open %s\n", path);
        return;
    }

    size_t len = psramBuf.size();
    if (len > SVG_MAX_FILE_SIZE) {
        Serial.printf("error: SVG too large (%zu)\n", len);
        psramBuf.clear();
        return;
    }

    char* svgSrc = (char*)ps_malloc(len + 1);
    if (!svgSrc) {
        Serial.println("error: out of memory for SVG copy");
        psramBuf.clear();
        return;
    }
    memcpy(svgSrc, psramBuf.buffer(), len);
    svgSrc[len] = '\0';

    psramBuf.clear();
    psramBuf.begin();

    svgPlotting = true;
    svgBbMinX = svgBbMinY = 1e10f;
    svgBbMaxX = svgBbMaxY = -1e10f;
    svgBbValid = false;
    if (!stepper.isHomed()) {
        stepper.homeX();
        display.setPosition(X_MAX_MM, 0);
    }

    SVGParser svg;
    svg.setZoom(currentZoom);
    SVGParser::Callbacks cb;
    cb.onMoveTo = [this](float x, float y){ this->svgMoveTo(x, y); };
    cb.onLineTo = [this](float x, float y){ this->svgLineTo(x, y); };
    cb.onPenUp = [this](){ this->svgPenUp(); };

    bool parseOk = svg.parse(svgSrc, len, cb);
    free(svgSrc);

    if (!parseOk) {
        Serial.println("error: no paths found in SVG");
        psramBuf.clear();
        svgPlotting = false;
        return;
    }

    Serial.printf("// SVG: %d paths -> %u bytes G-code\n",
                  svg.info().pathCount, psramBuf.size());

    int passes = (plotter.funcs.multiCut > 0) ? (plotter.funcs.multiCut + 1) : 1;
    if (passes > 1 && usbDrive.isReady()) {
        buildGcodePath(path, currentZoom, gcodePath, sizeof(gcodePath));
        usbDrive.makeDir("/GCODE");
        if (!usbDrive.exists(gcodePath)) {
            if (usbDrive.writeFile(gcodePath, (const uint8_t*)psramBuf.buffer(), psramBuf.size())) {
                Serial.printf("// saved G-code to %s\n", gcodePath);
            } else {
                Serial.println("error: failed to save G-code to USB");
                gcodePath[0] = '\0';
            }
        } else {
            Serial.printf("// reusing existing %s\n", gcodePath);
        }
        if (gcodePath[0]) {
            strncpy(currentFilePath, gcodePath, sizeof(currentFilePath) - 1);
        }
    } else {
        strncpy(currentFilePath, path, sizeof(currentFilePath) - 1);
        gcodePath[0] = '\0';
    }

    filePlayOffset = 0;
    state = PLAYING_SD;
    svgPlotting = false;
}

// ─── Beeper ──────────────────────────────────────────────

#if BUZZER_PIN >= 0
void PlotterController::beep(int freq, int duration) {
    if (!plotter.soundOn) return;
    ledcWriteTone(BUZZER_PWM_CH, freq);
    beepOffAt = millis() + duration;
    beeping = true;
}

void PlotterController::beepError() {
    if (!plotter.soundOn) return;
    static const int pattern[] = BEEP_ERROR_PATTERN;
    beepPatternPtr = pattern;
    beepPatternIdx = 0;
    beepNextAt = 0;
    beeping = true;
}

void PlotterController::updateBeep() {
    if (!beeping) return;
    unsigned long now = millis();

    if (beepPatternPtr) {
        if (now >= beepNextAt) {
            if (beepPatternPtr[beepPatternIdx] > 0) {
                ledcWriteTone(BUZZER_PWM_CH, BEEP_FREQ);
                beepOffAt = now + beepPatternPtr[beepPatternIdx];
                beepPatternIdx++;
                if (beepPatternPtr[beepPatternIdx] > 0) {
                    beepNextAt = beepOffAt + beepPatternPtr[beepPatternIdx];
                    beepPatternIdx++;
                } else {
                    // End marker: stay on it so the next pass stops the pattern
                    beepNextAt = beepOffAt;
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
        if (now >= beepOffAt) {
            ledcWriteTone(BUZZER_PWM_CH, 0);
            beeping = false;
        }
    }
}
#else
void PlotterController::beep(int, int) {}
void PlotterController::beepError() {}
void PlotterController::updateBeep() {}
#endif

// ─── Error display + beep ──────────────────────────────────

void PlotterController::usbError(const char* msg) {
    Serial.printf("error: %s\n", msg);
    display.setState(msg);
    display.showError(msg);
    beepError();
}

// ─── Start cut ─────────────────────────────────────────────

void PlotterController::startCut() {
    if (this->state == RUNNING || this->state == PLAYING_SD) return;
    this->beep(BEEP_FREQ, BEEP_SHORT_MS);
    this->multiCutPass = 0;
    int passes = (this->plotter.funcs.multiCut > 0) ? (this->plotter.funcs.multiCut + 1) : 1;
    this->plotter.cutsRemaining = passes;
    Serial.printf("// cut started passes=%d mode=%d\n", passes, this->plotter.mode);
    if (this->currentFilePath[0] && (this->usbDrive.isReady() || this->psramBuf.isReady())) {
        if (this->usbDrive.isReady()) {
            this->usbDrive.loadFile(this->currentFilePath, this->psramBuf);
        }
        this->setupModeTransforms();
        this->filePlayOffset = 0;
        if (this->psramBuf.size() > 0) {
            this->state = PLAYING_SD;
        }
    }
}

// ─── File playback from PSRAM buffer ───────────────────────

void PlotterController::playFileFromBuffer() {
    if (!this->psramBuf.isReady() || this->psramBuf.size() == 0) {
        this->state = IDLE;
        return;
    }
    size_t end = this->psramBuf.size();
    char line[GCODE_LINE_MAX];

    while (this->filePlayOffset < end) {
        int i = 0;
        while (this->filePlayOffset < end && i < GCODE_LINE_MAX - 1) {
            char c = (char)this->psramBuf.at(this->filePlayOffset++);
            if (c == '\n') break;
            if (c == '\r') continue;
            line[i++] = c;
        }
        line[i] = '\0';

        const char* p = line;
        while (*p == ' ') p++;
        if (!*p || *p == ';' || *p == '(') continue;

        ::processLine(line);

        if (this->stepper.isQueueFull()) return;
        if (this->state != PLAYING_SD) return;
    }

    this->psramBuf.clear();
    this->state = IDLE;
    Serial.println("// done");
    this->wifiServer.broadcast("// done");
}

// ─── Non-blocking button handling ──────────────────────────

void PlotterController::handleButtons() {
    static unsigned long lastBtnTime = 0;
    unsigned long now = millis();
    if (now - lastBtnTime < BTN_DEBOUNCE_MS) return;

#if BTN_UP_PIN < 255
    static bool lastUp = HIGH;
    bool up = digitalRead(BTN_UP_PIN);
    if (up == LOW && lastUp == HIGH) {
        if (this->menuActive) this->menu.up();
        lastBtnTime = now;
    }
    lastUp = up;
#endif

#if BTN_DOWN_PIN < 255
    static bool lastDown = HIGH;
    bool down = digitalRead(BTN_DOWN_PIN);
    if (down == LOW && lastDown == HIGH) {
        if (this->menuActive) this->menu.down();
        lastBtnTime = now;
    }
    lastDown = down;
#endif

#if BTN_SELECT_PIN < 255
    static bool lastSel = HIGH;
    bool sel = digitalRead(BTN_SELECT_PIN);
    if (sel == LOW && lastSel == HIGH) {
        if (this->menuActive) this->menu.select();
        lastBtnTime = now;
    }
    lastSel = sel;
#endif

#if BTN_BACK_PIN < 255
    static bool lastBack = HIGH;
    bool back = digitalRead(BTN_BACK_PIN);
    if (back == LOW && lastBack == HIGH) {
        if (this->menuActive) this->menu.back();
        else { this->menuActive = true; this->display.showMenu(true); this->menu.begin(); }
        lastBtnTime = now;
    }
    lastBack = back;
#endif
}

// ─── Key handling ─────────────────────────────────────────

void PlotterController::handlePlotterKey(int key) {
    this->beep(BEEP_FREQ, BEEP_SHORT_MS);

    // ── Global keys (work even in menu) ──
    switch (key) {
        case KEY_SOUNDONOFF:
            this->plotter.soundOn = !this->plotter.soundOn;
            Serial.printf("// sound %s\n", this->plotter.soundOn ? "ON" : "OFF");
            return;
        case KEY_SETTINGS:
            this->menuActive = !this->menuActive;
            this->display.showMenu(this->menuActive);
            if (this->menuActive) this->menu.begin();
            return;
        case KEY_SHIFT:
        case KEY_CUT_SHIFTLOCK: {
            int mode = (key == KEY_SHIFT) ? 1 : 2;
            this->shiftMode = (this->shiftMode == mode) ? 0 : mode;
            this->plotter.shiftState = this->shiftMode;
            this->plotter.shiftLock = (this->shiftMode == 2);
            return;
        }
        default:
            break;
    }

    // ── Menu mode: route navigation keys ──
    if (this->menuActive) {
        if (this->menu.isEditing()) {
            if (key == KEY_OK || key == KEY_MOVERIGHT) {
                this->menu.feedConfirm();
            } else if (key == KEY_MOVELEFT || key == KEY_SETTINGS) {
                this->menu.feedCancel();
            } else if (key == KEY_BACKSPACE) {
                this->menu.feedBackspace();
            } else if (isalpha(keyToChar(key))) {
                char c = keyToChar(key);
                if (this->shiftMode) c = tolower(c);
                this->menu.feedChar(c);
                if (this->shiftMode == 1) this->shiftMode = 0;
                this->plotter.shiftState = this->shiftMode;
            } else if (isdigit(keyToChar(key))) {
                this->menu.feedChar(keyToChar(key));
            } else if (key == KEY_SPACE) {
                this->menu.feedChar(' ');
            } else if (key == KEY_MINUS) {
                this->menu.feedChar('-');
            } else if (key == KEY_PERIOD) {
                this->menu.feedChar('.');
            }
            return;
        }
        switch (key) {
            case KEY_MOVEUP:        this->menu.up();     break;
            case KEY_MOVEDN:        this->menu.down();   break;
            case KEY_MOVELEFT:      this->menu.back();   break;
            case KEY_MOVERIGHT:
            case KEY_CUT:
            case KEY_OK:            this->menu.select(); break;
            default:                                       break;
        }
        return;
    }

    // ── Status mode: Plotter Expression key actions ──
    switch (key) {
        case KEY_MOVEUPLEFT:
            this->plotter.bladeX -= 1.0f; this->plotter.bladeY -= 1.0f; break;
        case KEY_MOVEUP:
            this->plotter.bladeY -= 1.0f; break;
        case KEY_MOVEUPRIGHT:
            this->plotter.bladeX += 1.0f; this->plotter.bladeY -= 1.0f; break;
        case KEY_MOVELEFT:
            this->plotter.bladeX -= 1.0f; break;
        case KEY_MOVERIGHT:
            this->plotter.bladeX += 1.0f; break;
        case KEY_MOVEDNLEFT:
            this->plotter.bladeX -= 1.0f; this->plotter.bladeY += 1.0f; break;
        case KEY_MOVEDN:
            this->plotter.bladeY += 1.0f; break;
        case KEY_MOVEDNRIGHT:
            this->plotter.bladeX += 1.0f; this->plotter.bladeY += 1.0f; break;

        case KEY_SPACE:
            if (this->plotter.charCount < MAX_ONSCREEN_CHARS) {
                this->plotter.chars[this->plotter.charCount++] = ' ';
                this->plotter.chars[this->plotter.charCount] = '\0';
            }
            break;
        case KEY_BACKSPACE:
            if (this->plotter.charCount > 0) {
                this->plotter.charCount--;
                this->plotter.chars[this->plotter.charCount] = '\0';
            }
            break;
        case KEY_CHARDISPLAY:
            memset(this->plotter.chars, 0, MAX_ONSCREEN_CHARS);
            this->plotter.charCount = 0;
            this->plotter.cursorPos = 0;
            Serial.println("// display cleared");
            break;
        case KEY_RESETALL:
            memset(this->plotter.chars, 0, MAX_ONSCREEN_CHARS);
            this->plotter.charCount = 0;
            this->plotter.cursorPos = 0;
            this->plotter.mode = MODE_LANDSCAPE;
            this->plotter.funcs = PlotterFunctions{};
            this->plotter.quantityCopies = 1;
            this->plotter.sizeInches = SIZE_DEFAULT_INCHES;
            memset(&this->modeXform, 0, sizeof(this->modeXform));
            this->shiftMode = 0;
            this->plotter.shiftState = 0;
            this->plotter.shiftLock = false;
            Serial.println("// all reset");
            break;
        case KEY_REPEATLAST:
            if (this->psramBuf.size() > 0) {
                this->filePlayOffset = 0;
                this->state = PLAYING_SD;
            }
            break;

        case KEY_LOADMAT:
            if (this->state == IDLE) {
                this->stepper.homeX();
                this->stepper.setTarget(0, 0, this->currentFeed);
                this->plotter.bladeX = 0;
                this->plotter.bladeY = 0;
                this->beep(BEEP_FREQ, BEEP_SHORT_MS);
                this->display.showError("Mat loaded");
            }
            break;
        case KEY_UNLOADMAT:
            if (this->state == IDLE) {
                this->stepper.setTarget(X_MAX_MM / 2, 0, this->currentFeed);
                this->beep(BEEP_FREQ, BEEP_SHORT_MS);
                this->display.showError("Remove mat");
            }
            break;
        case KEY_MATSIZE:
            this->plotter.matSize = (this->plotter.matSize == MAT_12X12) ? MAT_12X24 : MAT_12X12;
            Serial.printf("// mat size: %s\n", MAT_LABELS[this->plotter.matSize]);
            break;
        case KEY_SETCUTAREA:
            this->plotter.cutAreaX = this->plotter.bladeX;
            this->plotter.cutAreaY = this->plotter.bladeY;
            this->beep(BEEP_FREQ, BEEP_SHORT_MS);
            this->display.showError("Cut area set");
            break;
        case KEY_LOADLAST:
            if (this->currentFilePath[0] && (this->usbDrive.isReady() || this->psramBuf.isReady())) {
                if (this->usbDrive.isReady()) {
                    this->usbDrive.loadFile(this->currentFilePath, this->psramBuf);
                }
                this->startCut();
            } else {
                this->display.showError("No last file");
                this->beep(BEEP_FREQ, BEEP_SHORT_MS);
            }
            break;

        case KEY_PORTRAIT:
            this->plotter.mode = (this->plotter.mode == MODE_PORTRAIT) ? MODE_LANDSCAPE : MODE_PORTRAIT;
            Serial.printf("// mode: %s\n", MODE_LABELS[this->plotter.mode]);
            break;
        case KEY_FITPAGE:
            if (this->plotter.mode != MODE_FITPAGE) {
                this->plotter.mode = MODE_FITPAGE;
                this->plotter.quantityCopies = 1;
                this->plotter.autoFillCopies = AUTOFILL_MAX_COPIES;
            } else {
                this->plotter.mode = MODE_LANDSCAPE;
            }
            Serial.printf("// mode: %s\n", MODE_LABELS[this->plotter.mode]);
            break;
        case KEY_FITLENGTH:
            if (this->plotter.mode != MODE_FITLENGTH) {
                this->plotter.mode = MODE_FITLENGTH;
                this->plotter.quantityCopies = 1;
                this->plotter.autoFillCopies = AUTOFILL_MAX_COPIES;
            } else {
                this->plotter.mode = MODE_LANDSCAPE;
            }
            Serial.printf("// mode: %s\n", MODE_LABELS[this->plotter.mode]);
            break;
        case KEY_MIXMATCH:
            this->plotter.mode = (this->plotter.mode == MODE_MIXMATCH) ? MODE_LANDSCAPE : MODE_MIXMATCH;
            Serial.printf("// mode: %s\n", MODE_LABELS[this->plotter.mode]);
            break;
        case KEY_QUANTITY:
            if (this->plotter.mode != MODE_QUANTITY) {
                this->plotter.mode = MODE_QUANTITY;
                if (this->plotter.quantityCopies < 2) this->plotter.quantityCopies = 2;
                this->plotter.autoFillCopies = AUTOFILL_MAX_COPIES;
            } else {
                this->plotter.mode = MODE_LANDSCAPE;
            }
            Serial.printf("// mode: %s qty=%d\n", MODE_LABELS[this->plotter.mode], this->plotter.quantityCopies);
            break;
        case KEY_AUTOFILL:
            if (this->plotter.mode != MODE_AUTOFILL) {
                this->plotter.mode = MODE_AUTOFILL;
                this->plotter.quantityCopies = 1;
            } else {
                this->plotter.mode = MODE_LANDSCAPE;
            }
            Serial.printf("// mode: %s\n", MODE_LABELS[this->plotter.mode]);
            break;
        case KEY_MATERIALSAVER:
            this->plotter.funcs.paperSaver = !this->plotter.funcs.paperSaver;
            Serial.printf("// paper saver %s\n", this->plotter.funcs.paperSaver ? "ON" : "OFF");
            break;

        case KEY_MULTICUT:
            {
                uint8_t next = (this->plotter.funcs.multiCut + 1) % 4;
                this->plotter.funcs.multiCut = next;
                const char* labels[] = {"Off", "2x", "3x", "4x"};
                Serial.printf("// multi cut: %s\n", labels[next]);
            }
            break;
        case KEY_CENTERPOINT:
            if (this->plotter.mode == MODE_LANDSCAPE) {
                this->plotter.funcs.centerPoint = !this->plotter.funcs.centerPoint;
                Serial.printf("// center point %s\n", this->plotter.funcs.centerPoint ? "ON" : "OFF");
            } else {
                Serial.println("// center point requires landscape mode");
            }
            break;
        case KEY_LINERETURN:
            this->plotter.funcs.lineReturn = !this->plotter.funcs.lineReturn;
            break;
        case KEY_FLIP:
            this->plotter.funcs.flip = !this->plotter.funcs.flip;
            break;

        case KEY_CUT:
            this->startCut();
            break;

        case KEY_OK:
            this->menuActive = true;
            this->display.showMenu(true);
            this->menu.begin();
            break;

        default:
            if (isalpha(keyToChar(key))) {
                char c = keyToChar(key);
                if (this->shiftMode) c = tolower(c);
                if (this->plotter.charCount < MAX_ONSCREEN_CHARS) {
                    this->plotter.chars[this->plotter.charCount++] = c;
                    this->plotter.chars[this->plotter.charCount] = '\0';
                }
                if (this->shiftMode == 1) this->shiftMode = 0;
                this->plotter.shiftState = this->shiftMode;
            } else if (isdigit(keyToChar(key))) {
                char c = keyToChar(key);
                if (this->plotter.charCount < MAX_ONSCREEN_CHARS) {
                    this->plotter.chars[this->plotter.charCount++] = c;
                    this->plotter.chars[this->plotter.charCount] = '\0';
                }
            }
            break;
    }

    float maxX = MAT_WIDTH_MM[this->plotter.matSize];
    float maxY = MAT_HEIGHT_MM[this->plotter.matSize];
    this->plotter.bladeX = constrain(this->plotter.bladeX, 0, maxX);
    this->plotter.bladeY = constrain(this->plotter.bladeY, 0, maxY);
    this->display.setPosition(this->plotter.bladeX, this->plotter.bladeY);
}

void PlotterController::handleKeyboard() {
    unsigned long now = millis();
    if (now - this->lastKbdScan < KBD_DEBOUNCE_MS) return;
    this->lastKbdScan = now;

    int key = this->kbd.scan();
    if (key < 0) return;

    this->handlePlotterKey(key);
}