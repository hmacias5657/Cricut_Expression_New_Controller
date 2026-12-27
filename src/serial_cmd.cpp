#include <Arduino.h>
#include <ctype.h>
#include <cstring>
#include "config.h"
#include "stepper.h"
#include <deque>
#include <mutex>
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
            ctrl.getJob().pause();
        } else if (strcmp(line, "$resume") == 0) {
            ctrl.getJob().resume();
        } else if (strcmp(line, "$stop") == 0) {
            ctrl.stopJob();
        } else if (strcmp(line, "$cut") == 0) {
            ctrl.startCut();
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
            Serial.println("$upload $files $cut $pause $resume $stop $pressure $menu $hpgl $gcode $status");
        }
        return;
    }

    if (line[0] == '?') {
        ctrl.onReport();
        return;
    }

    ctrl.getJob().line(line);
}

// ─── Command queue ───────────────────────────────────────────
//
// Typed commands wait here until the job runner has room. '$' and '?'
// commands skip the queue, so $stop and $resume always work.

struct Command {
    String text;
    bool   serial;  // answer "ok"
};
static std::deque<Command> commands;
static constexpr size_t MAX_COMMANDS = 128;

// Messages from the web server, which runs in its own task
static std::mutex remoteLock;
static std::deque<String> remote;

static void receiveLine(const String& text, bool serial) {
    const char* p = text.c_str();
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return;
    if (*p == '$' || *p == '?') {
        processLine(p, strlen(p));
    } else if (commands.size() < MAX_COMMANDS) {
        commands.push_back({String(p), serial});
    } else {
        Serial.println("error: too many commands waiting");
    }
}

void clearCommands() {
    commands.clear();
}

void pumpCommands() {
    while (true) {
        String msg;
        {
            std::lock_guard<std::mutex> g(remoteLock);
            if (remote.empty()) break;
            msg = remote.front();
            remote.pop_front();
        }
        if (msg.startsWith("$upload ")) {
            processLine(msg.c_str(), msg.length());
            continue;
        }
        int from = 0;
        while (from < (int)msg.length()) {
            int to = msg.indexOf('\n', from);
            if (to < 0) to = msg.length();
            String one = msg.substring(from, to);
            one.trim();
            receiveLine(one, false);
            from = to + 1;
        }
        ctrl.getWiFiServer().broadcast(msg.c_str());
    }

    JobRunner& job = ctrl.getJob();
    while (!commands.empty() && job.acceptsLine()) {
        const Command c = commands.front();
        commands.pop_front();
        if (job.playing()) {
            Serial.println("error: busy playing a file");
            continue;
        }
        processLine(c.text.c_str(), c.text.length());
        if (c.serial) Serial.println("ok");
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

    if (ctrl.getJob().busy() || !ctrl.claimBuffer()) {
        Serial.println("error: busy, stop the job first");
        return;
    }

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
    ctrl.setUploaded();
    Serial.printf("// buffered %s (%zu bytes) in PSRAM\n", filename, contentLen);

    // Optionally save to USB drive if available
    if (ctrl.getUSBDrive().isReady()) {
        // USB write not implemented yet — saved in PSRAM only
        Serial.println("// file in PSRAM only (USB write TBD)");
    }
}

// Runs in the web server task: only stores the message for the main loop.
void onWiFiCmd(const char* msg, size_t len) {
    std::lock_guard<std::mutex> g(remoteLock);
    if (remote.size() < 16) remote.push_back(String(msg, len));
}

void handleSerial() {
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n') {
            size_t idx = ctrl.getSerialIdx();
            char* buf = ctrl.getSerialBuf();
            buf[idx] = '\0';
            if (idx > 0) receiveLine(String(buf), true);
            ctrl.setSerialIdx(0);
        } else if (c != '\r' && ctrl.getSerialIdx() < GCODE_LINE_MAX - 1) {
            char* buf = ctrl.getSerialBuf();
            size_t idx = ctrl.getSerialIdx();
            buf[idx] = c;
            ctrl.setSerialIdx(idx + 1);
        }
    }
}