// What DockPerf tells a game about its mode, and when it holds clocks.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <dockperf/protocol.h>
#include "config.h"

typedef struct {
    bool docked_report; // this launch is being told it is docked
} ReportState;

typedef struct {
    bool enabled;
    const DockPerfProfile *profile;
    const TestConfig *test;
    bool plugged;     // a charger with enough power
    bool real_known;  // APM answered
    bool real_docked; // APM reads Boost: the console is in the dock
    bool hot;
    bool failed;      // the hold failed this launch
    bool holding;
    bool registering; // the module is asking at launch, before the game reads its mode
} ReportInput;

// Docked profile, real handheld: report docked from launch when plugged in (games often read the
// mode once at startup), or once the hold has raised the clocks; stop on unplug, heat or failure.
void policy_report(ReportState *state, const ReportInput *input, uint8_t *op, uint8_t *perf);
// Whether there is power enough to boost: the charger, or with battery boost on, a known charge
// at or above the floor and a readable temperature. *battery_ok carries the 3% restart margin.
bool policy_powered(bool plugged, uint8_t floor_pct, bool charge_known, uint32_t charge_pct,
                    bool temp_known, bool *battery_ok);

// Whether the running game is in front, from the play events recorded since it was first seen.
// The record is often late, so the game is in front until an event says it is not.
typedef struct {
    bool away;    // an event said the game left the front
    bool entered; // the game's own "in focus" event has been seen
} FocusTrack;

// One applet event, oldest first. kind is pdm's event type: 0 launch, 1/5/6 exit, 2 in focus,
// 3/4 out of focus. Another applet counts only after the game's own "in focus": events from
// before the launch (HOME Menu) can be recorded late.
void policy_focus_event(FocusTrack *track, bool is_game, bool is_overlay, uint8_t kind);

// The running game's own answer (1 in focus) wins over the play events; 0 means no answer.
bool policy_focus_answer(bool by_events, uint32_t game_focus);

bool policy_hold_eligible(bool enabled, const DockPerfProfile *profile, bool focus, bool plugged,
                          bool real_known, bool real_docked);
