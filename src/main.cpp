#include <Arduino.h>
#include "config.h"
#include "pin_check.h"
#include "plotter_controller.h"

PlotterController ctrl;

void motionTask(void *pvParameters) {
    while (true) {
        ctrl.getStepper().run();
        // No idle timeout during a job or pause
        if (ctrl.getState().load() != IDLE) ctrl.getStepper().holdMotors();
        vTaskDelay(1);
    }
}

void setup() {
    ctrl.initialize();
}

void loop() {
    ctrl.run();
}