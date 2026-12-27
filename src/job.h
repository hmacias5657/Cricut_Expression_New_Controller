#pragma once
#include <deque>
#include <functional>
#include "config.h"
#include "types.h"
#include "plotter_ui.h"
#include "stepper.h"
#include "gcode_parser.h"
#include "hpgl_parser.h"
#include "knife_comp.h"
#include "psram_buffer.h"

// Runs commands in order, from the loaded file or typed one line at a time.
//
// The parsers turn lines into actions. update() carries them out: moves are
// queued ahead, everything else waits until the motion before it has finished.
// Use from the main loop only.
class JobRunner {
public:
    struct Hooks {
        std::function<void(bool down, float pressure)> setPen;  // pressure < 0 = unchanged
        std::function<bool()> home;                // blocks; false if it failed
        std::function<void()> report;
        std::function<void()> paused;
        std::function<void(const char* msg)> error;
        std::function<void()> finished;            // file completed, not after stop()
    };

    void begin(StepperControl* stepper, PSRAMBuffer* file, PlotterState* ui, bool* forceHpgl, const Hooks& hooks);

    bool start();       // play the loaded file with the current modes
    void stop();        // stop at once and lift the blade
    void pause();       // stops at the end of the current move, then lifts the blade
    void resume();
    void update();      // call every main loop

    void line(const char* text);      // typed command; only while acceptsLine()
    bool acceptsLine() const { return !_homePending && _actions.size() < ACTION_TARGET; }

    bool playing() const { return _playing; }
    bool paused() const { return _paused; }
    bool busy() const { return _playing || _paused || !_actions.empty() || _stepper->isRunning(); }
    State state() const;

private:
    enum ActionType : uint8_t { ACT_MOVE, ACT_PEN_DOWN, ACT_PEN_UP, ACT_DWELL, ACT_PAUSE, ACT_HOME };
    struct Action {
        ActionType type;
        float a, b, c;  // MOVE: x, y, feed; PEN_DOWN: pressure; DWELL: ms
    };
    static constexpr size_t ACTION_TARGET = 32;  // parse ahead this far

    StepperControl* _stepper{nullptr};
    PSRAMBuffer* _file{nullptr};
    PlotterState* _ui{nullptr};
    bool* _forceHpgl{nullptr};
    Hooks _hooks;
    GCodeParser _gcode;
    HPGLParser _hpgl;
    KnifeComp _knife;
    std::deque<Action> _actions;

    // Execution
    bool _paused{false};
    bool _penIsDown{false};
    bool _liftedForPause{false};
    bool _homePending{false};
    bool _dwelling{false};
    unsigned long _waitFrom{0}, _waitMs{0};

    // Planning (ahead of execution)
    bool _penPlanned{false};

    // File playback
    bool _playing{false};
    bool _isHpgl{false};
    bool _atEnd{false};
    bool _closing{false};       // all passes done, returning
    size_t _offset{0};
    char _hpglRepeat[3]{};      // command continued after splitting a long one
    int _pass{0}, _passes{1};
    int _copy{0}, _copies{1};

    // Placement on the mat
    float _scale{1};
    float _offX{0}, _offY{0};
    int _cols{1};
    float _stepX{0}, _stepY{0};

    // Bounding box of the cuts, measured by a dry run of the parsers
    bool _measuring{false};
    float _minX{0}, _minY{0}, _maxX{0}, _maxY{0};
    float _fromX{0}, _fromY{0};

    void onMove(float x, float y, float f);
    void onPen(bool down, float pressure);
    void push(ActionType t, float a = 0, float b = 0, float c = 0) { _actions.push_back(Action{t, a, b, c}); }
    void wait(unsigned long ms);
    void setPen(bool down, float pressure);
    void execute();
    void parse(const char* text);
    bool nextLine(char* out, size_t size);
    bool detectHpgl();
    void rewind();
    void nextRun();
    void place(float& x, float& y) const;
    bool measure();
    void planLayout();
};
