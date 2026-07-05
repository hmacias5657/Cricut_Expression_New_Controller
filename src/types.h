// types.h — Shared type definitions for the plotter firmware
#pragma once

// State machine states
enum State { IDLE, RUNNING, HOMING, DWELL, PLAYING_SD, PAUSED, PLOTTING_SVG, KNIFE_PIVOT };

// Post-cut action types
enum PostCutAction { POST_NONE, POST_LINE_RETURN, POST_MULTI_CUT, POST_REPLAY_COPY };

// Mode/Function Transform State
struct ModeXForm {
    float bbMinX, bbMinY, bbMaxX, bbMaxY;
    bool  bbValid;
    float scaleX, scaleY;
    float centerOffX, centerOffY;
    int   replayRemaining;
    float replayOffY;
    int   autoFillCols;
    int   autoFillRow;
    int   autoFillCol;
    float autoFillOffX;
};