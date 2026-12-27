#include <Arduino.h>
#include <cmath>
#include <driver/timer.h>
#include "config.h"
#include "stepper.h"

static_assert((STEP_BUFFER & (STEP_BUFFER - 1)) == 0, "STEP_BUFFER must be a power of two");

static constexpr timer_group_t STEP_TIMER_GROUP = TIMER_GROUP_1;
static constexpr timer_idx_t   STEP_TIMER       = TIMER_1;

// Shared with the ISR. The builtins are always inlined, so the ISR never calls
// code in flash (it must also run while flash is being written).
#define LOAD(v)     __atomic_load_n(&(v), __ATOMIC_SEQ_CST)
#define STORE(v, x) __atomic_store_n(&(v), (uint32_t)(x), __ATOMIC_SEQ_CST)

// ── Fast GPIO helpers (IRAM for speed) ──────────────────────

static IRAM_ATTR void gpioSet(int pin, bool level) {
    if (pin < 32) {
        if (level) GPIO.out_w1ts = (1U << pin);
        else       GPIO.out_w1tc = (1U << pin);
    } else {
        if (level) GPIO.out1_w1ts.val = (1U << (pin - 32));
        else       GPIO.out1_w1tc.val = (1U << (pin - 32));
    }
}

namespace {
// Holds the planner lock for the current scope. The lock is recursive.
struct Guard {
    SemaphoreHandle_t lock;
    explicit Guard(SemaphoreHandle_t l) : lock(l) { xSemaphoreTakeRecursive(lock, portMAX_DELAY); }
    ~Guard() { xSemaphoreGiveRecursive(lock); }
};
}

// ── Init ─────────────────────────────────────────────────────

void StepperControl::init() {
    _lock = xSemaphoreCreateRecursiveMutex();

    digitalWrite(ENABLE_PIN, HIGH); // disabled (active low)
    pinMode(ENABLE_PIN, OUTPUT);

    pinMode(X_STEP_PIN, OUTPUT);
    pinMode(X_DIR_PIN, OUTPUT);
    pinMode(Y_STEP_PIN, OUTPUT);
    pinMode(Y_DIR_PIN, OUTPUT);

    digitalWrite(X_STEP_PIN, LOW);
    digitalWrite(Y_STEP_PIN, LOW);
    digitalWrite(X_DIR_PIN, LOW);
    digitalWrite(Y_DIR_PIN, LOW);

    enable(false);

    // 1 µs ticks. The counter reloads at each alarm, so interrupt delays do
    // not add up from one step to the next.
    timer_config_t cfg = {};
    cfg.alarm_en    = TIMER_ALARM_EN;
    cfg.counter_en  = TIMER_PAUSE;
    cfg.intr_type   = TIMER_INTR_LEVEL;
    cfg.counter_dir = TIMER_COUNT_UP;
    cfg.auto_reload = TIMER_AUTORELOAD_EN;
    cfg.divider     = 80;  // 80 MHz APB clock
    timer_init(STEP_TIMER_GROUP, STEP_TIMER, &cfg);
    timer_set_counter_value(STEP_TIMER_GROUP, STEP_TIMER, 0);
    esp_err_t err = timer_isr_callback_add(STEP_TIMER_GROUP, STEP_TIMER, onTimer, this,
                                           ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL3);
    if (err != ESP_OK) Serial.printf("error: step timer setup failed (%d)\n", (int)err);
}

void StepperControl::enable(bool en) {
    digitalWrite(ENABLE_PIN, en ? LOW : HIGH);
    _enabled = en;
    _lastActiveMs = millis();
}

void StepperControl::holdMotors() {
    _lastActiveMs = millis();
}

// ── Step output (interrupt) ──────────────────────────────────

void IRAM_ATTR StepperControl::writeDirections(uint32_t bits) {
    gpioSet(X_DIR_PIN, bits & EV_DIR_X);
    gpioSet(Y_DIR_PIN, bits & EV_DIR_Y);
}

// Sends the step that is due and sets the alarm for the one after it.
bool IRAM_ATTR StepperControl::onTimer(void* arg) {
    StepperControl* self = static_cast<StepperControl*>(arg);
    STORE(self->_inIsr, 1);

    if (!LOAD(self->_flushing) && LOAD(self->_timerOn)) {
        uint32_t tail = LOAD(self->_tail);
        const uint32_t ev = self->_steps[tail & (STEP_BUFFER - 1)];

        self->writeDirections(ev);
        ets_delay_us(1);  // direction setup time
        if (ev & EV_STEP_X) gpioSet(X_STEP_PIN, true);
        if (ev & EV_STEP_Y) gpioSet(Y_STEP_PIN, true);
        ets_delay_us(STEP_PULSE_US);
        if (ev & EV_STEP_X) gpioSet(X_STEP_PIN, false);
        if (ev & EV_STEP_Y) gpioSet(Y_STEP_PIN, false);

        if (ev & EV_STEP_X) self->_stepX = self->_stepX + ((ev & EV_DIR_X) ? 1 : -1);
        if (ev & EV_STEP_Y) self->_stepY = self->_stepY + ((ev & EV_DIR_Y) ? 1 : -1);

        tail++;
        STORE(self->_tail, tail);
        if (tail != LOAD(self->_head)) {
            timer_group_set_alarm_value_in_isr(STEP_TIMER_GROUP, STEP_TIMER,
                                               self->_steps[tail & (STEP_BUFFER - 1)] & EV_US);
        } else {
            // Nothing left. run() restarts the timer when there is more.
            timer_group_set_counter_enable_in_isr(STEP_TIMER_GROUP, STEP_TIMER, TIMER_PAUSE);
            STORE(self->_timerOn, 0);
        }
    }

    STORE(self->_inIsr, 0);
    return false;
}

// Starts sending if the timer is stopped and steps are waiting.
void StepperControl::startTimer() {
    if (LOAD(_timerOn)) return;
    const uint32_t tail = LOAD(_tail);
    if (tail == LOAD(_head)) return;
    timer_set_counter_value(STEP_TIMER_GROUP, STEP_TIMER, 0);
    timer_set_alarm_value(STEP_TIMER_GROUP, STEP_TIMER, _steps[tail & (STEP_BUFFER - 1)] & EV_US);
    timer_set_alarm(STEP_TIMER_GROUP, STEP_TIMER, TIMER_ALARM_EN);
    STORE(_timerOn, 1);
    timer_start(STEP_TIMER_GROUP, STEP_TIMER);
}

// ── Planner queue ────────────────────────────────────────────

void StepperControl::setTarget(float x, float y, float feedrate) {
    Guard g(_lock);
    queueFlush();
    queueMove(x, y, feedrate);
}

bool StepperControl::queueMove(float x, float y, float feedrate) {
    Guard g(_lock);
    if (_queueCount >= PLANNER_BUFFER) return false;

    const int32_t tx = lroundf(x * STEP_PER_MM);
    const int32_t ty = lroundf(y * STEP_PER_MM);
    if (tx == _planStepX && ty == _planStepY) return true;  // nothing to move

    PlannerMove& m = _queue[(_queueHead + _queueCount) % PLANNER_BUFFER];
    m.targetStepX = tx;
    m.targetStepY = ty;
    m.feedrate = constrain(feedrate, 10.0f, MAX_FEEDRATE) / 60.0f;
    _planStepX = tx;
    _planStepY = ty;
    _queueCount = _queueCount + 1;
    return true;
}

bool StepperControl::isRunning() const {
    return _queueCount > 0 || _moveActive || LOAD(_tail) != LOAD(_head);
}

void StepperControl::queueFlush() {
    Guard g(_lock);

    // Stop the ISR before touching its buffer
    STORE(_flushing, 1);
    timer_pause(STEP_TIMER_GROUP, STEP_TIMER);
    while (LOAD(_inIsr)) {}
    STORE(_timerOn, 0);
    STORE(_tail, LOAD(_head));
    STORE(_flushing, 0);

    _queueHead = 0;
    _queueCount = 0;
    _moveActive = false;
    _carryUs = 0;
    _planStepX = _bufStepX = _stepX;
    _planStepY = _bufStepY = _stepY;
}

void StepperControl::moveRelative(float dx, float dy, float feedrate) {
    float nx = constrain(currentX() + dx, 0, X_MAX_MM);
    float ny = constrain(currentY() + dy, 0, Y_MAX_MM);
    setTarget(nx, ny, feedrate);
}

void StepperControl::stop() {
    queueFlush();
}

float StepperControl::targetX() {
    return (float)_planStepX / STEP_PER_MM;
}

float StepperControl::targetY() {
    return (float)_planStepY / STEP_PER_MM;
}

void StepperControl::setCurrentPosition(float x, float y) {
    Guard g(_lock);
    queueFlush();
    _planStepX = _bufStepX = _stepX = lroundf(x * STEP_PER_MM);
    _planStepY = _bufStepY = _stepY = lroundf(y * STEP_PER_MM);
}

// ── Step planning (motion task) ──────────────────────────────

// Takes the next move from the queue. It starts where the previous one ends.
bool StepperControl::startNextMove() {
    if (_queueCount == 0) return false;
    const PlannerMove m = _queue[_queueHead];
    _queueHead = (_queueHead + 1) % PLANNER_BUFFER;

    const int32_t dx = m.targetStepX - _bufStepX;
    const int32_t dy = m.targetStepY - _bufStepY;
    _bufStepX = m.targetStepX;
    _bufStepY = m.targetStepY;

    float v = m.feedrate;
    const float cap = _maxFeedOverride / 60.0f;  // speed dial
    if (cap > 0 && v > cap) v = cap;

    _dx = abs(dx);
    _dy = abs(dy);
    _major = max(_dx, _dy);
    _index = 1;
    _err = _major / 2;
    _moveBits = (dx >= 0 ? EV_DIR_X : 0) | (dy >= 0 ? EV_DIR_Y : 0);
    _lastStepUs = 0;
    _profile.plan(hypotf(dx, dy) / STEP_PER_MM, v, ACCELERATION, JERK);
    _moveActive = true;
    _queueCount = _queueCount - 1;  // after _moveActive, so isRunning() never drops out

    if (!_enabled) enable(true);
    return true;
}

// Fills the step buffer from the active move.
void StepperControl::pushSteps() {
    const float mmPerStep = _profile.dist / _major;

    while (_index <= _major) {
        const uint32_t head = LOAD(_head);
        if (head - LOAD(_tail) >= STEP_BUFFER) return;  // full, continue next time

        // Each step is due halfway through its own slice of the distance
        const uint64_t due = (uint64_t)(_profile.timeAt((_index - 0.5f) * mmPerStep) * 1e6f);
        uint32_t wait = _carryUs + (due > _lastStepUs ? (uint32_t)(due - _lastStepUs) : 0);
        if (wait < MIN_STEP_US) wait = MIN_STEP_US;
        if (wait > EV_US) wait = EV_US;
        _lastStepUs = due;
        _carryUs = 0;

        // Bresenham: the longer axis steps every time, the shorter one in proportion
        uint32_t bits = _moveBits;
        _err -= min(_dx, _dy);
        const bool minor = _err < 0;
        if (minor) _err += _major;
        if (_dx >= _dy || minor) bits |= EV_STEP_X;
        if (_dy > _dx || minor) bits |= EV_STEP_Y;

        _steps[head & (STEP_BUFFER - 1)] = wait | bits;
        STORE(_head, head + 1);
        _index++;
    }

    const uint64_t total = (uint64_t)(_profile.tTotal * 1e6f);
    _carryUs = total > _lastStepUs ? (uint32_t)(total - _lastStepUs) : 0;
    _moveActive = false;
}

void StepperControl::run() {
    // Busy means homing or a flush on the other core: just try again next time
    if (xSemaphoreTakeRecursive(_lock, 0) != pdTRUE) return;

    // Buffer moves until the queue is empty or the step buffer is full
    while ((_moveActive || startNextMove())) {
        pushSteps();
        startTimer();
        if (_moveActive) break;
    }
    startTimer();

    if (isRunning()) {
        _lastActiveMs = millis();
    } else {
        _carryUs = 0;
        if (_enabled && millis() - _lastActiveMs > MOTOR_IDLE_TIMEOUT_MS) enable(false);
    }
    xSemaphoreGiveRecursive(_lock);
}

// ── Homing ──────────────────────────────────────────────────
//
// Endstop is on the right side at X_MAX_MM. Home = rightmost,
// then back off to release the switch. Blocks until done.

// The main loop, which normally checks this key, waits while homing.
static bool stopKeyPressed() {
#if KBD_ENABLE && KBD_STOP >= 0
    return digitalRead(KBD_STOP) == LOW;
#else
    return false;
#endif
}

void StepperControl::homingStep(bool positive, uint32_t delayUs) {
    gpioSet(X_STEP_PIN, true);
    delayMicroseconds(STEP_PULSE_US);
    gpioSet(X_STEP_PIN, false);
    _stepX = _stepX + (positive ? 1 : -1);
    delayMicroseconds(delayUs);
}

bool StepperControl::homeX() {
    Guard g(_lock);
    queueFlush();
    _homed = false;
    enable(true);

    // Move right (positive X) until endstop triggers
    digitalWrite(X_DIR_PIN, HIGH);
    float stepDelayUs = 60.0f / (HOMING_FEED * STEP_PER_MM) * 1e6f;
    if (stepDelayUs < HOMING_MIN_STEP_US) stepDelayUs = HOMING_MIN_STEP_US;

    int32_t steps = 0;
    while (steps < HOMING_MAX_STEPS && !ENDSTOP_TRIGGERED && !stopKeyPressed()) {
        homingStep(true, (uint32_t)stepDelayUs);
        steps++;
    }

    if (!ENDSTOP_TRIGGERED) {
        Serial.println("error: homing stopped - endstop not triggered");
        queueFlush();  // plan from the current position
        return false;
    }

    // Home = X_MAX_MM
    _stepX = lroundf(X_MAX_MM * STEP_PER_MM);

    // Back off left
    digitalWrite(X_DIR_PIN, LOW);
    const int32_t backoff = lroundf(HOMING_BACKOFF * STEP_PER_MM);
    for (int32_t i = 0; i < backoff; i++) homingStep(false, (uint32_t)stepDelayUs);

    queueFlush();  // plan from the current position
    _homed = true;
    holdMotors();
    return true;
}
