// Drawing: one draw_* function for each screen.
#include "app.h"

static void draw_menu(void)
{
    header(ui_str(S_SCREEN_HOME));
    static const char *const items[] = { "Status", "Games", "Default settings",
                                         "Game support", "Activity log" };
    for (int i = 0; i < 5; i++) {
        fixed_row(app.menu_row == i, items[i]);
    }
    printf("\n");
    wrapped_text("Changes apply when a game starts. Close the game before opening this app.", "  ", 2);
    if (app.client.state == ClientOffline)
        wrapped_text("The settings service did not answer. Changes save directly to the settings file.",
                     "  ", 2);
    if (!app.kaihen_ini_readable)
        wrapped_text("Warning: kaihen.ini could not be read. Module whitelist changes are disabled.",
                     "  ", 2);
    char menu_footer[128];
    snprintf(menu_footer, sizeof(menu_footer), "%s   %s", ui_str(S_KEY_NAV), ui_str(S_KEY_OPEN));
    footer(menu_footer);
}

static void draw_status(void)
{
    header(ui_str(S_SCREEN_STATUS));
    if (app.client.state != ClientOnline) {
        wrapped_text("Live status is unavailable while the settings service is offline.", "  ", 2);
        if (app.client.state == ClientMismatch)
            wrapped_text("The app and service are incompatible. Update both together.", "  ", 2);
        footer("B back");
        return;
    }
    DockPerfStatus s;
    DockPerfLogInfo log;
    const bool ok = client_status(&app.client, &s);
    client_log_info(&app.client, &log);
    if (!ok) {
        fixed_row(false, "Could not read the current status. Return and try again.");
        footer("B back");
        return;
    }
    char game_label[GAME_NAME_SIZE] = "No game";
    const int pill_game = find_game(s.build_id);
    if (pill_game >= 0)
        games_label(&app.games[pill_game], game_label, sizeof(game_label));
    char pill[512];
    pill[0] = '\0';
    ui_append_colored(pill, sizeof(pill), "  Boost: ", COL_LABEL);
    ui_append_colored(pill, sizeof(pill),
                      s.flags & DockPerfStatus_Holding ? "ON" : "Paused",
                      s.flags & DockPerfStatus_Holding ? COL_GOOD : COL_WARN);
    ui_append_colored(pill, sizeof(pill), "      Temp: ", COL_LABEL);
    char temp_text[64];
    snprintf(temp_text, sizeof(temp_text), "%d C ",
             s.soc_mc == INT32_MIN ? 0 : s.soc_mc / 1000);
    ui_append_colored(pill, sizeof(pill), temp_text, COL_LABEL);
    const char *temp_state = s.soc_mc == INT32_MIN ? "Unknown" :
                             s.soc_mc / 1000 >= s.soc_limit_mc / 1000 ? "Too hot" :
                             s.soc_mc / 1000 >= s.soc_limit_mc / 1000 - 10 ? "Warm" : "Safe";
    UiColor temp_role = s.soc_mc == INT32_MIN ? COL_LABEL :
                        s.soc_mc / 1000 >= s.soc_limit_mc / 1000 ? COL_BAD :
                        s.soc_mc / 1000 >= s.soc_limit_mc / 1000 - 10 ? COL_WARN : COL_GOOD;
    ui_append_colored(pill, sizeof(pill), temp_state, temp_role);
    ui_append_colored(pill, sizeof(pill), "      Game: ", COL_LABEL);
    ui_append_colored(pill, sizeof(pill), game_label, COL_TITLE);
    fixed_row(false, pill);

    fixed_row(false, "");
    section_row("// SYSTEM & SPOOFING");

    kv_row("Power",
           s.flags & DockPerfStatus_Plugged ? "Plugged in" : "On battery",
           s.flags & DockPerfStatus_Plugged ? COL_GOOD : COL_WARN);

    if (s.soc_mc != INT32_MIN) {
        char t_buf[64];
        snprintf(t_buf, sizeof(t_buf), "%.1f C / %.1f C limit (%s)",
                 s.soc_mc / 1000.0f, s.soc_limit_mc / 1000.0f, temp_state);
        kv_row("Temperature", t_buf, temp_role);
    } else {
        kv_row("Temperature", "Unknown", COL_LABEL);
    }

    kv_row("Boost",
           s.flags & DockPerfStatus_Holding ? "ON" : "Paused",
           s.flags & DockPerfStatus_Holding ? COL_GOOD : COL_WARN);

        const bool hold_active = (s.flags & DockPerfStatus_Holding) != 0;
    kv_row("Docked mode spoof",
           (s.flags & DockPerfStatus_Module) ? "Active" :
           hold_active ? "Off (enable in Game support)" : "Paused (menu open)",
           (s.flags & DockPerfStatus_Module) ? COL_GOOD : COL_BAD);

    fixed_row(false, "");
        section_row("// FOREGROUND GAME");


    char id[33], pid[24], cpu[24], gpu[24], mem[24];
    short_id(s.build_id, DOCKPERF_BUILD_ID_SIZE, id, sizeof(id));
    snprintf(pid, sizeof(pid), "%016llX", (unsigned long long)s.program_id);
    const int game = find_game(s.build_id);
    char label[GAME_NAME_SIZE] = "Name unavailable";
    if (game >= 0)
        games_label(&app.games[game], label, sizeof(label));

    kv_row("Title", label, COL_TITLE);
    kv_row("Program ID", pid, COL_LABEL);
    kv_row("Build ID", id, COL_LABEL);
    kv_row("Preset",
           s.mode == DockPerfMode_Docked ? "Default -> Docked" :
           s.mode == DockPerfMode_HandheldPlus ? "Default -> Handheld+" :
           s.mode == DockPerfMode_System ? "Default -> system" : "Default -> Handheld",
           s.mode == DockPerfMode_System ? COL_WARN : COL_LABEL);
    kv_row("Game sees",
           !hold_active ? "Handheld (system reset)" :
           s.mode == DockPerfMode_HandheldPlus ? "Handheld, Boosted" : "Docked, Boosted",
           hold_active ? COL_GOOD : COL_BAD);

    fixed_row(false, "");
        section_row("// CLOCKS");

    clock_actual(s.cpu_hz, hold_active, cpu, sizeof(cpu));
    clock_actual(s.gpu_hz, hold_active, gpu, sizeof(gpu));
    clock_actual(s.mem_hz, hold_active, mem, sizeof(mem));
    DockPerfProfile requested;
    requested_clocks(&s, &requested);
    char cpu_req[24], gpu_req[24], mem_req[24];
    rates_format(requested.cpu_hz, cpu_req, sizeof(cpu_req));
    rates_format(requested.gpu_hz, gpu_req, sizeof(gpu_req));
    rates_format(requested.mem_hz, mem_req, sizeof(mem_req));

        section_row("  Domain             Now                   Target                Result");

    const struct { const char *domain; const char *now; const char *target; unsigned now_hz; unsigned target_hz; } clock_rows[] = {
        { "CPU", cpu, cpu_req, s.cpu_hz, requested.cpu_hz },
        { "GPU", gpu, gpu_req, s.gpu_hz, requested.gpu_hz },
        { "Memory", mem, mem_req, s.mem_hz, requested.mem_hz },
    };
    for (unsigned i = 0; i < 3; i++) {
        const char *result = i == 0 ? (hold_active ? "ON" : "Normal") :
                             clock_status(hold_active, clock_rows[i].now_hz, clock_rows[i].target_hz);
        const bool is_locked = strcmp(result, "ON") == 0 || strcmp(result, ui_str(S_CLOCK_ON)) == 0;
        UiColor now_role = is_locked ? COL_GOOD :
                           strcmp(result, "Paused") == 0 ? COL_WARN :
                           strcmp(result, "Reset by system") == 0 ? COL_BAD : COL_LABEL;
        char c_row[256], col1[32], col2[32], col3[32];
        c_row[0] = '\0';
        snprintf(col1, sizeof(col1), "  %-19s", clock_rows[i].domain);
        snprintf(col2, sizeof(col2), "%-22s", clock_rows[i].now);
        snprintf(col3, sizeof(col3), "%-22s", clock_rows[i].target);
        ui_append_colored(c_row, sizeof(c_row), col1, COL_LABEL);
        ui_append_colored(c_row, sizeof(c_row), col2, now_role);
        ui_append_colored(c_row, sizeof(c_row), col3, COL_LABEL);
        ui_append_colored(c_row, sizeof(c_row), result, now_role);
        fixed_row(false, c_row);
    }

    fixed_row(false, "");
        char msg[256];
    msg[0] = '\0';
    ui_append_colored(msg, sizeof(msg),
                      hold_active ? "  [ BOOST ACTIVE ] Custom clocks are applied and locked." :
                                    "  [ BOOST PAUSED ] Menu is open - boost resumes when you return.",
                      hold_active ? COL_GOOD : COL_WARN);
    fixed_row(false, msg);
    if (s.flags & DockPerfStatus_Hot) {
        msg[0] = '\0';
        ui_append_colored(msg, sizeof(msg),
                          "  [ ! ] Temperature safety cutoff active. Clocks released.", COL_WARN);
        fixed_row(false, msg);
    }

    fixed_row(false, "");
    fixed_rowf(false, "  %s; %u lines lost",
               log.enabled ? ui_str(S_LOG_ON) : ui_str(S_LOG_OFF), (unsigned)log.lost);
    footer("B back   (status refreshes every second)");
}

static void draw_games(void)

{
    header(ui_str(S_SCREEN_GAMES));
    if (!app.game_count) {
        wrapped_text("No games yet. A game appears here after its first launch.", "  ", 2);
        footer("B back");
        return;
    }
    GameEntry grouped[GAMES_MAX];
    int grouped_count = game_groups(grouped);
    const int rows_for_groups = screen_rows - 3 - 2 - 1;
    const int visible = rows_for_groups / 4 > 0 ? rows_for_groups / 4 : 1;
    if (app.game_row < app.game_top)
        app.game_top = app.game_row;
    if (app.game_row >= app.game_top + visible)
                app.game_top = app.game_row - visible + 1;
    for (int i = app.game_top; i < grouped_count && i < app.game_top + visible; i++) {
        const GameEntry *entry = &grouped[i];
        char label[256];
        if (entry->extra_builds) {
            if (entry->extra_builds == 1)
                snprintf(label, sizeof(label), "%s %s", entry->title, ui_str(S_GAMES_BUILD_ONE));
            else
                snprintf(label, sizeof(label), "%s (+%d builds)", entry->title, entry->extra_builds);
        } else
            snprintf(label, sizeof(label), "%s", entry->title);
        char title_row[256];
        title_row[0] = '\0';
        ui_append_colored(title_row, sizeof(title_row), label,
                          app.game_row == i ? COL_HIGHLIGHT : COL_LABEL);
        fixed_row(false, title_row);
        if (app.game_row == i) {
            fixed_rowf(false, "  Program ID : %016llX", (unsigned long long)entry->program_id);
            char id[33];
            hex(entry->build_id, DOCKPERF_BUILD_ID_SIZE, id);
            id[32] = '\0';
            fixed_rowf(false, "  Build ID   : %s", id);
        } else {
            fixed_rowf(false, "  Program ID : %04llX...%04llX",
                       (unsigned long long)(entry->program_id >> 48),
                       (unsigned long long)(entry->program_id & 0xffff));
            char id[33];
            short_id(entry->build_id, DOCKPERF_BUILD_ID_SIZE, id, sizeof(id));
            fixed_rowf(false, "  Build ID   : %s", id);
        }
        const char *module = entry->module_allowed ? ui_str(S_APPROVED_YES) : ui_str(S_APPROVED_NO);
        char preset_row[256];
        preset_row[0] = '\0';
        ui_append_colored(preset_row, sizeof(preset_row), "  Preset", COL_LABEL);
        ui_append_colored(preset_row, sizeof(preset_row), " : ", COL_ACCENT);
        ui_append_colored(preset_row, sizeof(preset_row), ui_str(S_GAME_PRESET_DEFAULT), COL_NEUTRAL);
        ui_append_colored(preset_row, sizeof(preset_row), "          ", COL_NEUTRAL);
        ui_append_colored(preset_row, sizeof(preset_row), "Module: ", COL_LABEL);
        ui_append_colored(preset_row, sizeof(preset_row), module,
                          entry->module_allowed ? COL_GOOD : COL_BAD);
        fixed_row(false, preset_row);
    }
    if (app.kaihen_ini_readable) {
        unsigned allowed = 0;
        for (int i = 0; i < grouped_count; i++)
            allowed += grouped[i].module_allowed;
        fixed_rowf(false, ui_str(S_GAMES_TOTAL_FMT), grouped_count, allowed,
                   (unsigned)grouped_count - allowed);
        char counter[64];
        snprintf(counter, sizeof(counter), "%u / %d enabled", allowed, grouped_count);
        char right[96];
        const unsigned len = (unsigned)strlen(counter);
        const unsigned columns = COLUMNS < 80 ? (unsigned)COLUMNS : 80;
        const unsigned spaces = columns > len ? columns - len : 0;
        snprintf(right, sizeof(right), "%*s%s", (int)spaces, "", counter);
        fixed_row(false, right);
    } else {
        fixed_rowf(false, "Total: %d groups (%u builds); module permission state unknown",
                   grouped_count, app.game_count);
    }
    footer("Up/Down move   A edit   B back");
}

static void draw_builds(void)
{
    char title[GAME_NAME_SIZE];
    snprintf(title, sizeof(title), "Game builds");
    for (unsigned i = 0; i < app.game_count; i++) {
        if (app.games[i].program_id == app.game_program_id) {
            games_label(&app.games[i], title, sizeof(title));
            break;
        }
    }
    header(title);
    fixed_rowf(false, "Program ID: %016llX", (unsigned long long)app.game_program_id);
    int count = 0;
    for (unsigned i = 0; i < app.game_count; i++)
        count += app.games[i].program_id == app.game_program_id;
    const int visible = ROWS > 6 ? ROWS - 6 : 1;
    if (app.build_row < app.build_top)
        app.build_top = app.build_row;
    if (app.build_row >= app.build_top + visible)
        app.build_top = app.build_row - visible + 1;
    int row = 0;
    for (unsigned i = 0; i < app.game_count; i++) {
        if (app.games[i].program_id != app.game_program_id)
            continue;
        char id[33], label[96];
        short_id(app.games[i].build_id, DOCKPERF_BUILD_ID_SIZE, id, sizeof(id));
        snprintf(label, sizeof(label), "Build ID: %s (%u launches)", id, app.games[i].launches);
        if (row >= app.build_top && row < app.build_top + visible)
            fixed_row(app.build_row == row, label);
        row++;
    }
    fixed_rowf(false, "Showing %d-%d of %d builds",
               count ? app.build_top + 1 : 0,
               count < app.build_top + visible ? count : app.build_top + visible, count);
        footer("Up/Down move   A edit   X delete   B back");
}

static void draw_editor(void)
{
    Editor *e = &app.editor;
    char title[96];
    if (e->is_default)
        snprintf(title, sizeof(title), "%s", ui_str(S_SCREEN_SETTINGS));
    else {
        char label[GAME_NAME_SIZE];
        games_label(&app.games[e->game], label, sizeof(label));
        snprintf(title, sizeof(title), "%s", label);
    }
    header(title);
    char warning[256];
    warning[0] = '\0';
    ui_append_colored(warning, sizeof(warning), "[ ! ] ", COL_WARN);
    ui_append_colored(warning, sizeof(warning), ui_str(S_SETTINGS_WARN), COL_WARN);
    fixed_row(false, warning);
    printf("\n");
    static const char *const names[FieldCount] = {
        "Mode", "Notifications", "CPU", "GPU", "RAM",
    };
    int row = 0;
    for (int f = 0; f < FieldCount; f++) {
        char value[48];
        if (e->value[f] < 0) {
            char inherited[24];
            field_text(f, profile_field(&app.defaults, f), inherited, sizeof(inherited));
            snprintf(value, sizeof(value), "default (%s)", inherited);
        } else {
            field_text(f, e->value[f], value, sizeof(value));
        }
        char setting_row[512];
        setting_row[0] = '\0';
        ui_append_colored(setting_row, sizeof(setting_row), " ", COL_LABEL);
        char name_col[32];
        snprintf(name_col, sizeof(name_col), "%-18s", names[f]);
        ui_append_colored(setting_row, sizeof(setting_row), name_col, COL_LABEL);
        ui_append_colored(setting_row, sizeof(setting_row), "< ", COL_ACCENT);
        ui_append_colored(setting_row, sizeof(setting_row), value, COL_TITLE);
        ui_append_colored(setting_row, sizeof(setting_row), " >", COL_ACCENT);
        fixed_row(e->row == row, setting_row);
        const char *description = ui_str(f == FieldMode ? S_DESC_MODE :
                                         f == FieldNotify ? S_DESC_NOTIFY :
                                         f == FieldCpu ? S_DESC_CPU :
                                         f == FieldGpu ? S_DESC_GPU : S_DESC_RAM);
        char desc[256];
        desc[0] = '\0';
        ui_append_colored(desc, sizeof(desc), "                    ", COL_NEUTRAL);
        char description_short[64];
        if (strlen(description) > 50)
            snprintf(description_short, sizeof(description_short), "%.47s...", description);
        else
            snprintf(description_short, sizeof(description_short), "%s", description);
        ui_append_colored(desc, sizeof(desc), description_short, COL_NEUTRAL);
        fixed_row(false, desc);
        row++;
    }
    if (e->is_default) {
        char setting_row[512];
        setting_row[0] = '\0';
        ui_append_colored(setting_row, sizeof(setting_row), " ", COL_LABEL);
        char name_col[32];
        snprintf(name_col, sizeof(name_col), "%-18s", ui_str(S_SETTING_ACTIVITY_LOG));
        ui_append_colored(setting_row, sizeof(setting_row), name_col, COL_LABEL);
        ui_append_colored(setting_row, sizeof(setting_row), "< ", COL_ACCENT);
        ui_append_colored(setting_row, sizeof(setting_row),
                          e->activity_log ? ui_str(S_VALUE_ON) : ui_str(S_VALUE_OFF), COL_TITLE);
        ui_append_colored(setting_row, sizeof(setting_row), " >", COL_ACCENT);
        fixed_row(e->row == row, setting_row);
        char desc[256];
        desc[0] = '\0';
        ui_append_colored(desc, sizeof(desc), "                    ", COL_NEUTRAL);
        char description_short[64];
        const char *description = ui_str(S_DESC_ACTIVITY_LOG);
        if (strlen(description) > 50)
            snprintf(description_short, sizeof(description_short), "%.47s...", description);
        else
            snprintf(description_short, sizeof(description_short), "%s", description);
        ui_append_colored(desc, sizeof(desc), description_short, COL_NEUTRAL);
        fixed_row(false, desc);
        row++;
    }
    if (!e->is_default) {
        char field_line[96];
        if (e->whitelist < 0)
            snprintf(field_line, sizeof(field_line), "Module access unavailable");
        else
            snprintf(field_line, sizeof(field_line), "Module access %s",
                     e->whitelist ? ui_str(S_APPROVED_YES) : ui_str(S_APPROVED_NO));
        fixed_row(e->row == row, field_line);
        row++;
    }
    fixed_row(false, "");
    char save[128];
    save[0] = '\0';
    ui_append_colored(save, sizeof(save), "[ Save Changes ]",
                      e->row == row ? COL_HIGHLIGHT : COL_LABEL);
    fixed_row(false, save);
    row++;
    if (!e->is_default && e->exists) {
        fixed_row(e->row == row, "[ Remove custom settings ]");
        row++;
    }
    fixed_row(false, "  --------------------------------------------------------------------------");
    static const char *const field_help[FieldCount] = {
        "Docked report while plugged in",
        "Show on-screen toast",
        "System CPU scaling (safe)",
        "Target GPU clock when held",
        "Target RAM clock when held",
    };
    char context[256];
    if (e->row < FieldCount)
        snprintf(context, sizeof(context), "Selected: %s. %s", names[e->row], field_help[e->row]);
    else if (!e->is_default && e->row == FieldCount)
        snprintf(context, sizeof(context), "Selected: module access. Changes apply after reboot and starting Kaihen.");
    else
        snprintf(context, sizeof(context), "Selected: Save Changes.");
    fixed_row(false, context);
    footer(e->dirty ? "Up/Down move   Left/Right change   A select   B back drops unsaved changes"
                    : "Up/Down move   Left/Right change   A select   B back");
}
static void draw_module(void)
{
    header(ui_str(S_SCREEN_SUPPORT));
    fixed_row(false, "");
    section_row("// MODULE & SPOOFING STATUS");

        const char *mod_txt = app.module.state == ModuleCurrent ? "Installed & active" :
                          app.module.state == ModuleMissing ? "Not installed" : "Update available";
    kv_row("DockPerf hook", mod_txt,
           app.module.state == ModuleCurrent ? COL_GOOD :
           app.module.state == ModuleMissing ? COL_BAD : COL_WARN);
    kv_row("Stock kaiHEN backup",
           app.module.backup ? "Saved (restorable)" : "Not saved",
           app.module.backup ? COL_GOOD : COL_BAD);

        const int global = kaihen_ini_global_attach(app.kaihen_ini);
    kv_row("Default spoof mode",
           !app.kaihen_ini_readable ? "Unknown (kaihen.ini unreadable)" :
           global ? "All Switch 2 games" : "Whitelist only (per-game)",
           !app.kaihen_ini_readable ? COL_WARN : COL_GOOD);

    fixed_row(false, "");
    section_row("// SETUP ACTIONS");
    fixed_row(app.module_row == 0, "  Install / update DockPerf hook");

    fixed_row(false, "");
    section_row("// GAMES USING DOCKED MODE SPOOF");

    static uint64_t ids[CANDIDATES_MAX];
    const unsigned count = whitelist_candidates(ids, CANDIDATES_MAX);
    if (!count) {
        wrapped_text("No eligible Switch 2 games found.", "  ", 2);
        footer("Up/Down move   A select   B back");
        return;
    }
    const int rows_for_hosts = screen_rows - 18;
    const int visible = rows_for_hosts > 0 ? rows_for_hosts : 0;
    const int selected = app.module_row - MODULE_ACTIONS;
    if (visible > 0) {
        if (selected >= 0 && selected < app.module_top) app.module_top = selected;
        if (selected >= app.module_top + visible) app.module_top = selected - visible + 1;
    }
    if (!visible) {
        fixed_row(false, "  Console too short to show game list.");
    } else {
        for (unsigned i = (unsigned)app.module_top; i < count && i < (unsigned)app.module_top + visible; i++) {
            const int on = app.kaihen_ini_readable ? kaihen_ini_game_attach(app.kaihen_ini, ids[i]) : -1;
            char label[128], left[128];
            program_label(ids[i], label, sizeof(label));
            snprintf(left, sizeof(left), "  %s %016llX  %.44s",
                     on == 1 ? "[X]" : "[ ]", (unsigned long long)ids[i], label);
            aligned_row(app.module_row == (int)i + MODULE_ACTIONS,
                        left, on == 1 ? COL_GOOD : COL_LABEL,
                        on == 1 ? "On" : on == 0 ? "Off" : "Unknown",
                        on == 1 ? COL_GOOD : on == 0 ? COL_WARN : COL_BAD);
        }
    }
    fixed_row(false, "");
    fixed_rowf(false, "  Showing %d-%u of %u   (Reboot Switch to apply changes)",
               app.module_top + 1,
               (unsigned)app.module_top + visible < count ? (unsigned)app.module_top + visible : count,
               count);
    footer("Up/Down move   A toggle on/off   B back");
}

static void draw_log(void)
{
    header(ui_str(S_SCREEN_LOG));
    const int visible = ROWS > 5 ? ROWS - 5 : 1;
    if (!app.log_count)
        wrapped_text("No log is available yet.", "  ", 2);
    char position[64];
    snprintf(position, sizeof(position), ui_str(S_LOG_ROW_FMT),
             app.log_top + 1, log_total_rows() > 0 ? log_total_rows() : 1);
    fixed_row(false, position);
    int row = 0;
    int skipped = 0;
    for (unsigned i = 0; i < app.log_count && row < visible; i++) {
        const char *line = app.log_lines[i];
        if (skipped++ < app.log_top)
            continue;
        char compact[256];
        compact_log_line(line, compact, sizeof(compact));
        char log_row[512];
        log_row[0] = '\0';
        ui_append_colored(log_row, sizeof(log_row), " ", COL_LABEL);
        char timestamp[16];
        snprintf(timestamp, sizeof(timestamp), "%.8s", compact);
        ui_append_colored(log_row, sizeof(log_row), timestamp, COL_NEUTRAL);
        ui_append_colored(log_row, sizeof(log_row), "  ", COL_LABEL);
        const char *message = compact + 10;
        UiColor message_role = strstr(message, "System reset") ? COL_BAD :
                               strstr(message, "Boost ON") || strstr(message, "GPU ") ? COL_GOOD :
                               strstr(message, "Game start") ? COL_TITLE :
                               strstr(message, "Temp") ? COL_LABEL : COL_LABEL;
        ui_append_colored(log_row, sizeof(log_row), message, message_role);
        fixed_row(false, log_row);
        row++;
    }
    char log_footer[128];
    snprintf(log_footer, sizeof(log_footer), "%s   %s   %s",
             ui_str(S_KEY_NAV), ui_str(S_KEY_CLEAR), ui_str(S_KEY_BACK));
    footer(log_footer);
}

void draw(void)
{
    ui_selfcheck_rows = 0;
    ui_selfcheck_max_len = 0;
    ui_selfcheck_overlaps = 0;
    switch (app.screen) {
        case ScreenMenu: draw_menu(); break;
        case ScreenStatus: draw_status(); break;
        case ScreenGames: draw_games(); break;
        case ScreenBuilds: draw_builds(); break;
        case ScreenEditor: draw_editor(); break;
        case ScreenModule: draw_module(); break;
        case ScreenLog: draw_log(); break;
    }
    if (app.global.diag) {
        fprintf(stderr, "[UI][SELFCHECK] rows=%d max_len=%d overlaps=%d\n",
                ui_selfcheck_rows, ui_selfcheck_max_len, ui_selfcheck_overlaps);
        assert(ui_selfcheck_max_len <= 78);
        assert(ui_selfcheck_overlaps == 0);
    }
    // The key line ends without a newline: flush it, or it waits in stdout's buffer.
    fflush(stdout);
    consoleUpdate(NULL);
}
