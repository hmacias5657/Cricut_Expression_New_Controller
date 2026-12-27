#pragma once
#include <math.h>

// Jerk-limited S-curve for one move that starts and ends at rest.
//
// Acceleration ramps up at J, holds at A (if there is room), ramps down, then
// the move cruises at the peak speed and decelerates as the mirror image.
// Plain math with no hardware access, so it can be tested on a computer.
struct MotionProfile {
    float dist{0};    // mm
    float jerk{0};    // mm/s³
    float vPeak{0};   // mm/s, never above the requested speed
    float tJerk{0};   // s, length of each jerk ramp
    float tConst{0};  // s, constant acceleration between the ramps
    float tAccel{0};  // s, whole acceleration phase
    float sAccel{0};  // mm, distance covered while accelerating
    float tTotal{0};  // s

    void plan(float D, float V, float A, float J) {
        dist = D;
        jerk = J;
        const float vRamps = A * A / J;  // speed reached if A is only just reached

        // Distance to accelerate to v and stop again is v * tAccel(v).
        // If that does not fit in D, solve v * tAccel(v) = D for v.
        vPeak = V;
        if (V * accelTime(V, A, J) > D) {
            vPeak = cbrtf(D * D * J * 0.25f);
            if (vPeak > vRamps) {
                const float r = A / J;
                vPeak = 0.5f * A * (sqrtf(r * r + 4.0f * D / A) - r);
            }
            if (vPeak > V) vPeak = V;
        }

        tJerk  = (vPeak < vRamps) ? sqrtf(vPeak / J) : A / J;
        tConst = (vPeak < vRamps) ? 0.0f : vPeak / A - A / J;
        tAccel = 2.0f * tJerk + tConst;
        sAccel = 0.5f * vPeak * tAccel;
        if (sAccel > 0.5f * D) sAccel = 0.5f * D;  // rounding only
        tTotal = 2.0f * tAccel + (D - 2.0f * sAccel) / vPeak;
    }

    // Time (s) at which the move has covered s mm.
    float timeAt(float s) const {
        if (s <= 0) return 0;
        if (s >= dist) return tTotal;
        if (s < sAccel) return accelTimeAt(s);
        if (s > dist - sAccel) return tTotal - accelTimeAt(dist - s);
        return tAccel + (s - sAccel) / vPeak;
    }

private:
    static float accelTime(float v, float A, float J) {
        return (v < A * A / J) ? 2.0f * sqrtf(v / J) : v / A + A / J;
    }

    // Inverse of the distance curve during acceleration, 0 <= s <= sAccel.
    float accelTimeAt(float s) const {
        const float a  = jerk * tJerk;
        const float v1 = 0.5f * a * tJerk;
        const float s1 = a * tJerk * tJerk / 6.0f;
        if (s <= s1) return cbrtf(6.0f * s / jerk);

        const float r = s - s1;
        if (r <= v1 * tConst + 0.5f * a * tConst * tConst)
            return tJerk + 2.0f * r / (v1 + sqrtf(v1 * v1 + 2.0f * a * r));

        // Second ramp, measured back from its end: vPeak*u - J*u³/6 = left
        const float left = sAccel - s;
        float u = left / vPeak;
        for (int i = 0; i < 4; i++)
            u -= (vPeak * u - jerk * u * u * u / 6.0f - left) / (vPeak - 0.5f * jerk * u * u);
        return tAccel - u;
    }
};
