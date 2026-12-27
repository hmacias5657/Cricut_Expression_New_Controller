#pragma once
#include <math.h>

// Jerk-limited speed curves. Plain math with no hardware access, so it can be
// tested on a computer. Units: mm, s, mm/s, mm/s², mm/s³.

// Smooth change between a slow and a fast speed: acceleration ramps up at J,
// holds at A if there is room, and ramps down to zero again. Slowing down is
// the same curve run backwards.
struct SpeedRamp {
    float vLow{0}, vHigh{0};
    float jerk{1};
    float tJerk{0};   // each jerk part
    float tConst{0};  // constant acceleration between them
    float time{0};
    float dist{0};

    void plan(float low, float high, float A, float J) {
        vLow = low;
        vHigh = high > low ? high : low;
        jerk = J;
        const float dv = vHigh - vLow;
        const bool full = dv > A * A / J;
        tJerk = full ? A / J : sqrtf(dv / J);
        tConst = full ? dv / A - A / J : 0.0f;
        time = 2.0f * tJerk + tConst;
        dist = 0.5f * (vLow + vHigh) * time;
    }

    static float distance(float v0, float v1, float A, float J) {
        const float dv = fabsf(v1 - v0);
        const float t = dv > A * A / J ? dv / A + A / J : 2.0f * sqrtf(dv / J);
        return 0.5f * (v0 + v1) * t;
    }

    // Time since the slow end at which s mm have been covered, 0 <= s <= dist.
    float timeAt(float s) const {
        if (s <= 0) return 0;
        if (s >= dist) return time;
        const float a  = jerk * tJerk;
        const float v1 = vLow + 0.5f * a * tJerk;
        const float s1 = (vLow + a * tJerk / 6.0f) * tJerk;
        if (s <= s1) return solve(vLow, jerk, s);
        const float r = s - s1;
        if (r <= (v1 + 0.5f * a * tConst) * tConst)
            return tJerk + 2.0f * r / (v1 + sqrtf(v1 * v1 + 2.0f * a * r));
        return time - solve(vHigh, -jerk, dist - s);
    }

private:
    // Solves v*t + j*t³/6 = s for the smallest positive t.
    static float solve(float v, float j, float s) {
        float t;
        if (j > 0) {
            // Both are too large, so Newton comes down to the answer
            t = cbrtf(6.0f * s / j);
            if (v * t > s) t = s / v;
        } else {
            t = s / v;
        }
        for (int i = 0; i < 6; i++) {
            const float step = (v * t + j * t * t * t / 6.0f - s) / (v + 0.5f * j * t * t);
            t -= step;
            if (fabsf(step) < 1e-7f) break;
        }
        return t;
    }
};

// One move: from its entry speed up to a peak, cruise, down to its exit speed.
struct MotionProfile {
    float dist{0};
    float vPeak{0};
    float tCruise{0};
    float tTotal{0};
    SpeedRamp up, down;

    // Highest speed that can be reached from v0 within D mm.
    static float reachable(float v0, float D, float A, float J) {
        float lo = v0, hi = v0 + 1.0f;
        while (SpeedRamp::distance(v0, hi, A, J) < D) { lo = hi; hi *= 2.0f; }
        for (int i = 0; i < 14; i++) {
            const float mid = 0.5f * (lo + hi);
            if (SpeedRamp::distance(v0, mid, A, J) <= D) lo = mid;
            else hi = mid;
        }
        return lo;
    }

    // Highest speed from which v1 can be reached within D mm by slowing down.
    // Slowing down to a third of a speed takes more room than stopping, so this
    // leaves room for every end speed above v1 too: raising the end speed later,
    // when more moves are known, is then always possible.
    static float brakeFrom(float v1, float D, float A, float J) {
        float lo = v1, hi = v1 + 1.0f;
        while (brakeRoom(hi, v1, A, J) <= D) { lo = hi; hi *= 2.0f; }
        for (int i = 0; i < 14; i++) {
            const float mid = 0.5f * (lo + hi);
            if (brakeRoom(mid, v1, A, J) <= D) lo = mid;
            else hi = mid;
        }
        return lo;
    }

    // Lowest end speed for a move of D mm that starts at v0. Every speed from
    // there up to v0 is possible too.
    static float slowest(float v0, float D, float A, float J) {
        if (brakeRoom(v0, 0, A, J) <= D) return 0;
        float lo = 0, hi = v0;
        for (int i = 0; i < 14; i++) {
            const float mid = 0.5f * (lo + hi);
            if (brakeRoom(v0, mid, A, J) <= D) hi = mid;
            else lo = mid;
        }
        return hi;
    }

    // vIn and vOut must be possible within D. V is the speed limit.
    void plan(float D, float vIn, float vOut, float V, float A, float J) {
        dist = D;
        const float vMin = fmaxf(vIn, vOut);
        vPeak = fmaxf(V, vMin);
        if (needed(vIn, vPeak, vOut, A, J) > D) {
            float lo = vMin, hi = vPeak;
            for (int i = 0; i < 18; i++) {
                const float mid = 0.5f * (lo + hi);
                if (needed(vIn, mid, vOut, A, J) <= D) lo = mid;
                else hi = mid;
            }
            vPeak = lo;
        }
        if (vPeak < 0.01f) vPeak = 0.01f;
        up.plan(vIn, vPeak, A, J);
        down.plan(vOut, vPeak, A, J);
        const float cruise = D - up.dist - down.dist;
        tCruise = cruise > 0 ? cruise / vPeak : 0;
        tTotal = up.time + tCruise + down.time;
    }

    // Time at which the move has covered s mm.
    float timeAt(float s) const {
        if (s <= 0) return 0;
        if (s >= dist) return tTotal;
        if (s < up.dist) return up.timeAt(s);
        if (dist - s < down.dist) return tTotal - down.timeAt(dist - s);
        return up.time + (s - up.dist) / vPeak;
    }

private:
    // Longest distance needed to slow down from v0 to any speed in [v1, v0]
    static float brakeRoom(float v0, float v1, float A, float J) {
        const float worst = fminf(v0 / 3.0f, 0.5f * A * A / J);
        return SpeedRamp::distance(v0, fmaxf(v1, worst), A, J);
    }

    static float needed(float vIn, float v, float vOut, float A, float J) {
        return SpeedRamp::distance(vIn, v, A, J) + SpeedRamp::distance(v, vOut, A, J);
    }
};
