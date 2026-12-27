#pragma once
// Compile-time check of the GPIO map in config.h for the ESP32-S3-N16R8.
// The build fails if a pin does not exist, is reserved, or is used twice.
#include <stddef.h>
#include <stdint.h>
#include "config.h"

namespace pin_check {

// Free GPIOs: 1-18, 21, 38-42, 46-48
constexpr bool usable(int p) {
    return (p >= 1 && p <= 18) || p == 21 || (p >= 38 && p <= 42) || (p >= 46 && p <= 48);
}
constexpr bool fitted(int p) { return p >= 0 && p != 255; }  // -1 / 255 = not connected

constexpr int PINS[] = {
    X_STEP_PIN, X_DIR_PIN, Y_STEP_PIN, Y_DIR_PIN, ENABLE_PIN, ENDSTOP_PIN, SOLENOID_PIN,
    POT_PIN, SPEED_PIN, ENC_A_PIN, ENC_B_PIN, BUZZER_PIN,
    OLED_CS, OLED_DC, OLED_RST, OLED_MOSI, OLED_SCK, OLED_MISO_UNUSED,
#if KBD_ENABLE
    KBD_CLK, KBD_DATA, KBD_LED_EN, KBD_STOP,
    KBD_ROW0, KBD_ROW1, KBD_ROW2, KBD_ROW3, KBD_ROW4,
#else
    BTN_UP_PIN, BTN_DOWN_PIN, BTN_SELECT_PIN, BTN_BACK_PIN,
#endif
};
constexpr size_t N = sizeof(PINS) / sizeof(PINS[0]);

constexpr bool allUsable(size_t i = 0) {
    return i >= N || ((!fitted(PINS[i]) || usable(PINS[i])) && allUsable(i + 1));
}
constexpr bool uniqueFrom(size_t i, size_t j) {
    return j >= N || ((!fitted(PINS[i]) || PINS[i] != PINS[j]) && uniqueFrom(i, j + 1));
}
constexpr bool allUnique(size_t i = 0) {
    return i >= N || (uniqueFrom(i, i + 1) && allUnique(i + 1));
}

static_assert(allUsable(), "config.h: a GPIO does not exist or is reserved on the ESP32-S3-N16R8");
static_assert(allUnique(), "config.h: two functions share the same GPIO");
static_assert(POT_PIN >= 1 && POT_PIN <= 10 && SPEED_PIN >= 1 && SPEED_PIN <= 10,
              "config.h: dials must be on ADC1 (GPIO 1-10); ADC2 does not work with WiFi");
static_assert(((SOLENOID_PWM_CH / 2) % 4) != ((BUZZER_PWM_CH / 2) % 4),
              "config.h: solenoid and buzzer PWM channels share a timer");

}  // namespace pin_check
