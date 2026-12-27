#include <Arduino.h>
#include "config.h"
#include "pin_check.h"
#include "plotter_controller.h"

PlotterController ctrl;

void motionTask(void *pvParameters) {
    bool pivotReported = false;
    while (true) {
        StepperControl& stepper = ctrl.getStepper();
        // Runs in every state: blade pivots and mat moves are not RUNNING
        stepper.run();

        State s = ctrl.getState().load();
        if (s != IDLE) stepper.holdMotors();  // no idle timeout during a job or pause
        if (s != KNIFE_PIVOT) pivotReported = false;

        if (!stepper.isRunning()) {
            if (s == RUNNING) {
                // Only if still RUNNING: STOP or pause may have changed it meanwhile
                if (ctrl.getState().compare_exchange_strong(s, IDLE)) {
                    ctrl.getMoveComplete().store(true);
                }
            } else if (s == KNIFE_PIVOT && !pivotReported) {
                pivotReported = true;  // once per pivot
                ctrl.getMoveComplete().store(true);
            }
        }
        vTaskDelay(1);
    }
}

void setup() {
    ctrl.initialize();
}

void loop() {
    ctrl.run();
}