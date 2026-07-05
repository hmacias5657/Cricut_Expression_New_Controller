#include <Arduino.h>
#include <math.h>
#include "config.h"
#include "plotter_ui.h"
#include "display.h"
#include "stepper.h"
#include "globals.h"
#include "pot_reader.h"

// --- ADC utility — shared with calibration ---

int snapToDetent(int raw, const uint16_t cal[5]) {
    int bestDetent = 0;
    int bestDist = INT_MAX;
    for (int i = 0; i < 5; i++) {
        int d = abs(raw - (int)cal[i]);
        int r = max(50, (int)(cal[i] * 0.05f));
        if (d <= r && d < bestDist) {
            bestDist = d;
            bestDetent = i;
        }
    }
    if (bestDist == INT_MAX) {
        bestDist = INT_MAX;
        for (int i = 0; i < 5; i++) {
            int d = abs(raw - (int)cal[i]);
            if (d < bestDist) {
                bestDist = d;
                bestDetent = i;
            }
        }
    }
    return bestDetent + 1;
}

int adcToLevel(int raw, bool useCal, const uint16_t cal[5]) {
    if (useCal) return snapToDetent(raw, cal);
    return constrain((raw * 5 + 4095) / 4096, 1, 5);
}

// --- Potentiometer reading ---

static int smoothPot = -1;

void updatePressure(PlotterState& plotter, PlotterDisplay& display, bool solenoidOn, int gcodePressure) {
    int raw = analogRead(POT_PIN);
    if (smoothPot < 0) {
        smoothPot = raw;
    } else {
        smoothPot += (raw - smoothPot) >> POT_LOOKBACK;
    }
    int level = adcToLevel(smoothPot, plotter.calPressureValid, plotter.calPressure);
    if (level != (int)plotter.pressureLevel) {
        plotter.pressureLevel = level;
        display.setPressureLevel(level);
        int pct = (level - 1) * 25;  // 0, 25, 50, 75, 100
        potPressure = pct;
        if (solenoidOn && gcodePressure < 0) {
            int duty = map(pct, 0, 100, 0, 255);
            ledcWrite(SOLENOID_PWM_CH, duty);
        }
        display.setPressure(pct);
    }
}

// --- Speed potentiometer ---

static int smoothSpeed = -1;

void updateSpeed(PlotterState& plotter, PlotterDisplay& display, float& currentFeed, StepperControl& stepper) {
    int raw = analogRead(SPEED_PIN);
    if (smoothSpeed < 0) {
        smoothSpeed = raw;
    } else {
        smoothSpeed += (raw - smoothSpeed) >> SPEED_LOOKBACK;
    }
    int level = adcToLevel(smoothSpeed, plotter.calSpeedValid, plotter.calSpeed);
    if (level != (int)plotter.speedLevel) {
        plotter.speedLevel = level;
        display.setSpeedLevel(level);
        currentFeed = HOMING_FEED + (MAX_FEEDRATE - HOMING_FEED) * (level - 1) / 4.0f;
        stepper.setMaxFeedrateOverride(currentFeed);
    }
}

// --- Quadrature encoder for zoom control ---

void updateEncoder(float& currentZoom, uint8_t& encPrev, PlotterDisplay& display) {
    uint8_t a = digitalRead(ENC_A_PIN);
    uint8_t b = digitalRead(ENC_B_PIN);
    uint8_t curr = (a << 1) | b;
    static const int8_t table[16] = {
        0,  1, -1,  0,
       -1,  0,  0,  1,
        1,  0,  0, -1,
        0, -1,  1,  0
    };
    int8_t inc = table[(encPrev << 2) | curr];
    if (inc) {
        encPrev = curr;
        float newZoom = currentZoom + inc * ZOOM_STEP;
        newZoom = constrain(newZoom, ZOOM_MIN, ZOOM_MAX);
        if (fabsf(newZoom - currentZoom) > 0.001f) {
            currentZoom = newZoom;
            display.setZoom(currentZoom);
        }
    } else {
        encPrev = curr;
    }
}