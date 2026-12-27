#include <Arduino.h>
#include "config.h"
#include "pin_check.h"
#include "plotter_controller.h"

PlotterController ctrl;

void motionTask(void *pvParameters) {
    while (true) {
        if (ctrl.getState().load() == RUNNING) {
            ctrl.getStepper().run();
            if (!ctrl.getStepper().isRunning()) {
                ctrl.getState().store(IDLE);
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