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
        ui_put_colored(" Limit: N/A", COL_WARN);
        return;
    }

    const float ratio = clamp_ratio(cur_c / limit_c);
    const int filled = rounded_fill(ratio, width);
    const UiColor col = color_for_temp(cur_c, limit_c);
    const char *label = col == COL_GOOD ? "Safe" : col == COL_WARN ? "Warm" : "Too hot";

    ui_put_colored(" Temp : ", COL_LABEL);
    char current[32];
    snprintf(current, sizeof(current), "%4.1f C  ", cur_c);
    ui_put_colored(current, COL_LABEL);
    ui_put_colored("[", COL_ACCENT);
    for (int i = 0; i < filled; i++)
        ui_put_colored("=", col);
    for (int i = filled; i < width; i++)
        ui_put_colored("-", COL_NEUTRAL);
    ui_put_colored("]", COL_ACCENT);
    ui_put_colored(" Limit: ", COL_LABEL);
    char limit[32];
    snprintf(limit, sizeof(limit), "%.1f C  ", limit_c);
    ui_put_colored(limit, COL_LABEL);
    ui_put_colored(label, col);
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
