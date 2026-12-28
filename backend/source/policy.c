#include "policy.h"

void policy_report(ReportState *state, const ReportInput *input, uint8_t *op, uint8_t *perf)
{
    *op = *perf = DOCKPERF_REPORT_PASSTHROUGH;
    if (!input->enabled) {
        state->docked_report = false;
        return;
    }
    switch (input->test->force) {
        case ForceDocked:
            *op = DOCKPERF_OP_CONSOLE;
            *perf = DOCKPERF_PERF_BOOST;
            break;
        case ForceHandheld:
            *op = DOCKPERF_OP_HANDHELD;
            *perf = DOCKPERF_PERF_NORMAL;
            break;
        default:
            switch (input->profile->mode) {
                case DockPerfMode_Handheld:
                    state->docked_report = false;
                    *op = DOCKPERF_OP_HANDHELD;
                    *perf = DOCKPERF_PERF_NORMAL;
                    break;
                case DockPerfMode_Docked:
                case DockPerfMode_HandheldPlus:
                    if (!input->real_known || input->real_docked || !input->plugged || input->hot ||
                        input->failed)
                        state->docked_report = false;
                    else if (input->registering || input->holding)
                        state->docked_report = true;
                    if (state->docked_report) {
                        *op = input->profile->mode == DockPerfMode_HandheldPlus
                                  ? DOCKPERF_OP_HANDHELD
                                  : DOCKPERF_OP_CONSOLE;
                        *perf = DOCKPERF_PERF_BOOST;
                    }
                    break;
                default:
                    state->docked_report = false;
                    break;
            }
            break;
    }
    if (!input->test->spoof_op)
        *op = DOCKPERF_REPORT_PASSTHROUGH;
    if (!input->test->spoof_perf)
        *perf = DOCKPERF_REPORT_PASSTHROUGH;
}

bool policy_powered(bool plugged, uint8_t floor_pct, bool charge_known, uint32_t charge_pct,
                    bool temp_known, bool *battery_ok)
{
    if (plugged)
        return true;
    if (!floor_pct || !charge_known || !temp_known || charge_pct < floor_pct)
        *battery_ok = false;
    else if (charge_pct >= floor_pct + 3u)
        *battery_ok = true;
    return *battery_ok;
}

void policy_focus_event(FocusTrack *track, bool is_game, bool is_overlay, uint8_t kind)
{
    if (is_game) {
        if (kind == 2) {
            track->away = false;
            track->entered = true;
        } else if (kind != 0) {
            track->away = true;
        }
    } else if (!is_overlay && kind == 2 && track->entered) {
        track->away = true;
    }
}

bool policy_focus_answer(bool by_events, uint32_t game_focus)
{
    return game_focus ? game_focus == 1 : by_events;
}

bool policy_hold_eligible(bool enabled, const DockPerfProfile *profile, bool focus, bool plugged,
                          bool real_known, bool real_docked)
{
    const bool boost_mode = profile->mode == DockPerfMode_Docked ||
                            profile->mode == DockPerfMode_HandheldPlus;
    return enabled && boost_mode && focus && plugged && real_known && !real_docked;
}
