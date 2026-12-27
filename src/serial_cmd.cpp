#include <Arduino.h>
#include <ctype.h>
#include <cstring>
#include "config.h"
#include "stepper.h"
#include "knife_comp.h"
#include "gcode_parser.h"
#include "hpgl_parser.h"
#include "usb_drive.h"
#include "psram_buffer.h"
#include "wifi_server.h"
#include "display.h"
#include "menu.h"
#include "plotter_controller.h"
extern PlotterController ctrl;
#include "serial_cmd.h"

void handleMenuCmd(const char* cmd) {
    if (strcmp(cmd, "up") == 0) ctrl.getMenu().up();
    else if (strcmp(cmd, "down") == 0) ctrl.getMenu().down();
    else if (strcmp(cmd, "ok") == 0 || strcmp(cmd, "select") == 0) ctrl.getMenu().select();
    else if (strcmp(cmd, "back") == 0 || strcmp(cmd, "exit") == 0) ctrl.getMenu().back();
}

void processLine(const char* line, size_t len) {
    const char* p = line;
    while (*p == ' ') p++;
    if (!*p || *p == ';' || *p == '(' || *p == '\n' || *p == '\r') return;

    if (line[0] == '$') {
        if (strncmp(line, "$upload ", 8) == 0) {
            if (len > 8) {
                handleUpload(line + 8, len - 8);
            }
        } else if (strcmp(line, "$files") == 0) {
            ctrl.getUSBDrive().listFiles(Serial);
        } else if (strcmp(line, "$pause") == 0) {
            if (ctrl.getState().load() == PLAYING_SD) { ctrl.getState().store(PAUSED); }
        } else if (strcmp(line, "$resume") == 0) {
            if (ctrl.getState().load() == PAUSED) { ctrl.getState().store(PLAYING_SD); }
        } else if (strcmp(line, "$stop") == 0) {
            ctrl.getPSRAMBuffer().clear();
            ctrl.getState().store(IDLE);
            ctrl.getStepper().stop();
            knifeCompReset();
        } else if (strcmp(line, "$pressure") == 0) {
            int pct = (ctrl.getGCodePressure() >= 0) ? ctrl.getGCodePressure() : ctrl.getPotPressure();
            Serial.printf("// pressure: %d%%\n", pct);
        } else if (strcmp(line, "$menu") == 0 || strcmp(line, "$exit") == 0) {
            bool ma = !ctrl.getMenuActive();
            ctrl.setMenuActive(ma);
            ctrl.getDisplay().showMenu(ma);
            if (ma) ctrl.getMenu().begin();
            Serial.printf("// menu %s\n", ma ? "ON" : "OFF");
        } else if (strncmp(line, "$menu ", 6) == 0) {
            handleMenuCmd(line + 6);
        } else if (strcmp(line, "$hpgl") == 0) {
            ctrl.setHpglMode(true);
            Serial.println("// HPGL mode ON");
        } else if (strcmp(line, "$gcode") == 0) {
            ctrl.setHpglMode(false);
            Serial.println("// HPGL mode OFF");
        } else if (strcmp(line, "$status") == 0) {
            int pct = (ctrl.getGCodePressure() >= 0) ? ctrl.getGCodePressure() : ctrl.getPotPressure();
            Serial.printf("{\"mode\":%d,\"speed\":%d,\"pressure\":%d,"
                          "\"x\":%.2f,\"y\":%.2f,\"state\":%d,\"zoom\":%.2f}\n",
                          ctrl.getPlotterState().mode, ctrl.getPlotterState().speedLevel, ctrl.getPlotterState().pressureLevel,
                          ctrl.getStepper().currentX(), ctrl.getStepper().currentY(), (int)ctrl.getState().load(), ctrl.getCurrentZoom());
        } else if (strcmp(line, "$help") == 0) {
            Serial.println("$upload $files $pause $resume $stop $pressure $menu $hpgl $gcode $status");
        }
        return;
    }

    if (line[0] == '?') {
        ctrl.onReport();
        return;
    }

    // Auto-detect HPGL vs G-code
    bool isHPGL = ctrl.getHpglMode();
    if (!isHPGL) {
        // Heuristic: line starts with 2 uppercase letters (HPGL command)
        const char* s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (isupper((unsigned char)s[0]) && isupper((unsigned char)s[1])) {
            isHPGL = true;
        }
    }

    if (isHPGL) {
        ctrl.getHPGLParser().parseLine(line);
    } else {
        ctrl.getGCodeParser().parseLine(line);
    }
}

void handleUpload(const char* data, size_t dataLen) {
    const char* colon = (const char*)memchr(data, ':', dataLen);
    if (!colon) {
        Serial.println("error: bad upload format");
        return;
    }
    char filename[64];
    int len = min((int)(colon - data), 63);
    strncpy(filename, data, len);
    filename[len] = '\0';
    const char* content = colon + 1;
    size_t contentLen = dataLen - (content - data);

    // Buffer into PSRAM
    if (!ctrl.getPSRAMBuffer().isReady()) {
        Serial.println("error: PSRAM not ready");
        return;
    }
    ctrl.getPSRAMBuffer().clear();
    if (contentLen > ctrl.getPSRAMBuffer().capacity()) {
        ctrl.usbError(ERR_FILE_TOO_LARGE);
        return;
    }
    if (!ctrl.getPSRAMBuffer().write((const uint8_t*)content, contentLen)) {
        if (ctrl.getPSRAMBuffer().isFull()) {
            ctrl.usbError(ERR_FILE_TOO_LARGE);
        }
        return;
    }
    ctrl.setCurrentFilePath(filename);
    Serial.printf("// buffered %s (%zu bytes) in PSRAM\n", filename, contentLen);

    // Optionally save to USB drive if available
    if (ctrl.getUSBDrive().isReady()) {
        // USB write not implemented yet — saved in PSRAM only
        Serial.println("// file in PSRAM only (USB write TBD)");
    }
}

void onWiFiCmd(const char* msg, size_t len) {
    if (strncmp(msg, "$upload ", 8) == 0) {
        processLine(msg, len);
        return;
    }
    processLine(msg);
    ctrl.getWiFiServer().broadcast(msg);
}

void handleSerial() {
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n') {
            size_t idx = ctrl.getSerialIdx();
            char* buf = ctrl.getSerialBuf();
            buf[idx] = '\0';
            if (idx > 0) processLine(buf);
            ctrl.setSerialIdx(0);
        } else if (c != '\r' && ctrl.getSerialIdx() < GCODE_LINE_MAX - 1) {
            char* buf = ctrl.getSerialBuf();
            size_t idx = ctrl.getSerialIdx();
            buf[idx] = c;
            ctrl.setSerialIdx(idx + 1);
        }
    }
}