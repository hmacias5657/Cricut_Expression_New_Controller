#pragma once

// Drag knife compensation. At a sharp corner the blade must be lifted, moved
// a little in the new direction and lowered again, so that it swivels.
class KnifeComp {
public:
    void reset(float x, float y);         // blade up at x, y; direction unknown
    void setPosition(float x, float y);

    // Tells the planner about the next move. Returns true if the blade must
    // first pivot at pivotX, pivotY.
    bool next(float x, float y, bool penDown, float& pivotX, float& pivotY);

private:
    float _x{0}, _y{0};
    float _angle{0};
    bool  _cutting{false};  // the previous move was a cut, so _angle is valid
};
