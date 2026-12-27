#include "knife_comp.h"
#include "config.h"
#include <math.h>

void KnifeComp::reset(float x, float y) {
    _x = x;
    _y = y;
    _cutting = false;
}

void KnifeComp::setPosition(float x, float y) {
    _x = x;
    _y = y;
}

bool KnifeComp::next(float x, float y, bool penDown, float& pivotX, float& pivotY) {
    const float dx = x - _x;
    const float dy = y - _y;
    const float dist = hypotf(dx, dy);
    if (dist < 0.01f) return false;

    const float angle = atan2f(dy, dx);
    bool pivot = false;

#if KNIFE_COMPENSATION_ENABLE
    if (penDown && _cutting) {
        const float turn = fabsf(remainderf(angle - _angle, 2.0f * (float)M_PI));
        if (turn > KNIFE_ANGLE_THRESHOLD_DEG * (float)M_PI / 180.0f) {
            // Not past the end of a short segment
            const float len = fminf(KNIFE_OFFSET_MM, dist);
            pivotX = _x + cosf(angle) * len;
            pivotY = _y + sinf(angle) * len;
            pivot = true;
        }
    }
#endif

    _x = x;
    _y = y;
    _angle = angle;
    _cutting = penDown;
    return pivot;
}
