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

    JobRunner::Hooks hooks;
    hooks.setPen = [this](bool down, float pressure){ this->setPen(down, pressure); };
    hooks.home = [this](){ return this->home(); };
    hooks.report = [this](){ this->onReport(); };
    hooks.paused = [this](){ this->beep(BEEP_FREQ, BEEP_SHORT_MS); };
    hooks.error = [this](const char* msg){ this->onError(msg); };
    hooks.finished = [this](){
        this->beep(BEEP_FREQ, BEEP_LONG_MS);
        Serial.println("// done");
        this->wifiServer.broadcast("// done");
    };
    job.begin(&stepper, &psramBuf, &plotter, &hpglMode, hooks);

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
    setupUpload();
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
    if (kbd.stopPressed() && job.busy()) {
        stopJob();
        this->beep(BEEP_FREQ, BEEP_LONG_MS);
        Serial.println("// stopped");
    }
#endif

    pumpCommands();
    job.update();
    state.store(job.state());
    if (job.busy()) display.setPosition(stepper.currentX(), stepper.currentY());
}

void PlotterController::stopJob() {
    clearCommands();
    job.stop();
    state.store(IDLE);
}

void PlotterController::setCurrentFilePath(const char* path) {
    currentFilePath[sizeof(currentFilePath) - 1] = '\0';
}

// ─── Job callbacks ──────────────────────────────────────────

bool PlotterController::home() {
    state.store(HOMING);
    bool ok = stepper.homeX();
    display.setPosition(stepper.currentX(), stepper.currentY());
    return ok;
}

void PlotterController::setPen(bool on, float pressure) {
    solenoidOn = on;
    // Raising the blade must not change the pressure of the next cut
    if (on && pressure >= 0) {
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

void PlotterController::onError(const char* msg) {
    Serial.printf("error: %s\n", msg);
}

// ─── Menu callback implementations ───────────────────────

void PlotterController::onMenuPlot(const char* path) {
    strncpy(currentFilePath, path, sizeof(currentFilePath) - 1);
    if (job.busy() || receiving) return;
    setCurrentFilePath(path);
    uploaded = false;
    startCut();
}

void PlotterController::onFwUpdate(const char* path) {
    menuActive = false;
    display.showMenu(false);
    ::performFirmwareUpdate(path, usbDrive, display);
    menuActive = true;
    display.showMenu(true);
    menu.begin();
}

// ─── SVG callback implementations ────────────────────────

void PlotterController::svgMoveTo(float x, float y) {
    svgPenUp();
    char line[64];
    int n = snprintf(line, sizeof(line), "G0 X%.3f Y%.3f\n", x, y);
    psramBuf.write((uint8_t*)line, n);
}

void PlotterController::svgLineTo(float x, float y) {
    if (!svgPenDown) {
        psramBuf.write((const uint8_t*)"M3\n", 3);
        svgPenDown = true;
    }
    char line[64];
    int n = snprintf(line, sizeof(line), "G1 X%.3f Y%.3f F%.0f\n", x, y, (float)currentFeed);
    psramBuf.write((uint8_t*)line, n);
}

void PlotterController::svgPenUp() {
    if (!svgPenDown) return;
    psramBuf.write((const uint8_t*)"M5\n", 3);
    svgPenDown = false;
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

// Replaces the SVG in the file buffer with G-code.
bool PlotterController::convertSVG(const char* path) {
    size_t len = psramBuf.size();
    if (len > SVG_MAX_FILE_SIZE) {
        Serial.printf("error: SVG too large (%zu)\n", len);
        psramBuf.clear();
        return false;
    }

    char* svgSrc = (char*)ps_malloc(len + 1);
    if (!svgSrc) {
        Serial.println("error: out of memory for SVG copy");
        psramBuf.clear();
        return false;
    }
    memcpy(svgSrc, psramBuf.buffer(), len);
    svgSrc[len] = '\0';

    psramBuf.clear();

    svgPenDown = false;
    SVGParser svg;
    svg.setZoom(currentZoom);
    SVGParser::Callbacks cb;
    cb.onMoveTo = [this](float x, float y){ this->svgMoveTo(x, y); };
    cb.onLineTo = [this](float x, float y){ this->svgLineTo(x, y); };
    cb.onPenUp = [this](){ this->svgPenUp(); };

    bool parseOk = svg.parse(svgSrc, len, cb);
    free(svgSrc);

    svgPenUp();

    if (psramBuf.isFull()) {
        psramBuf.clear();
        usbError(ERR_FILE_TOO_LARGE);
        return false;
    }
    if (!parseOk) {
        Serial.println("error: no paths found in SVG");
        psramBuf.clear();
        return false;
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
    }
    return true;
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

// ─── Upload from the web page ──────────────────────────────

void PlotterController::setupUpload() {
    PlotterServer::UploadHooks h;
    h.begin = [this](size_t size) {
        // Same order as claimBuffer(), mirrored, so only one of the two wins
        receiving = true;
        if (state.load() != IDLE || size == 0 || size > psramBuf.capacity()) {
            receiving = false;
            return false;
        }
        psramBuf.clear();
        return true;
    };
    h.data = [this](const uint8_t* data, size_t len) { psramBuf.write(data, len); };
    h.end = [this](const char* name) {
        if (name) {
            setCurrentFilePath(name);
            uploaded = true;
        } else {
            psramBuf.clear();  // never cut half a file
        }
        receiving = false;
    };
    wifiServer.setUploadHooks(h);
}

// Reserves the file buffer for the main loop. run() sets the real state again.
bool PlotterController::claimBuffer() {
    state.store(PLAYING_SD);
    if (!receiving) return true;
    state.store(job.state());
    display.showError("Receiving file");
    return false;
}

// ─── Start cut ─────────────────────────────────────────────

void PlotterController::startCut() {
    if (job.paused()) {
        job.resume();
        return;
    }
    if (job.busy() || !claimBuffer()) return;
    this->beep(BEEP_FREQ, BEEP_SHORT_MS);

    // An uploaded file is only in the buffer; otherwise read it again
    if (!uploaded && currentFilePath[0]) {
        if (usbDrive.isReady()) {
            if (!usbDrive.loadFile(currentFilePath, psramBuf)) {
                bool full = psramBuf.isFull();
                psramBuf.clear();
                usbError(full ? ERR_FILE_TOO_LARGE : "CANNOT OPEN");
                return;
            }
        } else if (psramBuf.size() == 0) {
            usbError(ERR_USB_NOT_READY);
            return;
        }
    }
    playBuffer();
}

// Plays what is in the file buffer.
void PlotterController::playBuffer() {
    if (job.busy() || !claimBuffer()) return;
    size_t i = 0;
    while (i < psramBuf.size() && (isspace(psramBuf.at(i)) || psramBuf.at(i) >= 0x80)) i++;  // skips a byte order mark
    if (i >= psramBuf.size()) {
        display.showError("No file loaded");
        return;
    }
    if (psramBuf.at(i) == '<' && !convertSVG(currentFilePath)) return;

    gcodePressure = -1;  // back to the dial until the file sets one
    if (job.start()) Serial.printf("// playing %s (%u bytes)\n", currentFilePath, (unsigned)psramBuf.size());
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
            this->shiftMode = 0;
            this->plotter.shiftState = 0;
            this->plotter.shiftLock = false;
            Serial.println("// all reset");
            break;
        case KEY_REPEATLAST:
            this->playBuffer();
            break;

        case KEY_LOADMAT:
            if (!this->job.busy()) {
                if (!this->home()) {
                    this->display.showError("Homing failed");
                    break;
                }
                this->stepper.setTarget(0, 0, this->currentFeed);
                this->plotter.bladeX = 0;
                this->plotter.bladeY = 0;
                this->beep(BEEP_FREQ, BEEP_SHORT_MS);
                this->display.showError("Mat loaded");
            }
            break;
        case KEY_UNLOADMAT:
            if (!this->job.busy()) {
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