// types.h — Shared type definitions for the plotter firmware
#pragma once

// State machine states
enum State { IDLE, RUNNING, HOMING, DWELL, PLAYING_SD, PAUSED };
