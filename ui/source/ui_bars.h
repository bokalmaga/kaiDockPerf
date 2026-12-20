#pragma once

typedef enum {
    COL_DEFAULT = 0,
    COL_TITLE,
    COL_LABEL,
    COL_GOOD,
    COL_WARN,
    COL_BAD,
    COL_NEUTRAL,
    COL_ACCENT,
    COL_HIGHLIGHT
} UiColor;

UiColor color_for_ratio(float ratio);
UiColor color_for_temp(float cur_c, float limit_c);
void ui_bar_temp(float cur_c, float limit_c, int width);
void ui_bar_clock(unsigned now_mhz, unsigned target_mhz, int width);
