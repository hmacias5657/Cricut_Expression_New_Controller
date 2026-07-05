#include <Arduino.h>
#include <Update.h>
#include "ota_update.h"
#include "plotter_controller.h"
extern PlotterController ctrl;

// ─── Firmware update via USB pendrive ──────────────────────────

void performFirmwareUpdate(const char* path, USBDrive& usbDrive, PlotterDisplay& display) {
    ctrl.getState().store(IDLE);
    ctrl.getStepper().stop();

    display.showFwUpdate("Opening...", 0);
    display.update();

    if (!usbDrive.openFile(path)) {
        display.showFwUpdate("FAIL: cannot open", 0);
        display.update();
        delay(1500);
        display.clearFwUpdate();
        display.showError("Cannot open file");
        return;
    }

    size_t fwSize = usbDrive.currentFileSize();
    char msg[32];
    snprintf(msg, sizeof(msg), "Size: %u KB", (unsigned)(fwSize / 1024));
    display.showFwUpdate(msg, 0);
    display.update();

    if (!Update.begin(fwSize)) {
        usbDrive.closeFile();
        display.showFwUpdate("FAIL: OTA begin", 0);
        display.update();
        delay(1500);
        display.clearFwUpdate();
        display.showError("OTA begin failed");
        return;
    }

    display.showFwUpdate("Flashing...", 0);
    display.update();

    uint8_t buf[512];
    size_t written = 0;
    bool ok = true;

    while (written < fwSize) {
        size_t toRead = min(sizeof(buf), fwSize - written);
        size_t got = usbDrive.readFile(buf, toRead);
        if (got == 0) { ok = false; break; }
        if (Update.write(buf, got) != got) { ok = false; break; }
        written += got;
        int pct = (int)(written * 100 / fwSize);
        snprintf(msg, sizeof(msg), "%d%% (%u/%u KB)", pct,
                 (unsigned)(written / 1024), (unsigned)(fwSize / 1024));
        display.showFwUpdate(msg, pct);
        display.update();
        pollUSB();
    }

    usbDrive.closeFile();

    if (!ok) {
        Update.abort();
        display.showFwUpdate("FAIL: write error", 0);
        display.update();
        delay(1500);
        display.clearFwUpdate();
        display.showError("Firmware write failed");
        return;
    }

    if (!Update.end()) {
        display.showFwUpdate("FAIL: validation", 0);
        display.update();
        delay(1500);
        display.clearFwUpdate();
        display.showError("Update validation failed");
        return;
    }

    display.showFwUpdate("Success! Rebooting...", 100);
    display.update();
    delay(2000);
    ESP.restart();
}