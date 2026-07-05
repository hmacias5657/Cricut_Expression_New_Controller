#include "calibration.h"
#include <Preferences.h>
#include <Arduino.h>

void loadCalibration(PlotterState& plotter) {
    Preferences prefs;
    prefs.begin("plotter", true);
    uint8_t flags = prefs.getUChar("cal_flags", 0);
    size_t sz = prefs.getBytes("spd_cal", plotter.calSpeed, sizeof(plotter.calSpeed));
    plotter.calSpeedValid = (flags & 1) && (sz == sizeof(plotter.calSpeed));
    sz = prefs.getBytes("prs_cal", plotter.calPressure, sizeof(plotter.calPressure));
    plotter.calPressureValid = (flags & 2) && (sz == sizeof(plotter.calPressure));
    prefs.end();
    Serial.printf("// cal: speed=%d pressure=%d\n", plotter.calSpeedValid, plotter.calPressureValid);
}

void saveCalSpeed(PlotterState& plotter) {
    Preferences prefs;
    prefs.begin("plotter", false);
    prefs.putBytes("spd_cal", plotter.calSpeed, sizeof(plotter.calSpeed));
    uint8_t flags = prefs.getUChar("cal_flags", 0);
    flags |= 1;
    prefs.putUChar("cal_flags", flags);
    prefs.end();
    plotter.calSpeedValid = true;
}

void saveCalPressure(PlotterState& plotter) {
    Preferences prefs;
    prefs.begin("plotter", false);
    prefs.putBytes("prs_cal", plotter.calPressure, sizeof(plotter.calPressure));
    uint8_t flags = prefs.getUChar("cal_flags", 0);
    flags |= 2;
    prefs.putUChar("cal_flags", flags);
    prefs.end();
    plotter.calPressureValid = true;
}

void resetCalibration(PlotterState& plotter) {
    Preferences prefs;
    prefs.begin("plotter", false);
    prefs.remove("spd_cal");
    prefs.remove("prs_cal");
    prefs.putUChar("cal_flags", 0);
    prefs.end();
    plotter.calSpeedValid = false;
    plotter.calPressureValid = false;
    memset(plotter.calSpeed, 0, sizeof(plotter.calSpeed));
    memset(plotter.calPressure, 0, sizeof(plotter.calPressure));
}