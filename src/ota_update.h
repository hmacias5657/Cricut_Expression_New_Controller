#pragma once

#include "usb_drive.h"
#include "display.h"

void performFirmwareUpdate(const char* path, USBDrive& usbDrive, PlotterDisplay& display);