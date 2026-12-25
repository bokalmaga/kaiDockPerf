// What the buttons do on each screen.
#include "app.h"

//----------------------------------------------------------------------------- the editor

static void open_editor(int game)
{
    Editor *e = &app.editor;
    memset(e, 0, sizeof(*e));
    app.editor_return_screen = app.screen;
    e->game = game;
    e->is_default = game < 0;
    e->whitelist = -1;
    DockPerfProfile profile;
    if (e->is_default) {
        e->key = (DockPerfKey){ .kind = DockPerfKey_Default };
        profile = app.defaults;
        e->activity_log = app.global.log_file;
        for (int f = 0; f < FieldCount; f++)
            e->value[f] = profile_field(&profile, f);
    } else {
        const Game *g = &app.games[game];
        e->key = build_key(g);
        e->exists = client_get_profile(&app.client, &e->key, &profile);
        for (int f = 0; f < FieldCount; f++)
            e->value[f] = e->exists && (profile.set_mask & field_bit[f]) ? profile_field(&profile, f) : -1;
        if (g->program_id >> 56 == 0x04 && app.kaihen_ini_readable)
            e->whitelist = kaihen_ini_game_attach(app.kaihen_ini, g->program_id) == 1;
    }
    e->whitelist_saved = e->whitelist;
    app.screen = ScreenEditor;
}

static int editor_rows(const Editor *e)
{
    return FieldCount + (e->is_default ? 2 : 2 + (e->exists ? 1 : 0));
}

// Cycles a field through its values: "from [default]" first for an exception, then the modes,
// off/on, or the offered rates. A value not on the list (set by hand in the file) moves to the
// first or the last.
static void change_field(Editor *e, int field, int step)
{
    int64_t options[RATES_MAX + 4];
    int count = 0;
    if (!e->is_default)
        options[count++] = -1;
    if (field == FieldMode) {
        options[count++] = DockPerfMode_System;
        options[count++] = DockPerfMode_Docked;
        options[count++] = DockPerfMode_Handheld;
        options[count++] = DockPerfMode_HandheldPlus;
    } else if (field == FieldNotify) {
        options[count++] = 0;
        options[count++] = 1;
    } else {
        DockPerfClockRange range;
        client_clock_range(&app.client, field - FieldCpu, &range);
        uint32_t offered[RATES_MAX];
        const unsigned rates = rates_offered(field - FieldCpu, &range, offered);
        for (unsigned i = 0; i < rates; i++)
            options[count++] = offered[i];
    }
    int index = -1;
    for (int i = 0; i < count; i++) {
        if (options[i] == e->value[field])
            index = i;
    }
    if (index < 0)
        index = step > 0 ? count - 1 : 0;
    e->value[field] = options[(index + step + count) % count];
    e->dirty = true;
}

static bool save_whitelist(const Editor *e)
{
    if (!app.kaihen_ini_readable)
        return false;
    const Game *game = &app.games[e->game];
    char *next = kaihen_ini_set_game_attach(app.kaihen_ini, game->program_id, e->whitelist == 1);
    if (!next || !write_text(KAIHEN_INI_PATH, next)) {
        free(next);
        return false;
    }
    free(app.kaihen_ini);
    app.kaihen_ini = next;
    return true;
}

static void save_editor(void)
{
    Editor *e = &app.editor;
    if (!client_writable(&app.client)) {
        say("Read only: update the app and backend together.");
        return;
    }
    DockPerfProfile profile = { .key = e->key };
    for (int f = 0; f < FieldCount; f++) {
        if (e->value[f] < 0)
            continue;
        profile.set_mask |= field_bit[f];
        switch (f) {
            case FieldMode: profile.mode = (uint8_t)e->value[f]; break;
            case FieldNotify: profile.notify = (uint8_t)e->value[f]; break;
            case FieldCpu: profile.cpu_hz = (uint32_t)e->value[f]; break;
            case FieldGpu: profile.gpu_hz = (uint32_t)e->value[f]; break;
            case FieldMem: profile.mem_hz = (uint32_t)e->value[f]; break;
        }
    }
    Result rc = 0;
    if (!e->is_default && !profile.set_mask)
        rc = e->exists ? client_delete_profile(&app.client, &e->key) : 0;
    else
        rc = client_set_profile(&app.client, &profile);
    if (R_FAILED(rc)) {
        say("Could not save settings (error code 0x%08X).", (unsigned)rc);
        return;
    }
    if (e->is_default) {
        DockPerfGlobal global = app.global;
        global.log_file = (uint8_t)e->activity_log;
        Result global_rc = client_set_global(&app.client, &global);
        if (R_FAILED(global_rc)) {
            say("Could not save Activity log (error code 0x%08X).", (unsigned)global_rc);
            return;
        }
        app.global = global;
    }
    const bool whitelist_changed = !e->is_default && e->whitelist >= 0 && e->whitelist != e->whitelist_saved;
    const bool whitelist_ok = !whitelist_changed || save_whitelist(e);
    if (whitelist_changed && whitelist_ok)
        e->whitelist_saved = e->whitelist;
    if (e->is_default)
        client_get_profile(&app.client, &e->key, &app.defaults);
    else
        e->exists = profile.set_mask != 0;
    e->dirty = !whitelist_ok;
    if (!whitelist_ok)
        say("Settings saved, but the game permission list could not be updated. Check kaihen.ini.bak before retrying.");
    else if (whitelist_changed)
        say("Saved. Settings apply at the game's next launch; kaihen.ini after a reboot and Kaihen run.");
    else
        say("Saved. Settings apply at the game's next launch.");
    if (e->row >= editor_rows(e))
        e->row = editor_rows(e) - 1;
}

static void remove_exception(void)
{
    Editor *e = &app.editor;
    const Result rc = client_delete_profile(&app.client, &e->key);
    if (R_FAILED(rc)) {
        say("Could not remove the custom settings (error code 0x%08X).", (unsigned)rc);
        return;
    }
    for (int f = 0; f < FieldCount; f++)
        e->value[f] = -1;
    e->exists = false;
    e->dirty = false;
    e->row = 0;
    say("Removed: the game uses the default settings from its next launch.");
}

static void editor_input(u64 down)
{
    Editor *e = &app.editor;
    const int rows = editor_rows(e);
    const int whitelist_row = e->is_default ? -1 : FieldCount;
    const int save_row = e->is_default ? FieldCount + 1 : FieldCount + 1;
    if (down & HidNpadButton_AnyUp)
        e->row = (e->row + rows - 1) % rows;
    if (down & HidNpadButton_AnyDown)
        e->row = (e->row + 1) % rows;
    const int step = down & HidNpadButton_AnyRight ? 1 : down & HidNpadButton_AnyLeft ? -1 : 0;
    if (step && e->row < FieldCount)
        change_field(e, e->row, step);
    if (step && e->is_default && e->row == FieldCount) {
        e->activity_log = !e->activity_log;
        e->dirty = true;
    }
    if (step && e->row == whitelist_row && e->whitelist >= 0) {
        e->whitelist = !e->whitelist;
        e->dirty = true;
    }
    if (down & HidNpadButton_A) {
        if (e->row == save_row)
            save_editor();
        else if (e->row == save_row + 1)
            remove_exception();
        else if (e->row < FieldCount)
            change_field(e, e->row, 1);
        else if (e->is_default && e->row == FieldCount) {
            e->activity_log = !e->activity_log;
            e->dirty = true;
        }
        else if (e->row == whitelist_row && e->whitelist >= 0) {
            e->whitelist = !e->whitelist;
            e->dirty = true;
        }
    }
    if (down & HidNpadButton_B)
        app.screen = e->is_default ? ScreenMenu : app.editor_return_screen;
}

//----------------------------------------------------------------------------- input

static void module_input(u64 down)
{
    static uint64_t ids[CANDIDATES_MAX];
    const unsigned count = whitelist_candidates(ids, CANDIDATES_MAX);
    const int rows = MODULE_ACTIONS + (int)count;
    if (app.module_row >= rows)
        app.module_row = rows - 1;
    if (down & HidNpadButton_AnyUp)
        app.module_row = (app.module_row + rows - 1) % rows;
    if (down & HidNpadButton_AnyDown)
        app.module_row = (app.module_row + 1) % rows;
    if ((down & HidNpadButton_A) && app.module_row >= MODULE_ACTIONS) {
        if (!app.kaihen_ini_readable) {
            say("kaihen.ini could not be read; no whitelist change was made.");
            return;
        }
        const uint64_t id = ids[app.module_row - MODULE_ACTIONS];
        const bool attach = kaihen_ini_game_attach(app.kaihen_ini, id) != 1;
        char *next = kaihen_ini_set_game_attach(app.kaihen_ini, id, attach);
        if (next && write_text(KAIHEN_INI_PATH, next)) {
            free(app.kaihen_ini);
            app.kaihen_ini = next;
            say("%s %016llX. Reboot and run Kaihen to apply.", attach ? "Added" : "Removed",
                (unsigned long long)id);
        } else {
            free(next);
            say("Could not update the game permission list. Check kaihen.ini.bak before retrying.");
        }
        return;
    }
    if (down & HidNpadButton_A) {
        const char *error = "";
        bool ok;
        if (app.module_row == 0)
            ok = module_install(MODULE_DIR, dockperf_module_start,
                                (size_t)(dockperf_module_end - dockperf_module_start), &error);
        else
            ok = module_restore(MODULE_DIR, &error);
        if (ok)
            say(app.module_row == 0 ? "Installed. Start the game again to load it."
                                    : "Restored kaiHEN's module.");
        else
            say("Failed: %s", error);
        module_inspect(MODULE_DIR, dockperf_module_start + 0x40, &app.module);
    }
    if (down & HidNpadButton_B)
        app.screen = ScreenMenu;
}

void input(u64 down)
{
    if (down)
        app.message[0] = '\0';
    switch (app.screen) {
        case ScreenMenu:
            if (down & HidNpadButton_AnyUp)
                app.menu_row = (app.menu_row + 4) % 5;
            if (down & HidNpadButton_AnyDown)
                app.menu_row = (app.menu_row + 1) % 5;
            if (down & HidNpadButton_A) {
                static const Screen targets[] = { ScreenStatus, ScreenGames, ScreenEditor, ScreenModule, ScreenLog };
                if (targets[app.menu_row] == ScreenEditor)
                    open_editor(-1);
                else
                    app.screen = targets[app.menu_row];
                if (app.screen == ScreenLog)
                    load_log();
            }
            break;
        case ScreenStatus:
            if (down & HidNpadButton_B)
                app.screen = ScreenMenu;
            break;
        case ScreenGames:
            {
                GameEntry grouped[GAMES_MAX];
                const int count = game_groups(grouped);
                if (count && (down & HidNpadButton_AnyUp))
                    app.game_row = (app.game_row + count - 1) % count;
                if (count && (down & HidNpadButton_AnyDown))
                    app.game_row = (app.game_row + 1) % count;
                if (count && (down & HidNpadButton_A)) {
                    const uint64_t id = grouped[app.game_row].program_id;
                    int builds = 0, first = -1;
                    for (unsigned i = 0; i < app.game_count; i++) {
                        if (app.games[i].program_id == id) {
                            if (first < 0)
                                first = (int)i;
                            builds++;
                        }
                    }
                    if (builds > 1) {
                        app.game_program_id = id;
                        app.build_row = app.build_top = 0;
                        app.screen = ScreenBuilds;
                    } else if (first >= 0) {
                        open_editor(first);
                    }
                }
            }
            if (down & HidNpadButton_B)
                app.screen = ScreenMenu;
            break;
        case ScreenBuilds: {
            int count = 0;
            for (unsigned i = 0; i < app.game_count; i++)
                count += app.games[i].program_id == app.game_program_id;
            if (count && (down & HidNpadButton_AnyUp))
                app.build_row = (app.build_row + count - 1) % count;
            if (count && (down & HidNpadButton_AnyDown))
                app.build_row = (app.build_row + 1) % count;
                   if (count && (down & (HidNpadButton_A | HidNpadButton_X))) {
           int row = 0;
           for (unsigned i = 0; i < app.game_count; i++) {
               if (app.games[i].program_id != app.game_program_id || row++ != app.build_row)
                   continue;
               if (down & HidNpadButton_A) {
                   open_editor((int)i);
               } else if (delete_seen_build(app.games[i].build_id)) {
                   say("Removed old build.");
                   if (--count <= 1) {
                       app.game_row = 0;
                       app.screen = ScreenGames;
                   } else if (app.build_row >= count) {
                       app.build_row = count - 1;
                   }
               } else {
                   say("Could not remove build.");
               }
               break;
           }
       }

            if (down & HidNpadButton_B)
                app.screen = ScreenGames;
            break;
        }
        case ScreenEditor: editor_input(down); break;
        case ScreenModule: module_input(down); break;
        case ScreenLog: {
            const int visible = ROWS - 5;
            const int bottom = app.log_count > (unsigned)visible ?
                               (int)app.log_count - visible : 0;
            if ((down & HidNpadButton_AnyUp) && app.log_top > 0)
                app.log_top = app.log_top > 10 ? app.log_top - 10 : 0;
            if ((down & HidNpadButton_AnyDown) && app.log_top < bottom)
                app.log_top = app.log_top + 10 < bottom ? app.log_top + 10 : bottom;
            if (down & HidNpadButton_X) {
                FILE *file = fopen(LOG_PATH, "wb");
                if (file) {
                    fclose(file);
                    clear_log_lines();
                    app.log_top = 0;
                    say("Log cleared.");
                } else {
                    say("Could not clear the log.");
                }
                load_log();
            }
            if (down & HidNpadButton_B)
                app.screen = ScreenMenu;
            break;
        }
    }
}
