#include "hold.h"

#include <inttypes.h>
#include <string.h>

const char *const clock_names[ClockCount] = { "cpu", "gpu", "mem" };

bool supported_rate(const RateTable *rates, uint32_t hz)
{
    if (!rates->valid || rates->result)
        return false;
    // A range provides bounds, not proof that an intermediate rate is selectable.
    if (rates->type == RatesRange)
        return rates->count >= 2 && hz >= rates->hz[0] && hz <= rates->hz[1];
    if (rates->type == RatesDiscrete) {
        for (int32_t i = 0; i < rates->count && i < MaxRates; i++) {
            if (rates->hz[i] == hz)
                return true;
        }
    }
    return false;
}

bool hold_active(const HoldState *hold)
{
    for (int i = 0; i < ClockCount; i++) {
        if (hold->clock[i].applied_hz)
            return true;
    }
    return false;
}

// Writes hz and records what the clock then reads. A refused write changes nothing this plugin
// owns; an accepted one is tracked at its readback, so it is put back even if it differs.
static bool apply_clock(FILE *log, const ClockIo *io, int clock, ClockOverride *override, uint32_t hz,
                        const char *what)
{
    uint32_t observed = 0;
    const uint32_t rc = io->set(io->context, clock, hz);
    const uint32_t verify_rc = io->get(io->context, clock, &observed);
    const char *name = clock_names[clock];
    fprintf(log, " %s_%s_rc=0x%08" PRIx32 " %s_%s_verify_rc=0x%08" PRIx32 " %s_%s_requested_hz=%" PRIu32,
            name, what, rc, name, what, verify_rc, name, what, hz);
    if (!verify_rc)
        fprintf(log, " %s_%s_observed_hz=%" PRIu32, name, what, observed);
    if (clock == ClockGpu)
        fputs(" apm_mode=BOOST", log);
    if (rc)
        return false;
    if (verify_rc)
        override->applied_hz = hz;
    else
        override->applied_hz = observed != override->base_hz ? observed : 0;
    return !verify_rc && observed == hz;
}

// Puts back the rate read before the hold if the clock still reads ours. Any other reading means
// the system has set its own rate, which it keeps. False means retry later.
static bool restore_clock(FILE *log, const ClockIo *io, int clock, ClockOverride *override)
{
    if (!override->applied_hz)
        return true;
    const char *name = clock_names[clock];
    uint32_t current = 0;
    uint32_t rc = io->get(io->context, clock, &current);
    if (rc) {
        fprintf(log, " %s_restore_read_rc=0x%08" PRIx32, name, rc);
        return false;
    }
    if (current != override->applied_hz) {
        fprintf(log, " %s_restore=system_owned %s_restore_observed_hz=%" PRIu32, name, name, current);
        override->applied_hz = 0;
        return true;
    }
    rc = io->set(io->context, clock, override->base_hz);
    const uint32_t verify_rc = io->get(io->context, clock, &current);
    fprintf(log, " %s_restore_rc=0x%08" PRIx32 " %s_restore_verify_rc=0x%08" PRIx32
            " %s_restore_target_hz=%" PRIu32, name, rc, name, verify_rc, name, override->base_hz);
    if (!verify_rc)
        fprintf(log, " %s_restore_observed_hz=%" PRIu32, name, current);
    if (rc || verify_rc || current != override->base_hz)
        return false;
    override->applied_hz = 0;
    fprintf(log, " %s_restore=done", name);
    return true;
}

// Docked rates equal the hold's, so a restore would read "ours" and write the handheld rates over
// the dock's. Docked, the system owns the clocks.
static void forget_all(FILE *log, HoldState *hold)
{
    for (int i = 0; i < ClockCount; i++) {
        if (hold->clock[i].applied_hz)
            fprintf(log, " %s_restore=docked_system_owned", clock_names[i]);
        hold->clock[i].applied_hz = 0;
    }
}

bool hold_release(FILE *log, const ClockIo *io, HoldState *hold, bool docked, const char *reason)
{
    fprintf(log, " hold_event=release_%s", reason);
    if (docked) {
        forget_all(log, hold);
    } else {
        bool ok = true;
        // Memory first, as before: the GPU at a high rate with slow memory was never observed.
        static const int order[] = { ClockMem, ClockGpu, ClockCpu };
        for (int i = 0; i < ClockCount; i++)
            ok = restore_clock(log, io, order[i], &hold->clock[order[i]]) && ok;
        if (!ok) {
            fputs(" hold_event=restore_failed", log);
            return false;
        }
    }
    hold->holding = false;
    hold->stable = false;
    return true;
}

// While holding, put a clock back when the system has returned it to the rate it had before the
// hold (HOME Menu, sleep and the like). Another reading, such as a boost, is the system's choice.
static bool keep_clock(FILE *log, const ClockIo *io, int clock, ClockOverride *override, uint32_t now_hz,
                       uint32_t *reapplied, bool force_gpu_lock, uint32_t retry_ms,
                       uint32_t max_retries, uint64_t elapsed_ms, const ApmIo *apm_io,
                       HoldState *hold, int32_t temp_mc)
{
    if (!override->want_hz || now_hz == override->want_hz)
        return true;
    if (now_hz != override->base_hz && !(force_gpu_lock && clock == ClockGpu)) {
        fprintf(log, " %s_system_hz=%" PRIu32, clock_names[clock], now_hz);
        return true;
    }
    if (force_gpu_lock && clock == ClockGpu) {
        if (!override->retry_count) {
            override->retry_at_ms = elapsed_ms;
        } else if (elapsed_ms < override->retry_at_ms) {
            return true;
        }
        if (override->retry_count >= max_retries) {
            fprintf(log, " [WARN] GPU overridden by system gpu_system_hz=%" PRIu32
                    " gpu_max_retries=%" PRIu32, now_hz, max_retries);
            fprintf(log, " [WARN] Boost could not be held; falling back to handheld"
                    " apm_mode_after=%s apm_boost_rc_last=0x%08x gpu_system_hz=%" PRIu32
                    " temp_c=%d reason=clkrst_failed",
                    apm_mode_name(hold->apm_mode_after), (unsigned)hold->apm_boost_rc_last,
                    now_hz, temp_mc == INT32_MIN ? 0 : temp_mc / 1000);
            return false;
        }
        override->retry_count++;
        override->retry_at_ms = elapsed_ms + retry_ms;
        fprintf(log, " [WARN] GPU overridden by system gpu_system_hz=%" PRIu32 " gpu_retry=%" PRIu32,
                now_hz, override->retry_count);
        ApmBoostResult abr = apm_enter_boost(apm_io);
        fprintf(log, " apm_mode_before=%s apm_mode_after=%s apm_boost_rc_retry=0x%08x",
                apm_mode_name(abr.mode_before), apm_mode_name(abr.mode_after),
                (unsigned)abr.set_rc);
        hold->apm_mode_after = abr.mode_after;
        hold->apm_boost_rc_last = abr.set_rc;
        if (!abr.is_boost) {
            fputs(" [WARN] Boost refused on retry; stopping reapply", log);
            fprintf(log, " [WARN] Boost could not be held; falling back to handheld"
                    " apm_mode_after=%s apm_boost_rc_last=0x%08x gpu_system_hz=%" PRIu32
                    " temp_c=%d reason=apm_set_failed",
                    apm_mode_name(abr.mode_after), (unsigned)abr.set_rc, now_hz,
                    temp_mc == INT32_MIN ? 0 : temp_mc / 1000);
            return false;
        }
        (*reapplied)++;
        const bool ok = apply_clock(log, io, clock, override, override->want_hz, "reapply");
        if (!ok) {
            fprintf(log, " [WARN] Boost could not be held; falling back to handheld"
                    " apm_mode_after=%s apm_boost_rc_last=0x%08x gpu_system_hz=%" PRIu32
                    " temp_c=%d reason=clkrst_failed",
                    apm_mode_name(abr.mode_after), (unsigned)abr.set_rc, now_hz,
                    temp_mc == INT32_MIN ? 0 : temp_mc / 1000);
            return false;
        }
        return true;
    }
    (*reapplied)++;
    return apply_clock(log, io, clock, override, override->want_hz, "reapply");
}

static bool targets_changed(const HoldState *hold, const uint32_t *target)
{
    for (int i = 0; i < ClockCount; i++) {
        if (hold->clock[i].target_hz != target[i])
            return true;
    }
    return false;
}

static void start_hold(FILE *log, const ClockIo *io, const ApmIo *apm_io, const RateTable rates[ClockCount], HoldState *hold,
                       const HoldInput *input)
{
    // Decide every clock before writing any, so a bad request writes nothing.
    uint32_t want[ClockCount] = { 0 };
    for (int i = 0; i < ClockCount; i++) {
        const uint32_t target = input->target[i];
        if (!target)
            continue;
        if (!input->now[i] || !supported_rate(&rates[i], target)) {
            fprintf(log, " hold_event=invalid_request %s_target_hz=%" PRIu32, clock_names[i], target);
            hold->failed = true;
            return;
        }
        if (target <= input->now[i]) {
            fprintf(log, " %s_skip=at_or_above_target", clock_names[i]);
            continue;
        }
        want[i] = target;
    }
    fputs(" hold_event=start", log);
    ApmBoostResult ab = apm_enter_boost(apm_io);
    hold->apm_mode_after = ab.mode_after;
    hold->apm_boost_rc_last = ab.set_rc;
    fprintf(log, " apm_mode_before=%s apm_mode_after=%s apm_boost_rc=0x%08x apm_boost_ok=%d",
            apm_mode_name(ab.mode_before), apm_mode_name(ab.mode_after),
            (unsigned)ab.set_rc, ab.is_boost ? 1 : 0);
    if (!ab.is_boost) {
        fputs(" [WARN] APM boost not entered; skipping clock apply\n", log);
        hold->failed = true;
        hold->held = true;
        hold->holding = false;
        return;
    }
    hold->held = true;
    for (int i = 0; i < ClockCount; i++)
        hold->clock[i] = (ClockOverride){
            .target_hz = input->target[i], .want_hz = want[i], .base_hz = input->now[i],
        };
    hold->holding = true;
    for (int i = 0; i < ClockCount; i++) {
        if (want[i] && !apply_clock(log, io, i, &hold->clock[i], want[i], "apply")) {
            hold->failed = true;
            hold_release(log, io, hold, input->docked, "apply_failed");
            return;
        }
    }
}

bool hold_run(FILE *log, const ClockIo *io, const ApmIo *apm_io, const RateTable rates[ClockCount], HoldState *hold,
              const HoldInput *input)
{
    bool event = false;
    if (input->soc_mc != INT32_MIN && input->soc_mc > input->limit_mc + 5000) {
        if (++hold->cutoff_samples >= 3 && !hold->hot) {
            hold->hot = true;
            fputs(" hold_event=hot safety_cutoff=temp_limit_plus_5", log);
            event = true;
        }
    } else {
        hold->cutoff_samples = 0;
    }
    if (input->pid && input->pid != hold->pid) {
        if (hold_active(hold) && !hold_release(log, io, hold, input->docked, "new_launch"))
            return true;
        if (hold->pid) {
            fputs(" hold_event=new_launch", log);
            event = true;
        }
        *hold = (HoldState){ .pid = input->pid, .hot = hold->hot };
    }
    if (input->soc_mc != INT32_MIN && !hold->hot && input->soc_mc >= input->limit_mc) {
        hold->hot = true;
        fputs(" hold_event=hot", log);
        event = true;
    } else if (input->soc_mc != INT32_MIN && hold->hot && input->soc_mc < input->resume_mc) {
        hold->hot = false;
        fputs(" hold_event=cooled", log);
        event = true;
    }

    if (hold->holding) {
        const char *reason = input->docked ? "docked" : !input->eligible ? "ineligible" :
                             hold->hot ? "hot" : hold->failed ? "failed" :
                             targets_changed(hold, input->target) ? "config_changed" : NULL;
        if (reason) {
            hold_release(log, io, hold, input->docked, reason);
            event = true;
        } else {
            const uint32_t before = hold->reapplied;
            bool ok = true;
            for (int i = 0; i < ClockCount && ok; i++)
                ok = keep_clock(log, io, i, &hold->clock[i], input->now[i], &hold->reapplied,
                                input->force_gpu_lock, input->gpu_lock_retry_ms,
                                    input->gpu_lock_max_retries, input->elapsed_ms, apm_io,
                                    hold, input->soc_mc);
            for (int i = 0; i < ClockCount; i++) {
                if (hold->clock[i].want_hz && input->now[i] != hold->clock[i].want_hz)
                    event = true;
            }
            if (hold->reapplied != before)
                event = true;
            if (!ok) {
                hold->failed = true;
                hold_release(log, io, hold, input->docked, "reapply_failed");
            }
        }
    } else if (!hold->failed && input->eligible && !hold->hot && input->now[ClockGpu] == HANDHELD_GPU_HZ) {
        if (!hold->stable) {
            hold->stable = true;
            hold->stable_since_ms = input->elapsed_ms;
        }
        const uint64_t wait_ms = hold->held ? 0 : HOLD_STABLE_MS;
        if (input->elapsed_ms - hold->stable_since_ms >= wait_ms) {
            event = true;
            start_hold(log, io, apm_io, rates, hold, input);
        }
    } else {
        hold->stable = false;
    }
    fprintf(log, " hold=%d hold_hot=%d hold_failed=%d hold_reapplied=%" PRIu32, hold->holding, hold->hot,
            hold->failed, hold->reapplied);
    return event;
}
