#include "job.h"
#include <Arduino.h>
#include <ctype.h>
#include <math.h>
#include <string.h>

void JobRunner::begin(StepperControl* stepper, PSRAMBuffer* file, PlotterState* ui, bool* forceHpgl, const Hooks& hooks) {
    _stepper = stepper;
    _file = file;
    _ui = ui;
    _forceHpgl = forceHpgl;
    _hooks = hooks;

    GCodeParser::Callbacks g;
    g.onMove = [this](float x, float y, float f) { onMove(x, y, f); };
    g.onSolenoid = [this](bool on, float p) { onPen(on, p); };
    g.onHome = [this]() { if (!_measuring) { push(ACT_HOME); _homePending = true; } };
    g.onDwell = [this](unsigned long ms) { if (!_measuring) push(ACT_DWELL, ms); };
    g.onPause = [this]() { if (!_measuring) push(ACT_PAUSE); };
    g.onEnd = [this]() { _atEnd = true; };
    g.onReport = [this]() { if (!_measuring) _hooks.report(); };
    g.onError = [this](const char* m) { if (!_measuring) _hooks.error(m); };
    _gcode.begin(g);

    HPGLParser::Callbacks h;
    h.onMove = g.onMove;
    h.onSolenoid = g.onSolenoid;
    h.onError = g.onError;
    _hpgl.begin(h);
}

State JobRunner::state() const {
    if (_paused) return PAUSED;
    if (_dwelling) return DWELL;
    if (_playing) return PLAYING_SD;
    return busy() ? RUNNING : IDLE;
}

// ─── Planning ───────────────────────────────────────────────

void JobRunner::onPen(bool down, float pressure) {
    _penPlanned = down;
    if (_measuring) return;
    if (down) push(ACT_PEN_DOWN, pressure);
    else push(ACT_PEN_UP);
}

void JobRunner::onMove(float x, float y, float f) {
    if (_measuring) {
        // A cut covers its end point and the point where the blade went down
        if (_penPlanned) {
            _minX = fminf(_minX, fminf(_fromX, x)); _maxX = fmaxf(_maxX, fmaxf(_fromX, x));
            _minY = fminf(_minY, fminf(_fromY, y)); _maxY = fmaxf(_maxY, fmaxf(_fromY, y));
        }
        _fromX = x; _fromY = y;
        return;
    }
    if (!_stepper->isHomed()) {
        _hooks.error("not homed");
        return;
    }

    if (_playing) place(x, y);
    x = constrain(x, 0.0f, X_MAX_MM);
    y = constrain(y, 0.0f, Y_MAX_MM);

    // The mat keys move the carriage outside of jobs
    if (_actions.empty() && !_stepper->isRunning()) _knife.setPosition(_stepper->currentX(), _stepper->currentY());

    float px, py;
    if (_knife.next(x, y, _penPlanned, px, py)) {
        push(ACT_PEN_UP);
        push(ACT_MOVE, constrain(px, 0.0f, X_MAX_MM), constrain(py, 0.0f, Y_MAX_MM), f * 0.5f);
        push(ACT_PEN_DOWN, -1);
    }
    push(ACT_MOVE, x, y, f);
}

void JobRunner::parse(const char* text) {
    if (_playing || _measuring ? _isHpgl : (*_forceHpgl || (isupper((unsigned char)text[0]) && isupper((unsigned char)text[1]))))
        _hpgl.parseLine(text);
    else
        _gcode.parseLine(text);
}

void JobRunner::line(const char* text) {
    while (*text == ' ' || *text == '\t') text++;
    parse(text);
}

// ─── Reading the file ───────────────────────────────────────

// HPGL starts with a two-letter command such as IN; or PU
bool JobRunner::detectHpgl() {
    if (*_forceHpgl) return true;
    const size_t size = _file->size();
    size_t i = 0;
    while (i < size) {
        const char c = _file->at(i);
        if (c == '(' || c == '%') {              // comment or program marker line
            while (i < size && _file->at(i) != '\n') i++;
        } else if (isspace((unsigned char)c) || c == ';') {
            // A ';' line is a G-code comment; HPGL only has it after a command
            if (c == ';') while (i < size && _file->at(i) != '\n') i++;
            else i++;
        } else {
            return isalpha((unsigned char)c) && isalpha(_file->at(i + 1));
        }
    }
    return false;
}

// Next command, without line ends. False at the end of the file.
bool JobRunner::nextLine(char* out, size_t size) {
    const size_t end = _file->size();
    size_t n = 0;

    if (!_isHpgl) {
        while (_offset < end) {
            const char c = _file->at(_offset++);
            if (c == '\n') { if (n) break; continue; }
            if (c == '\r' || (!n && isspace((unsigned char)c))) continue;
            if (n < size - 1) out[n++] = c;     // the rest of a long line is a comment
        }
        out[n] = '\0';
        return n > 0;
    }

    // HPGL: commands end with ';' or a line end. A long list of points is split
    // between two pairs and continued with the same command.
    if (_hpglRepeat[0]) {
        out[n++] = _hpglRepeat[0];
        out[n++] = _hpglRepeat[1];
        _hpglRepeat[0] = '\0';
    }
    int commas = 0;
    while (_offset < end) {
        const char c = _file->at(_offset++);
        if (c == ';' || c == '\n' || c == '\r') { if (n) break; continue; }
        if (!n && isspace((unsigned char)c)) continue;
        if (c == ',') commas++;
        if (c == ',' && commas % 2 == 0 && n > size - 40) {
            _hpglRepeat[0] = out[0];
            _hpglRepeat[1] = out[1];
            break;
        }
        if (n < size - 1) out[n++] = c;
    }
    out[n] = '\0';
    return n > 0;
}

// ─── Placement ──────────────────────────────────────────────

void JobRunner::place(float& x, float& y) const {
    if (_ui->funcs.flip) x = X_MAX_MM - x;
    if (_ui->mode == MODE_PORTRAIT) {
        const float t = x;
        x = y;
        y = X_MAX_MM - t;
    }
    x = x * _scale + _offX;
    y = y * _scale + _offY;
    if (_copy > 0) {
        x += (_copy % _cols) * _stepX;
        y += (_copy / _cols) * _stepY;
    }
}

// Finds the area covered by cuts. False if there are none.
bool JobRunner::measure() {
    _minX = _minY = 1e10f;
    _maxX = _maxY = -1e10f;
    _fromX = _fromY = 0;
    _measuring = true;
    rewind();
    char text[GCODE_LINE_MAX];
    while (!_atEnd && nextLine(text, sizeof(text))) parse(text);
    _measuring = false;
    return _maxX >= _minX && _maxY >= _minY;
}

void JobRunner::planLayout() {
    const bool fitPage = _ui->mode == MODE_FITPAGE;
    const bool fit = fitPage || _ui->mode == MODE_FITLENGTH;
    const bool fill = _ui->mode == MODE_AUTOFILL;
    const bool stack = _ui->mode == MODE_QUANTITY && _ui->quantityCopies > 1;

    _scale = fit ? 1.0f : _ui->sizeInches;
    _offX = _offY = 0;
    _copy = 0;
    _copies = 1;
    _cols = 1;
    if (!(fit || fill || stack || _ui->funcs.centerPoint)) return;
    if (!measure()) return;

    // Where the design lands on the mat before moving it
    const float matW = MAT_WIDTH_MM[_ui->matSize];
    const float matH = MAT_HEIGHT_MM[_ui->matSize];
    float x0 = _minX, y0 = _minY, x1 = _maxX, y1 = _maxY;
    place(x0, y0);
    place(x1, y1);
    if (x0 > x1) { const float t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { const float t = y0; y0 = y1; y1 = t; }
    float w = x1 - x0, h = y1 - y0;

    if (fit) {
        const float s = fitPage ? fminf(matW / fmaxf(w, 0.1f), matH / fmaxf(h, 0.1f))
                                : fmaxf(matW, matH) / fmaxf(fmaxf(w, h), 0.1f);
        _scale = s;
        x0 *= s; y0 *= s; w *= s; h *= s;
    }

    if (_ui->funcs.centerPoint) {
        _offX = _ui->bladeX - (x0 + w / 2);
        _offY = _ui->bladeY - (y0 + h / 2);
    } else if (fit || fill) {
        _offX = -x0;
        _offY = -y0;
    }

    if (fill || stack) {
        const float gap = _ui->funcs.paperSaver ? PAPER_SAVER_GAP_MM : COPY_GAP_MM;
        _stepX = fmaxf(w, 1.0f) + gap;
        _stepY = fmaxf(h, 1.0f) + gap;
        const int rows = 1 + (int)fmaxf(0, (matH - (y0 + _offY + h)) / _stepY);
        if (fill) {
            _cols = 1 + (int)fmaxf(0, (matW - (x0 + _offX + w)) / _stepX);
            _copies = min(_cols * rows, (int)AUTOFILL_MAX_COPIES);
        } else {
            _copies = min((int)_ui->quantityCopies, rows);
            if (_copies < _ui->quantityCopies) Serial.printf("// only %d copies fit on the mat\n", _copies);
        }
    }

    Serial.printf("// layout: scale %.3f, offset %.1f %.1f, %d copies\n", _scale, _offX, _offY, _copies);
    if (x0 + _offX < -0.1f || y0 + _offY < -0.1f || x0 + _offX + w > matW + 0.1f || y0 + _offY + h > matH + 0.1f)
        Serial.println("// warning: the design does not fit on the mat");
}

// ─── Playback control ───────────────────────────────────────

void JobRunner::rewind() {
    _offset = 0;
    _atEnd = false;
    _hpglRepeat[0] = '\0';
    _penPlanned = false;
    _gcode.reset(0, 0);
    _hpgl.reset();
}

bool JobRunner::start() {
    if (busy() || _file->size() == 0) return false;
    _isHpgl = detectHpgl();
    planLayout();
    rewind();
    _knife.reset(_stepper->currentX(), _stepper->currentY());
    _pass = 0;
    _passes = _ui->funcs.multiCut > 0 ? _ui->funcs.multiCut + 1 : 1;
    _ui->cutsRemaining = _passes;
    _closing = false;
    _playing = true;
    push(ACT_PEN_UP);
    if (!_stepper->isHomed()) {
        push(ACT_HOME);
        _homePending = true;
    }
    return true;
}

// The file has been played once: next pass, next copy, or finish.
void JobRunner::nextRun() {
    if (_closing) {
        _playing = false;
        _gcode.reset(_stepper->currentX(), _stepper->currentY());
        _hooks.finished();
        return;
    }
    push(ACT_PEN_UP);
    if (++_pass >= _passes) {
        _pass = 0;
        _copy++;
    }
    if (_copy >= _copies) {
        _copy = 0;
        _ui->cutsRemaining = 0;
        _closing = true;
        if (_ui->funcs.lineReturn) push(ACT_MOVE, 0, _stepper->targetY(), DEFAULT_FEED);
        return;
    }
    _ui->cutsRemaining = _passes - _pass;
    Serial.printf("// copy %d/%d, pass %d/%d\n", _copy + 1, _copies, _pass + 1, _passes);
    rewind();
    _knife.reset(_stepper->targetX(), _stepper->targetY());
}

void JobRunner::stop() {
    _stepper->stop();
    _actions.clear();
    setPen(false, -1);
    _playing = _paused = _liftedForPause = _homePending = _dwelling = false;
    _penPlanned = false;
    _waitMs = 0;
    _copy = 0;
    _ui->cutsRemaining = 0;
    _gcode.reset(_stepper->currentX(), _stepper->currentY());
    _hpgl.reset();
    _knife.reset(_stepper->currentX(), _stepper->currentY());
}

void JobRunner::pause() {
    if (_paused || !busy()) return;
    _paused = true;

    // Take back the moves that have not started, except the ones needed to stop
    static PlannerMove moves[PLANNER_BUFFER];
    for (int i = _stepper->takeBack(moves); i-- > 0;) {
        _actions.push_front(Action{ACT_MOVE, moves[i].targetStepX / STEP_PER_MM, moves[i].targetStepY / STEP_PER_MM,
                                   moves[i].feedrate * 60.0f});
    }
}

void JobRunner::resume() {
    if (!_paused) return;
    _paused = false;
    if (_liftedForPause) setPen(true, -1);
    _liftedForPause = false;
}

// ─── Execution ──────────────────────────────────────────────

void JobRunner::wait(unsigned long ms) {
    _waitFrom = millis();
    _waitMs = ms;
}

void JobRunner::setPen(bool down, float pressure) {
    _hooks.setPen(down, pressure);
    if (down != _penIsDown) wait(SOLENOID_SETTLE_MS);  // let the blade arrive
    _penIsDown = down;
}

void JobRunner::update() {
    if (_paused) {
        if (_penIsDown && !_stepper->isRunning()) {
            setPen(false, -1);
            _liftedForPause = true;
        }
        return;
    }

    char text[GCODE_LINE_MAX];
    while (_playing && !_closing && !_atEnd && acceptsLine()) {
        if (nextLine(text, sizeof(text))) parse(text);
        else _atEnd = true;
    }

    execute();

    if (_playing && !_paused && (_atEnd || _closing) && _actions.empty() && !_stepper->isRunning()) nextRun();
}

void JobRunner::execute() {
    while (!_actions.empty() && !_paused) {
        if (_waitMs && millis() - _waitFrom < _waitMs) return;
        _waitMs = 0;
        _dwelling = false;

        const Action a = _actions.front();
        if (a.type == ACT_MOVE) {
            if (!_stepper->wantsMove()) return;
            if (!_stepper->queueMove(a.a, a.b, a.c)) return;
            _actions.pop_front();
            continue;
        }

        // Everything else happens after the motion before it
        if (_stepper->isRunning()) return;
        _actions.pop_front();
        switch (a.type) {
            case ACT_PEN_DOWN: setPen(true, a.a); break;
            case ACT_PEN_UP:   setPen(false, -1); break;
            case ACT_DWELL:
                _dwelling = true;
                wait((unsigned long)a.a);
                break;
            case ACT_PAUSE:
                _paused = true;
                _hooks.paused();
                break;
            case ACT_HOME:
                setPen(false, -1);
                _penPlanned = false;
                if (!_hooks.home()) {
                    stop();
                    _hooks.error("homing failed");
                    return;
                }
                _homePending = false;
                _knife.reset(_stepper->currentX(), _stepper->currentY());
                if (!_playing) _gcode.setPosition(_stepper->currentX(), _stepper->currentY());
                break;
            default: break;
        }
    }
    if (_actions.empty() && !(_waitMs && millis() - _waitFrom < _waitMs)) {
        _waitMs = 0;
        _dwelling = false;
    }
}
