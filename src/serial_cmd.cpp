#include <Arduino.h>
#include <ctype.h>
#include <cstring>
#include "config.h"
#include "stepper.h"
#include "gcode_parser.h"
#include "hpgl_parser.h"
#include "usb_drive.h"
#include "psram_buffer.h"
#include "wifi_server.h"
#include "display.h"
#include "menu.h"
#include "globals.h"
#include "serial_cmd.h"

void handleMenuCmd(const char* cmd) {
    if (strcmp(cmd, "up") == 0) menu.up();
    else if (strcmp(cmd, "down") == 0) menu.down();
    else if (strcmp(cmd, "ok") == 0 || strcmp(cmd, "select") == 0) menu.select();
    else if (strcmp(cmd, "back") == 0 || strcmp(cmd, "exit") == 0) menu.back();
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
            usbDrive.listFiles(Serial);
        } else if (strcmp(line, "$pause") == 0) {
            if (state == PLAYING_SD) { state = PAUSED; }
        } else if (strcmp(line, "$resume") == 0) {
            if (state == PAUSED) { state = PLAYING_SD; }
        } else if (strcmp(line, "$stop") == 0) {
            psramBuf.clear();
            state = IDLE;
            stepper.stop();
        } else if (strcmp(line, "$pressure") == 0) {
            int pct = (gcodePressure >= 0) ? gcodePressure : potPressure;
            Serial.printf("// pressure: %d%%\n", pct);
        } else if (strcmp(line, "$menu") == 0 || strcmp(line, "$exit") == 0) {
            menuActive = !menuActive;
            display.showMenu(menuActive);
            if (menuActive) menu.begin();
            Serial.printf("// menu %s\n", menuActive ? "ON" : "OFF");
        } else if (strncmp(line, "$menu ", 6) == 0) {
            handleMenuCmd(line + 6);
        } else if (strcmp(line, "$hpgl") == 0) {
            hpglMode = true;
            Serial.println("// HPGL mode ON");
        } else if (strcmp(line, "$gcode") == 0) {
            hpglMode = false;
            Serial.println("// HPGL mode OFF");
        } else if (strcmp(line, "$status") == 0) {
            int pct = (gcodePressure >= 0) ? gcodePressure : potPressure;
            Serial.printf("{\"mode\":%d,\"speed\":%d,\"pressure\":%d,"
                          "\"x\":%.2f,\"y\":%.2f,\"state\":%d,\"zoom\":%.2f}\n",
                          plotter.mode, plotter.speedLevel, plotter.pressureLevel,
                          stepper.currentX(), stepper.currentY(), (int)state.load(), currentZoom);
        } else if (strcmp(line, "$help") == 0) {
            Serial.println("$upload $files $pause $resume $stop $pressure $menu $hpgl $gcode $status");
        }
        return;
    }

    if (line[0] == '?') {
        onReport();
        return;
    }

    // Auto-detect HPGL vs G-code
    bool isHPGL = hpglMode;
    if (!isHPGL) {
        // Heuristic: line starts with 2 uppercase letters (HPGL command)
        const char* s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (isupper((unsigned char)s[0]) && isupper((unsigned char)s[1])) {
            isHPGL = true;
        }
    }

    if (isHPGL) {
        hpgl.parseLine(line);
    } else {
        parser.parseLine(line);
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
    if (!psramBuf.isReady()) {
        Serial.println("error: PSRAM not ready");
        return;
    }
    psramBuf.clear();
    if (contentLen > psramBuf.capacity()) {
        usbError(ERR_FILE_TOO_LARGE);
        return;
    }
    if (!psramBuf.write((const uint8_t*)content, contentLen)) {
        if (psramBuf.isFull()) {
            usbError(ERR_FILE_TOO_LARGE);
        }
        return;
    }
    strncpy(currentFilePath, filename, sizeof(currentFilePath) - 1);
    Serial.printf("// buffered %s (%zu bytes) in PSRAM\n", filename, contentLen);

    // Optionally save to USB drive if available
    if (usbDrive.isReady()) {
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
    wifiServer.broadcast(msg);
}

void handleSerial() {
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n') {
            serialBuf[serialIdx] = '\0';
            if (serialIdx > 0) processLine(serialBuf);
            serialIdx = 0;
        } else if (c != '\r' && serialIdx < GCODE_LINE_MAX - 1) {
            serialBuf[serialIdx++] = c;
        }
    }
}