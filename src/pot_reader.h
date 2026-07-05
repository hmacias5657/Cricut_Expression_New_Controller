#pragma once
#include <Arduino.h>
#include <stdint.h>
#include "plotter_ui.h"
#include "display.h"
#include "stepper.h"

// ADC utility — shared with calibration
int snapToDetent(int raw, const uint16_t cal[5]);
int adcToLevel(int raw, bool useCal, const uint16_t cal[5]);

// Potentiometer / encoder reading functions
void updatePressure(PlotterState& plotter, PlotterDisplay& display, bool solenoidOn, int gcodePressure, int& potPressure);
void updateSpeed(PlotterState& plotter, PlotterDisplay& display, float& currentFeed, StepperControl& stepper);
void updateEncoder(float& currentZoom, uint8_t& encPrev, PlotterDisplay& display);