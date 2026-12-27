#pragma once
#include <cstdint>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "config.h"
#include "motion_profile.h"

// Motion runs in two stages:
//   run()   (motion task) works out when each step is due and buffers it.
//   onTimer (hardware timer interrupt) sends the steps at those times.
// The position counts only steps that were really sent to the drivers.

struct PlannerMove {
    int32_t targetStepX{0};
    int32_t targetStepY{0};
    float feedrate{0};       // mm/s
    float length{0};         // mm
    float maxEntry{0};       // mm/s, limit for passing the corner before this move
};

class StepperControl {
public:
    void init();
    void enable(bool en);
    void setTarget(float x, float y, float feedrate);   // drops queued moves first
    void moveRelative(float dx, float dy, float feedrate);
    bool homeX();       // blocks; false if the endstop was not reached or STOP was pressed
    bool isHomed() { return _homed; }
    bool isRunning() const;
    bool queueMove(float x, float y, float feedrate);   // false if the queue is full
    bool isQueueFull() const { return _queueCount >= PLANNER_BUFFER; }
    bool isQueueEmpty() const { return _queueCount == 0; }
    bool wantsMove();        // room, and too little queued to run at full speed
    // Removes queued moves that are not needed to come to a stop and returns
    // them, first one first. Returns how many (up to PLANNER_BUFFER).
    int takeBack(PlannerMove* out);
    int queueRemaining() const { return PLANNER_BUFFER - _queueCount; }
    void queueFlush();  // stop at once and drop all moves; motors stay powered
    void run();         // call often from the motion task, in every state
    void stop();
    void holdMotors();  // restart the idle timeout
    float currentX() { return (float)_stepX / STEP_PER_MM; }
    float currentY() { return (float)_stepY / STEP_PER_MM; }
    float targetX();
    float targetY();
    void setCurrentPosition(float x, float y);
    void setMaxFeedrateOverride(float mm_min) { _maxFeedOverride = mm_min; }

private:
    volatile bool _homed{false};
    SemaphoreHandle_t _lock{nullptr};  // recursive; guards the planner, not the ISR

    // Position in steps actually sent. Written by the ISR while moving.
    volatile int32_t _stepX{0};
    volatile int32_t _stepY{0};

    // Where the last queued move ends, i.e. where the next one starts
    int32_t _planStepX{0};
    int32_t _planStepY{0};

    // Where the last buffered move ends
    int32_t _bufStepX{0};
    int32_t _bufStepY{0};

    // Direction and length of the last queued move, for the corner speed
    float _lastDirX{0}, _lastDirY{0}, _lastLength{0};
    volatile uint32_t _lastQueuedMs{0};

    // Speed at the end of the last started move
    float _exitSpeed{0};

    // Move being converted into steps
    MotionProfile _profile;
    volatile bool _moveActive{false};
    int32_t _dx{0}, _dy{0};      // absolute step counts
    int32_t _major{0};           // steps on the longer axis
    int32_t _index{0};           // next major step, 1.._major
    int32_t _err{0};             // Bresenham error for the shorter axis
    uint32_t _moveBits{0};       // direction bits
    uint64_t _lastStepUs{0};     // time of the previous step within the move
    uint32_t _carryUs{0};        // rest of the previous move after its last step

    // Runtime max speed cap from potentiometer (mm/min, 0 = disabled)
    volatile float _maxFeedOverride{0};

    // Idle timeout
    volatile bool _enabled{false};
    volatile uint32_t _lastActiveMs{0};

    // Planner queue
    PlannerMove _queue[PLANNER_BUFFER];
    int _queueHead{0};
    volatile int _queueCount{0};

    // Step buffer: written by run(), read by the ISR.
    // Each entry holds the wait before the step in µs plus the EV_* bits.
    static constexpr uint32_t EV_STEP_X = 1u << 31;
    static constexpr uint32_t EV_STEP_Y = 1u << 30;
    static constexpr uint32_t EV_DIR_X  = 1u << 29;  // set = positive
    static constexpr uint32_t EV_DIR_Y  = 1u << 28;
    static constexpr uint32_t EV_US     = EV_DIR_Y - 1;
    uint32_t _steps[STEP_BUFFER];
    uint32_t _head{0};           // next free entry
    uint32_t _tail{0};           // next entry to send
    uint32_t _timerOn{0};
    uint32_t _pushedUs{0};       // running totals of the waits; the difference is
    uint32_t _sentUs{0};         // how far ahead the buffer reaches
    uint32_t _flushing{0};
    uint32_t _inIsr{0};

    bool startNextMove();
    float cornerSpeed(float dirX, float dirY, float length) const;
    float plannedExit(int count) const;
    bool aheadEnough();
    void pushSteps();
    void startTimer();
    void writeDirections(uint32_t bits);
    void homingStep(bool positive, uint32_t delayUs);
    static bool onTimer(void* arg);
};
