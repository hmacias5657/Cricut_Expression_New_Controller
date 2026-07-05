#pragma once
#include <Arduino.h>

void handleSerial();
void processLine(const char* line, size_t len = 0);
void handleUpload(const char* data, size_t dataLen);
void handleMenuCmd(const char* cmd);
void onWiFiCmd(const char* msg, size_t len);