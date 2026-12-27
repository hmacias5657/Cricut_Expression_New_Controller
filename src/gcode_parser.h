#pragma once
#include <Arduino.h>
#include <functional>
#include "config.h"

class GCodeParser {
public:
    using MoveCmd = std::function<void(float x, float y, float f)>;
    using SpeedCmd = std::function<void(float f)>;
    using HomeCmd = std::function<void()>;
    using SolenoidCmd = std::function<void(bool on, float pressure)>;
    using ReportCmd = std::function<void()>;
    using DwellCmd = std::function<void(unsigned long ms)>;
    using PauseCmd = std::function<void()>;
    using ErrorCb = std::function<void(const char* msg)>;

    struct Callbacks {
        MoveCmd onMove;
        SpeedCmd onSetSpeed;
        HomeCmd onHome;
        SolenoidCmd onSolenoid;
        ReportCmd onReport;
        DwellCmd onDwell;
        PauseCmd onPause;
        PauseCmd onEnd;       // M2/M30
        ErrorCb onError;
    };

    void begin(const Callbacks& cb);
    bool parseLine(const char* line);
    void reset(float x, float y);         // default modes, starting at x, y
    void setPosition(float x, float y) { _x = x; _y = y; }
    bool isAbsolute() { return _absolute; }

private:
    Callbacks _cb;
    bool _absolute{true};
    float _x{0}, _y{0}, _f{DEFAULT_FEED};
    float _unit{1.0f};    // mm per unit: 25.4 after G20
};
