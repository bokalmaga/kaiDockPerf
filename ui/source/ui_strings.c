#include "ui_strings.h"
#include <stdio.h>
#include <string.h>

void ui_put_colored(const char *text, UiColor role)
{
    const char *code;
    switch (role) {
        case COL_TITLE: code = "\x1b[36m"; break;
        case COL_LABEL: code = "\x1b[37m"; break;
        case COL_GOOD: code = "\x1b[32m"; break;
        case COL_WARN: code = "\x1b[33m"; break;
        case COL_BAD: code = "\x1b[31m"; break;
        case COL_NEUTRAL: code = "\x1b[90m"; break;
        case COL_ACCENT: code = "\x1b[94m"; break;
        case COL_HIGHLIGHT: code = "\x1b[7m"; break;
        default: code = "\x1b[0m"; break;
    }
    printf("%s%s\x1b[37m", code, text);
}

void ui_append_colored(char *out, unsigned size, const char *text, UiColor role)
{
    char *code;
    switch (role) {
        case COL_TITLE: code = "\x1b[36m"; break;
        case COL_LABEL: code = "\x1b[37m"; break;
        case COL_GOOD: code = "\x1b[32m"; break;
        case COL_WARN: code = "\x1b[33m"; break;
        case COL_BAD: code = "\x1b[31m"; break;
        case COL_NEUTRAL: code = "\x1b[90m"; break;
        case COL_ACCENT: code = "\x1b[94m"; break;
        case COL_HIGHLIGHT: code = "\x1b[7m"; break;
        default: code = "\x1b[0m"; break;
    }
    unsigned used = (unsigned)strlen(out);
    if (used < size)
        snprintf(out + used, size - used, "%s%s\x1b[37m", code, text);
}

const char *ui_str(UiStr id)
{
    switch (id) {
        case S_APP_TITLE: return "DockPerf";
        case S_SCREEN_HOME: return "Home";
        case S_SCREEN_STATUS: return "Status";
        case S_SCREEN_GAMES: return "Games";
        case S_SCREEN_SETTINGS: return "Settings";
        case S_SCREEN_SUPPORT: return "Game support";
        case S_SCREEN_LOG: return "Activity log";
        case S_STATUS_CONNECTED: return "Status: connected";
        case S_STATUS_DISCONNECTED: return "Status: not connected";
        case S_BOOST_BADGE_ON: return "Boost ON";
        case S_BOOST_BADGE_OFF: return "Boost OFF";
        case S_UI_MODE_BANNER: return "Boost paused (menu is open)";
        case S_SECTION_SYSTEM: return "System";
        case S_SECTION_GAME: return "Game";
        case S_SECTION_CLOCKS: return "Clocks";
        case S_POWER_PLUGGED: return "Power: Plugged in";
        case S_POWER_BATTERY: return "Power: On battery";
        case S_TEMP_LABEL: return "Temp";
        case S_TEMP_SAFE: return "Safe";
        case S_TEMP_WARM: return "Warm";
        case S_TEMP_TOO_HOT: return "Too hot";
        case S_BOOST_LABEL: return "Boost";
        case S_BOOST_ON: return "ON";
        case S_BOOST_PAUSED: return "Paused (menu is open)";
        case S_BOOST_FAILED: return "Failed (system reset)";
        case S_SUPPORT_LABEL: return "Game support";
        case S_SUPPORT_ACTIVE: return "Active";
        case S_SUPPORT_INACTIVE: return "Inactive";
        case S_SUPPORT_NOT_ACTIVE: return "Not active (menu took over)";
        case S_GAME_TITLE: return "Title";
        case S_GAME_PROGRAM_ID: return "Program ID";
        case S_GAME_BUILD_ID: return "Build ID";
        case S_GAME_PRESET: return "Preset";
        case S_GAME_SEES: return "Game sees";
        case S_GAME_PRESET_DEFAULT: return "Default";
        case S_GAME_PRESET_DOCKED: return "Docked";
        case S_GAME_SEES_DOCKED: return "Docked, Boosted";
        case S_GAME_SEES_RESET: return "Handheld (system reset)";
        case S_COL_DOMAIN: return "Domain";
        case S_COL_NOW: return "Now";
        case S_COL_TARGET: return "Target";
        case S_COL_RESULT: return "Result";
        case S_CLOCK_NORMAL: return "Normal";
        case S_CLOCK_ON: return "ON";
        case S_CLOCK_PAUSED: return "Paused";
        case S_CLOCK_RESET: return "Reset by system";
        case S_SETTINGS_WARN: return "Boost is experimental - watch the temperature.";
        case S_SETTINGS_COL_SETTING: return "Setting";
        case S_SETTINGS_COL_VALUE: return "Value";
        case S_SETTINGS_COL_DESC: return "Description";
        case S_SETTING_MODE: return "Mode";
        case S_SETTING_NOTIFY: return "Notifications";
        case S_SETTING_CPU: return "CPU";
        case S_SETTING_GPU: return "GPU";
        case S_SETTING_RAM: return "RAM";
        case S_SETTING_ACTIVITY_LOG: return "Activity log";
        case S_SETTING_SAVE: return "Save changes";
        case S_SETTING_SAVE_HINT: return "Saved to dockperf.ini";
        case S_VALUE_ON: return "on";
        case S_VALUE_OFF: return "off";
        case S_VALUE_SYSTEM: return "system";
        case S_DESC_MODE: return "Report Docked while plugged in";
        case S_DESC_NOTIFY: return "Show on-screen toast when applied";
        case S_DESC_CPU: return "System CPU scaling (safe)";
        case S_DESC_GPU: return "Target GPU clock when held";
        case S_DESC_RAM: return "Target RAM clock when held";
        case S_DESC_ACTIVITY_LOG: return "Write activity log to SD card";
        case S_GAMES_TOTAL_FMT: return "%d games - %d enabled, %d off";
        case S_GAMES_PAGE_FMT: return "Page %d / %d";
        case S_GAMES_ALLOWED: return "On";
        case S_GAMES_BLOCKED: return "Off";
        case S_GAMES_BUILD_ONE: return "(+1 build)";
        case S_GAMES_BUILD_MANY: return "(+%d builds)";
        case S_SUPPORT_SECTION_STATUS: return "Game support";
        case S_SUPPORT_SECTION_ACTIONS: return "Setup";
        case S_SUPPORT_SECTION_APPROVED: return "Approved games";
        case S_SUPPORT_INSTALLED: return "INSTALLED (Active)";
        case S_SUPPORT_SAVED: return "SAVED (Restorable)";
        case S_SUPPORT_ACCESS_OFF: return "OFF (Approved games only)";
        case S_SUPPORT_ACCESS_ON: return "ON (All games)";
        case S_ACTION_ENABLE: return "Enable game support";
        case S_ACTION_UNDO: return "Undo (restore original)";
        case S_APPROVED_ROW: return "%s  [%s]";
        case S_APPROVED_YES: return "+ On";
        case S_APPROVED_NO: return "- Off";
        case S_SUPPORT_REBOOT_NOTE: return "Changes apply after reboot and kaiHEN start";
        case S_LOG_ON: return "Activity log: ON";
        case S_LOG_OFF: return "Activity log: OFF";
        case S_LOG_CLEAR: return "Clear log";
        case S_LOG_ROW_FMT: return "Row %d / %d";
        case S_LOG_REFRESH: return "Reload";
        case S_KEY_NAV: return "Up/Down move";
        case S_KEY_OPEN: return "A open";
        case S_KEY_EDIT: return "A edit";
        case S_KEY_SELECT: return "A select";
        case S_KEY_TOGGLE: return "A toggle";
        case S_KEY_CHANGE: return "Left/Right change";
        case S_KEY_BACK: return "B back";
        case S_KEY_EXIT: return "+ exit";
        case S_KEY_RELOAD: return "X reload";
        case S_KEY_CLEAR: return "X clear";
        default: return "?";
    }
}
