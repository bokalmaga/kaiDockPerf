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
void ui_append_boost_bar(char *out, unsigned size, float now_mhz, float stock_mhz, float max_mhz, int width);
void ui_compute_thermal_projection(float cur_c, float limit_c,
                                   float cpu_mhz, float gpu_mhz, float mem_mhz,
                                   float est_out[4]);
void ui_append_thermal_ruler(char *out, unsigned size, float est_60m_c, float limit_c, int width);
