#include <stdio.h>

#include "ui_bars.h"
#include "ui_strings.h"

static float clamp_ratio(float ratio)
{
    if (ratio < 0.0f)
        return 0.0f;
    if (ratio > 1.0f)
        return 1.0f;
    return ratio;
}

static int rounded_fill(float ratio, int width)
{
    if (width <= 0)
        return 0;
    const float scaled = clamp_ratio(ratio) * (float)width;
    int filled = (int)(scaled + 0.5f);
    if (filled > width)
        filled = width;
    return filled;
}

UiColor color_for_ratio(float ratio)
{
    if (ratio >= 0.95f)
        return COL_GOOD;
    if (ratio >= 0.50f)
        return COL_WARN;
    return COL_BAD;
}

UiColor color_for_temp(float cur_c, float limit_c)
{
    if (limit_c <= 0.0f)
        return COL_NEUTRAL;
    if (cur_c >= limit_c)
        return COL_BAD;
    if (cur_c >= limit_c - 10.0f)
        return COL_WARN;
    return COL_GOOD;
}

void ui_bar_temp(float cur_c, float limit_c, int width)
{
    if (limit_c <= 0.0f) {
        ui_put_colored("Throttle Cutoff: N/A", COL_WARN);
        return;
    }

    const float ratio = clamp_ratio(cur_c / limit_c);
    const int filled = rounded_fill(ratio, width);
    const UiColor col = color_for_temp(cur_c, limit_c);

    ui_put_colored("Now   : ", COL_LABEL);
    char current[32];
    snprintf(current, sizeof(current), "%4.1f C  ", cur_c);
    ui_put_colored(current, COL_LABEL);
    ui_put_colored("[", COL_ACCENT);
    for (int i = 0; i < filled; i++)
        ui_put_colored("=", col);
    for (int i = filled; i < width; i++)
        ui_put_colored("-", COL_NEUTRAL);
    ui_put_colored("]", COL_ACCENT);
    ui_put_colored("   Throttle Cutoff: ", COL_LABEL);
    char limit[32];
    snprintf(limit, sizeof(limit), "%.1f C", limit_c);
    ui_put_colored(limit, COL_BAD);
}

void ui_bar_clock(unsigned now_mhz, unsigned target_mhz, int width)
{
    if (target_mhz == 0) {
        ui_put_colored("[auto]", COL_NEUTRAL);
        return;
    }

    const float ratio = clamp_ratio((float)now_mhz / (float)target_mhz);
    const int filled = rounded_fill(ratio, width);
    const UiColor col = color_for_ratio(ratio);
    ui_put_colored(" [", COL_ACCENT);
    for (int i = 0; i < filled; i++)
        ui_put_colored("=", col);
    for (int i = filled; i < width; i++)
        ui_put_colored("-", COL_NEUTRAL);
    ui_put_colored("]", COL_ACCENT);
    char percent[16];
    snprintf(percent, sizeof(percent), " %3d%%", (int)(ratio * 100.0f + 0.5f));
    ui_put_colored(percent, col);
}

void ui_append_boost_bar(char *out, unsigned size, float now_mhz, float stock_mhz, float max_mhz, int width)
{
    const float span = max_mhz > stock_mhz ? (max_mhz - stock_mhz) : 1.0f;
    const float ratio = clamp_ratio((now_mhz - stock_mhz) / span);
    const int filled = rounded_fill(ratio, width);
    const UiColor col = ratio <= 0.35f ? COL_GOOD : ratio <= 0.75f ? COL_WARN : COL_BAD;

    ui_append_colored(out, size, "[", COL_ACCENT);
    for (int i = 0; i < filled; i++)
        ui_append_colored(out, size, "=", col);
    for (int i = filled; i < width; i++)
        ui_append_colored(out, size, "-", COL_NEUTRAL);
    ui_append_colored(out, size, "]", COL_ACCENT);
    char pct[16];
    snprintf(pct, sizeof(pct), " %3d%%", (int)(ratio * 100.0f + 0.5f));
    ui_append_colored(out, size, pct, col);
}

void ui_compute_thermal_projection(float cur_c, float limit_c,
                                   float cpu_mhz, float gpu_mhz, float mem_mhz,
                                   float est_out[4])
{
    const float cpu_load = clamp_ratio((cpu_mhz - 1100.8f) / (1702.4f - 1100.8f));
    const float gpu_load = clamp_ratio((gpu_mhz -  561.0f) / (1389.75f - 561.0f));
    const float mem_load = clamp_ratio((mem_mhz - 2133.0f) / (3750.0f - 2133.0f));
    const float max_rise = 3.0f + (cpu_load * 6.5f) + (gpu_load * 12.0f) + (mem_load * 3.0f);
    static const float factors[4] = { 0.30f, 0.58f, 0.80f, 1.00f };
    const float cap = limit_c > 0.0f ? limit_c : 75.0f;
    for (int i = 0; i < 4; i++) {
        float v = cur_c + max_rise * factors[i];
        if (v < cur_c)
            v = cur_c;
        if (v > cap)
            v = cap;
        est_out[i] = v;
    }
}

void ui_append_thermal_ruler(char *out, unsigned size, float est_60m_c, float limit_c, int width)
{
    const float cap = limit_c > 0.0f ? limit_c : 75.0f;
    const float floor_c = 35.0f;
    const float span = cap > floor_c ? (cap - floor_c) : 40.0f;
    const int filled = rounded_fill((est_60m_c - floor_c) / span, width);

    ui_append_colored(out, size, "[", COL_ACCENT);
    for (int i = 0; i < width; i++) {
        if (i == 10 || i == 20 || i == 30) {
            ui_append_colored(out, size, "|", COL_ACCENT);
            continue;
        }
        if (i < filled) {
            const float col_temp = floor_c + span * ((float)(i + 1) / (float)width);
            const UiColor col = col_temp >= cap - 5.0f ? COL_BAD :
                                col_temp >= cap - 22.0f ? COL_WARN : COL_GOOD;
            ui_append_colored(out, size, "=", col);
        } else {
            ui_append_colored(out, size, "-", COL_NEUTRAL);
        }
    }
    char end_label[32];
    snprintf(end_label, sizeof(end_label), "| %.1fC THROTTLE]", cap);
    ui_append_colored(out, size, end_label, COL_BAD);
}
