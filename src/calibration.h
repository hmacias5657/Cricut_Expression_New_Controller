#pragma once
#include <Arduino.h>
#include "plotter_ui.h"

void loadCalibration(PlotterState& plotter);
void saveCalSpeed(PlotterState& plotter);
void saveCalPressure(PlotterState& plotter);
void resetCalibration(PlotterState& plotter);