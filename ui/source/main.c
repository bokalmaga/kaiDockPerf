// dockperf-ui: DockPerf's frontend, a text console NRO started from hbmenu. Screens: status, the
// games DockPerf has seen and their exceptions, [default], the in-game module and kaihen.ini's
// whitelist, and the log. NRO and game never run together, so a change applies at the game's next
// launch; a kaihen.ini change at the next reboot and Kaihen run.
#include <stdarg.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <switch.h>

#include "client.h"
#include "games.h"
#include "installed.h"
#include "kaihen_ini.h"
#include "module.h"
#include "rates.h"

#define UI_VERSION "1"
#define SEEN_PATH "sdmc:/kaihen/config/dockperf-seen.ini"
#define KAIHEN_INI_PATH "sdmc:/kaihen/config/kaihen.ini"
#define LOG_PATH "sdmc:/kaihen/logs/dockperf.log"
#define VESPER_ROOT "sdmc:/ns2jb-modloader"
// The console's size in characters, read at start; ROWS is the last row a page fills before the
// message and key lines at the bottom.
static int screen_columns = 80, screen_rows = 45;
#define COLUMNS screen_columns
#define ROWS (screen_rows - 1)

// The module this frontend installs: hook/build/subsdk, bundled by source/module_blob.s.
extern const uint8_t dockperf_module_start[], dockperf_module_end[];

typedef enum { ScreenMenu, ScreenStatus, ScreenGames, ScreenEditor, ScreenModule, ScreenLog } Screen;

// One field of a profile in the editor. For an exception, -1 means "from [default]".
enum { FieldMode, FieldNotify, FieldCpu, FieldGpu, FieldMem, FieldCount };

typedef struct {
    bool is_default;
    int game; // index into games, -1 for [default]
    DockPerfKey key;
    bool exists;       // the exception is in the file
    int64_t value[FieldCount]; // -1: from [default] (exceptions only)
    int whitelist;     // kaihen.ini: 1 / 0, -1 when the program cannot have the module
    int whitelist_saved;
    bool dirty;
    int row;
} Editor;

static struct {
    Screen screen;
    int menu_row;
    Client client;
    DockPerfProfile defaults;
    Game games[GAMES_MAX];
    InstalledProgram installed[INSTALLED_MAX];
    unsigned installed_count;
    unsigned game_count;
    int game_row, game_top;
    Editor editor;
    char *kaihen_ini; // the file's text, "" when missing
    ModuleInfo module;
    int module_row, module_top;
    char *log_lines[256];
    unsigned log_count;
    int log_top;
    char message[160];
    bool redraw;
    bool kaihen_ini_readable;
} app;

//----------------------------------------------------------------------------- helpers

static void say(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(app.message, sizeof(app.message), format, args);
    va_end(args);
}

static void hex(const uint8_t *bytes, unsigned size, char *out)
{
    for (unsigned i = 0; i < size; i++)
        sprintf(out + i * 2, "%02X", bytes[i]);
}

static void short_id(const uint8_t *bytes, unsigned size, char *out, unsigned out_size)
{
    char full[DOCKPERF_BUILD_ID_SIZE * 2 + 1];
    if (size > DOCKPERF_BUILD_ID_SIZE)
        size = DOCKPERF_BUILD_ID_SIZE;
    hex(bytes, size, full);
    if (size <= 8) {
        snprintf(out, out_size, "%s", full);
        return;
    }
    snprintf(out, out_size, "%.8s...%s", full, full + size * 2 - 8);
}

static void wrap_text(const char *text, const char *continuation, unsigned first_column, bool indent_first)
{
    const int width = COLUMNS > 1 ? COLUMNS - 1 : 1;
    const unsigned indent = (unsigned)strlen(continuation);
    unsigned column = first_column;
    if (indent_first) {
        for (unsigned i = 0; i < first_column; i++)
            putchar(' ');
    }
    const char *p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r')
            p++;
        if (*p == '\n') {
            putchar('\n');
            printf("%s", continuation);
            column = indent;
            p++;
            continue;
        }
        if (!*p)
            break;
        const char *word = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
            p++;
        unsigned length = (unsigned)(p - word);
        const unsigned base = indent_first && column == first_column ? first_column : indent;
        if (column > base && column + 1 + length > (unsigned)width) {
            putchar('\n');
            printf("%s", continuation);
            column = indent;
        } else if (column > base && column + 1 < (unsigned)width) {
            putchar(' ');
            column++;
        }
        while (length) {
            unsigned available = column < (unsigned)width ? (unsigned)width - column : 0;
            if (!available) {
                putchar('\n');
                printf("%s", continuation);
                column = indent;
                available = column < (unsigned)width ? (unsigned)width - column : 1;
            }
            unsigned chunk = length < available ? length : available;
            printf("%.*s", (int)chunk, word);
            word += chunk;
            length -= chunk;
            column += chunk;
            if (length) {
                putchar('\n');
                printf("%s", continuation);
                column = indent;
            }
        }
    }
    putchar('\n');
}

static void wrapped_text(const char *text, const char *continuation, unsigned first_column)
{
    wrap_text(text, continuation, first_column, true);
}

static void wrapped_row(bool selected, const char *text)
{
    if (selected)
        printf("\x1b[32m>\x1b[0m ");
    else
        printf("  ");
    wrap_text(text, "  ", 2, false);
}

static char *read_text(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        if (errno == ENOENT) {
            char backup[256];
            snprintf(backup, sizeof(backup), "%s.bak", path);
            if (access(backup, F_OK) == 0) {
                if (rename(backup, path) == 0)
                    file = fopen(path, "rb");
                else {
                    app.kaihen_ini_readable = false;
                    return strdup("");
                }
            }
        }
        if (!file) {
            app.kaihen_ini_readable = errno == ENOENT;
            return strdup("");
        }
    }
    app.kaihen_ini_readable = true;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        app.kaihen_ini_readable = false;
        return strdup("");
    }
    const long size = ftell(file);
    if (size < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        app.kaihen_ini_readable = false;
        return strdup("");
    }
    char *text = malloc(size > 0 ? (size_t)size + 1 : 1);
    if (!text) {
        fclose(file);
        app.kaihen_ini_readable = false;
        return strdup("");
    }
    const size_t read = size > 0 ? fread(text, 1, (size_t)size, file) : 0;
    text[read] = '\0';
    if (ferror(file))
        app.kaihen_ini_readable = false;
    fclose(file);
    return text;
}

// Writes path.tmp, then swaps through path.bak so a failed rename can restore the old file.
static bool write_text(const char *path, const char *text)
{
    char temp[256], backup[256];
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    snprintf(backup, sizeof(backup), "%s.bak", path);
    FILE *file = fopen(temp, "wb");
    if (!file)
        return false;
    const size_t size = strlen(text);
    bool ok = fwrite(text, 1, size, file) == size;
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        unlink(temp);
        return false;
    }
    if (access(path, F_OK) != 0) {
        if (access(backup, F_OK) == 0) {
            unlink(temp);
            return false;
        }
        if (rename(temp, path) == 0)
            return true;
        unlink(temp);
        return false;
    }
    if (access(backup, F_OK) == 0 || rename(path, backup) != 0) {
        unlink(temp);
        return false;
    }
    if (rename(temp, path) != 0) {
        rename(backup, path);
        unlink(temp);
        return false;
    }
    unlink(backup);
    return true;
}

static const char *mode_name(int64_t mode)
{
    return mode == DockPerfMode_Docked ? "docked" : mode == DockPerfMode_Handheld ? "handheld" : "system";
}

static void field_text(int field, int64_t value, char *out, unsigned size)
{
    switch (field) {
        case FieldMode: snprintf(out, size, "%s", mode_name(value)); break;
        case FieldNotify: snprintf(out, size, "%s", value ? "on" : "off"); break;
        default: rates_format((uint32_t)value, out, size); break;
    }
}

static int64_t profile_field(const DockPerfProfile *profile, int field)
{
    switch (field) {
        case FieldMode: return profile->mode;
        case FieldNotify: return profile->notify;
        case FieldCpu: return profile->cpu_hz;
        case FieldGpu: return profile->gpu_hz;
        default: return profile->mem_hz;
    }
}

static const uint32_t field_bit[FieldCount] = {
    DockPerfField_Mode, DockPerfField_Notify, DockPerfField_Cpu, DockPerfField_Gpu, DockPerfField_Mem,
};

static int find_game(const uint8_t *build_id)
{
    for (unsigned i = 0; i < app.game_count; i++) {
        if (!memcmp(app.games[i].build_id, build_id, DOCKPERF_BUILD_ID_SIZE))
            return (int)i;
    }
    return -1;
}

static DockPerfKey build_key(const Game *game)
{
    DockPerfKey key = { .kind = DockPerfKey_Build };
    memcpy(key.key, game->build_id, DOCKPERF_BUILD_ID_SIZE);
    return key;
}

static DockPerfKey program_key(uint64_t program_id)
{
    DockPerfKey key = { .kind = DockPerfKey_Program };
    memcpy(key.key, &program_id, sizeof(program_id));
    return key;
}

static void profile_overlay(DockPerfProfile *to, const DockPerfProfile *from)
{
    if (from->set_mask & DockPerfField_Mode)
        to->mode = from->mode;
    if (from->set_mask & DockPerfField_Notify)
        to->notify = from->notify;
    if (from->set_mask & DockPerfField_Cpu)
        to->cpu_hz = from->cpu_hz;
    if (from->set_mask & DockPerfField_Gpu)
        to->gpu_hz = from->gpu_hz;
    if (from->set_mask & DockPerfField_Mem)
        to->mem_hz = from->mem_hz;
}

static void requested_clocks(const DockPerfStatus *status, DockPerfProfile *out)
{
    *out = app.defaults;
    DockPerfProfile profile;
    const DockPerfKey program = program_key(status->program_id);
    if (client_get_profile(&app.client, &program, &profile))
        profile_overlay(out, &profile);
    DockPerfKey build = { .kind = DockPerfKey_Build };
    memcpy(build.key, status->build_id, DOCKPERF_BUILD_ID_SIZE);
    if (client_get_profile(&app.client, &build, &profile))
        profile_overlay(out, &profile);
}

// Names the games KaiVesper's folders did not from the system's titles. A host's title is not the
// game it ran, so do not use a KaiVesper host's title as a game name.
static void name_from_system(void)
{
    for (unsigned g = 0; g < app.game_count; g++) {
        Game *game = &app.games[g];
        for (unsigned i = 0; i < app.installed_count && !game->name[0]; i++) {
            const InstalledProgram *p = &app.installed[i];
            if (p->program_id == game->program_id && !p->vesper_host && p->name[0])
                snprintf(game->name, sizeof(game->name), "%s", p->name);
        }
    }
}

static void reload(void)
{
    if (!client_get_profile(&app.client, &(DockPerfKey){ .kind = DockPerfKey_Default }, &app.defaults))
        memset(&app.defaults, 0, sizeof(app.defaults));
    const GamesPaths paths = { .seen = SEEN_PATH, .vesper_root = VESPER_ROOT,
                               .vesper_config = "sdmc:/vesper", .kaihen_contents = "sdmc:/kaihen/contents" };
    app.game_count = games_load(&paths, app.games, GAMES_MAX);
    app.installed_count = installed_load(app.installed, INSTALLED_MAX);
    name_from_system();
    free(app.kaihen_ini);
    app.kaihen_ini = read_text(KAIHEN_INI_PATH);
    module_inspect(MODULE_DIR, dockperf_module_start + 0x40, &app.module);
}

//----------------------------------------------------------------------------- drawing

static void header(const char *title)
{
    consoleClear();
    const char *state = app.client.state == ClientOnline ? "Settings service: connected" :
                        app.client.state == ClientMismatch ? "Settings service: incompatible; read only" :
                        "Settings service: offline; changes save to the settings file";
    printf("\x1b[36mDockPerf\x1b[0m | ");
    wrap_text(title, "  ", 12, false);
    wrapped_text(state, "  ", 2);
    for (int i = 0; i < COLUMNS - 1; i++)
        putchar('-');
    putchar('\n');
}

// The message and the keys, right under the page: a cursor move to the bottom row left them off
// the screen on the console.
static void footer(const char *keys)
{
    printf("\n");
    if (app.message[0]) {
        printf("\x1b[33m");
        wrapped_text(app.message, "  ", 2);
        printf("\x1b[0m");
    }
    char controls[192];
    snprintf(controls, sizeof(controls), "%s   + exit", keys);
    printf("\x1b[36m");
    wrapped_text(controls, "  ", 2);
    printf("\x1b[0m");
}

static void row_marker(bool selected)
{
    printf(selected ? "\x1b[32m>\x1b[0m " : "  ");
}

static void draw_menu(void)
{
    header("ui " UI_VERSION);
    static const char *const items[] = { "Status", "Games", "Default settings", "Module and whitelist", "Log" };
    for (int i = 0; i < 5; i++) {
        row_marker(app.menu_row == i);
        printf("%s\n", items[i]);
    }
    printf("\n");
    wrapped_text("Changes apply when a game starts. Close the game before opening this app.", "  ", 2);
    if (app.client.state == ClientOffline)
        wrapped_text("The settings service did not answer. Changes save directly to the settings file.",
                     "  ", 2);
    if (!app.kaihen_ini_readable)
        wrapped_text("Warning: kaihen.ini could not be read. Module whitelist changes are disabled.",
                     "  ", 2);
    footer("Up/Down move   A open");
}

static void draw_status(void)
{
    header("Status");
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
    printf("\x1b[94m[ SYSTEM ]\x1b[0m\n");
    if (!ok) {
        wrapped_text("Could not read the current status. Return and try again.", "  ", 2);
        footer("B back");
        return;
    }
    printf("  Power        : %s / %s\n", s.flags & DockPerfStatus_Plugged ? "AC" : "Battery",
           s.flags & DockPerfStatus_Plugged ? "Charging" : "Discharging");
    if (s.soc_mc != INT32_MIN) {
        const float temp = s.soc_mc / 1000.0f;
        const float limit = s.soc_limit_mc > 0 ? s.soc_limit_mc / 1000.0f : 75.0f;
        const float ratio = limit > 0 ? temp / limit : 0;
        int filled = (int)((ratio > 1 ? 1 : ratio) * 12 + 0.5f);
        const char *state = temp >= limit ? "LIMIT" : temp >= limit - 10 ? "WARM" : "Safe";
        const char *color = temp >= limit ? "\x1b[31m" : temp >= limit - 10 ? "\x1b[33m" : "\x1b[32m";
        printf("  Temperature  : %5.1f C  [", temp);
        for (int i = 0; i < 12; i++) printf(i < filled ? "=" : "-");
        printf("]  Limit: %.1f C  %s(%s)\x1b[0m\n", limit, color, state);
    } else {
        printf("  Temperature  : Unknown   [------------]  Limit: %.1f C  (Safe)\n",
               s.soc_limit_mc / 1000.0f);
    }
    printf("  Clock Hold   : %s\n", s.flags & DockPerfStatus_Holding ? "ACTIVE" : "INACTIVE (UI in focus)");
    printf("  Game Module  : %s\n", s.flags & DockPerfStatus_Module ?
           "\x1b[32mATTACHED\x1b[0m" : "\x1b[31mNOT ATTACHED (UI replaced foreground app)\x1b[0m");

    printf("\n\x1b[94m[ FOREGROUND GAME ]\x1b[0m\n");
    char id[33], pid[24], cpu[24], gpu[24], mem[24];
    short_id(s.build_id, DOCKPERF_BUILD_ID_SIZE, id, sizeof(id));
    snprintf(pid, sizeof(pid), "%016llX", (unsigned long long)s.program_id);
    const int game = find_game(s.build_id);
    char label[GAME_NAME_SIZE] = "Name unavailable";
    if (game >= 0)
        games_label(&app.games[game], label, sizeof(label));
    printf("  Title       : %s\n", label);
    printf("  Program ID  : %s\n", pid);
    printf("  Build ID    : %s\n", id);
    printf("  Profile     : %s -> %s\n", s.source == DockPerfKey_Default ? "DEFAULT" :
           s.source == DockPerfKey_Program ? "PROGRAM" : "BUILD", mode_name(s.mode));
    char reported[128];
    snprintf(reported, sizeof(reported), "Mode=%s   Performance=%s",
             s.report_op == DOCKPERF_REPORT_PASSTHROUGH ? "system" : s.report_op ? "docked" : "handheld",
             s.report_perf == DOCKPERF_REPORT_PASSTHROUGH ? "real" : s.report_perf ? "boosted" : "normal");
    printf("  Reported    : %s\n", reported);
    printf("\n\x1b[94m[ CLOCKS (LIVE) ]\x1b[0m\n");
    rates_format(s.cpu_hz, cpu, sizeof(cpu));
    rates_format(s.gpu_hz, gpu, sizeof(gpu));
    rates_format(s.mem_hz, mem, sizeof(mem));
    DockPerfProfile requested;
    requested_clocks(&s, &requested);
    char cpu_req[24], gpu_req[24], mem_req[24];
    rates_format(requested.cpu_hz, cpu_req, sizeof(cpu_req));
    rates_format(requested.gpu_hz, gpu_req, sizeof(gpu_req));
    rates_format(requested.mem_hz, mem_req, sizeof(mem_req));
    printf("  Domain     Actual          Requested       Status\n");
    printf("  CPU        %-15s %-15s Nominal\n", cpu, cpu_req);
    const bool gpu_overridden = s.flags & DockPerfStatus_Holding && requested.gpu_hz &&
                                s.gpu_hz + 5000000u < requested.gpu_hz;
    const char *gpu_status = !(s.flags & DockPerfStatus_Holding) ? "Idle (UI Focus)" :
                             gpu_overridden ? "\x1b[33mOverridden\x1b[0m" : "Held";
    printf("  GPU        %-15s %-15s %s\n", gpu, gpu_req, gpu_status);
    const bool mem_overridden = s.flags & DockPerfStatus_Holding && requested.mem_hz &&
                                s.mem_hz + 5000000u < requested.mem_hz;
    const char *mem_status = !(s.flags & DockPerfStatus_Holding) ? "Idle (UI Focus)" :
                             mem_overridden ? "\x1b[33mOverridden\x1b[0m" : "Held";
    printf("  Memory     %-15s %-15s %s\n", mem, mem_req, mem_status);
    printf("\n\x1b[33m[ UI MODE ]\x1b[0m Clock hold is released while this UI is in foreground.\n");
    printf("Log: %s; %u lines lost\n", log.enabled ? "on" : "off", (unsigned)log.lost);
    footer("B back   (status refreshes every second)");
}

static void draw_games(void)
{
    header("Games");
    if (!app.game_count) {
        wrapped_text("No games yet. A game appears here after its first launch.", "  ", 2);
        footer("B back");
        return;
    }
    GameEntry grouped[GAMES_MAX];
    int grouped_count = 0;
    for (unsigned i = 0; i < app.game_count; i++) {
        uint64_t build_id = 0;
        memcpy(&build_id, app.games[i].build_id, sizeof(build_id));
        grouped[grouped_count].program_id = app.games[i].program_id;
        grouped[grouped_count].build_id = build_id;
        grouped[grouped_count].module_allowed =
            app.kaihen_ini_readable && kaihen_ini_attaches(app.kaihen_ini, app.games[i].program_id);
        grouped[grouped_count].extra_variants = 0;
        games_label(&app.games[i], grouped[grouped_count].title, sizeof(grouped[grouped_count].title));
        grouped_count++;
    }
    grouped_count = ui_group_games(grouped, grouped_count);
    const int visible = ROWS > 10 ? (ROWS - 7) / 3 : 1;
    if (app.game_row < app.game_top)
        app.game_top = app.game_row;
    if (app.game_row >= app.game_top + visible)
        app.game_top = app.game_row - visible + 1;
    for (int i = app.game_top; i < grouped_count && i < app.game_top + visible; i++) {
        const GameEntry *entry = &grouped[i];
        char label[96];
        snprintf(label, sizeof(label), "%s%s", entry->title,
                 entry->extra_variants ? " (+1 duplicate merged)" : "");
        if (entry->extra_variants > 1) {
            snprintf(label, sizeof(label), "%s (+%d variants)", entry->title, entry->extra_variants);
        }
        DockPerfProfile profile;
        wrapped_row(app.game_row == i, label);
        if (app.game_row == i) {
            printf("  Program ID : %016llX\n", (unsigned long long)entry->program_id);
            printf("  Build ID   : %016llX\n", (unsigned long long)entry->build_id);
        } else {
            printf("  Program ID : %04llX...%04llX\n",
                   (unsigned long long)(entry->program_id >> 48),
                   (unsigned long long)(entry->program_id & 0xffff));
            printf("  Build ID   : %012llX...%04llX\n",
                   (unsigned long long)(entry->build_id >> 16),
                   (unsigned long long)(entry->build_id & 0xffff));
        }
        const char *module = entry->module_allowed ? "ALLOWED" : "NOT ALLOWED";
        const char *color = entry->module_allowed ? "\x1b[32m" : "\x1b[31m";
        printf("  Profile    : DEFAULT          Module: %s%s\x1b[0m\n", color, module);
    }
    if (app.kaihen_ini_readable) {
        unsigned allowed = 0;
        for (int i = 0; i < grouped_count; i++)
            allowed += grouped[i].module_allowed;
        printf("Total: %d entries (%u allowed, %u blocked)\n", grouped_count, allowed,
               (unsigned)grouped_count - allowed);
    } else {
        printf("Total: %u entries; module permission state unknown\n", app.game_count);
    }
    footer("Up/Down move   A edit   B back");
}

static void draw_editor(void)
{
    Editor *e = &app.editor;
    char title[96];
    if (e->is_default)
        snprintf(title, sizeof(title), "Default settings");
    else {
        char label[GAME_NAME_SIZE];
        games_label(&app.games[e->game], label, sizeof(label));
        snprintf(title, sizeof(title), "%s", label);
    }
    header(title);
    if (!e->is_default) {
        const Game *game = &app.games[e->game];
        char build[24], program_id_text[24], details[112];
        short_id(game->build_id, DOCKPERF_BUILD_ID_SIZE, build, sizeof(build));
        snprintf(program_id_text, sizeof(program_id_text), "%04X...%04X",
                 (unsigned)(game->program_id >> 48), (unsigned)(game->program_id & 0xffff));
        snprintf(details, sizeof(details), "Game version: %s; program: %s; launches: %u",
                 build, program_id_text, game->launches);
        wrapped_text(details, "  ", 2);
        DockPerfProfile program;
        const DockPerfKey key = program_key(game->program_id);
        if (client_get_profile(&app.client, &key, &program))
            wrapped_text("A setting for this program also exists; this game version's settings take priority.",
                         "  ", 2);
        wrapped_text(e->exists ? "This game version has its own settings." :
                     "This game version uses the default settings.", "  ", 2);
    } else {
        wrapped_text("Every game without its own settings uses these.", "  ", 2);
    }
    wrapped_text("\x1b[33m[ ! ] High clock options are experimental; monitor temperature.\x1b[0m",
                 "  ", 2);
    if (!e->is_default && e->whitelist >= 0) {
        const Game *game = &app.games[e->game];
        char program[24], warning[256];
        snprintf(program, sizeof(program), "%04X...%04X",
                 (unsigned)(game->program_id >> 48), (unsigned)(game->program_id & 0xffff));
        snprintf(warning, sizeof(warning),
                 "Module access applies after reboot. This may be a KaiVesper host (%s); every game on that host loads it. Never add the game that starts Kaihen.",
                 program);
        wrapped_text(warning, "  ", 2);
    }
    static const char *const names[FieldCount] = { "Mode", "Notifications", "CPU", "GPU", "Memory" };
    int row = 0;
    for (int f = 0; f < FieldCount; f++, row++) {
        char value[48];
        if (e->value[f] < 0) {
            char inherited[24];
            field_text(f, profile_field(&app.defaults, f), inherited, sizeof(inherited));
            snprintf(value, sizeof(value), "default (%s)", inherited);
        } else {
            field_text(f, e->value[f], value, sizeof(value));
        }
        char field_line[96];
        snprintf(field_line, sizeof(field_line), "%-14s < %s >", names[f], value);
        wrapped_row(e->row == row, field_line);
    }
    if (!e->is_default) {
        char field_line[96];
        if (e->whitelist < 0)
            snprintf(field_line, sizeof(field_line), "Module: %s",
                     app.kaihen_ini_readable ? "unavailable for this program" : "whitelist file unreadable");
        else
            snprintf(field_line, sizeof(field_line), "Game module: %s", e->whitelist ? "allowed to load" : "not allowed");
        wrapped_row(e->row == row, field_line);
        row++;
    }
    wrapped_row(e->row == row++, "Save changes");
    if (!e->is_default && e->exists) {
        wrapped_row(e->row == row++, "Remove custom settings (use defaults)");
    }
    static const char *const field_help[FieldCount] = {
        "Docked reports docked while plugged in during handheld play; System passes through; Handheld always reports handheld.",
        "Show an on-screen notification when a profile is applied.",
        "System leaves the game's CPU clock scaling unchanged.",
        "Target GPU clock while DockPerf's clock hold is active.",
        "Target memory clock while DockPerf's clock hold is active.",
    };
    char context[256];
    if (e->row < FieldCount)
        snprintf(context, sizeof(context), "Selected: %s. %s", names[e->row], field_help[e->row]);
    else if (!e->is_default && e->row == FieldCount)
        snprintf(context, sizeof(context), "Selected: module access. Changes apply after reboot and starting Kaihen.");
    else if (!e->is_default && e->exists && e->row == FieldCount + 2)
        snprintf(context, sizeof(context), "Selected: remove this game's custom profile and use defaults.");
    else
        snprintf(context, sizeof(context), "Selected: save the profile changes shown above.");
    wrapped_text(context, "  ", 2);
    footer(e->dirty ? "Up/Down move   Left/Right change   A select   B back drops unsaved changes"
                    : "Up/Down move   Left/Right change   A select   B back");
}

// What the installed subsdk is. Another build ID with a backup in place is an earlier DockPerf
// build (the first install made the backup); without a backup it is kaiHEN's own module.
static const char *module_state_text(const ModuleInfo *info)
{
    if (info->state == ModuleCurrent)
        return "DockPerf module: INSTALLED (current)";
    if (info->state == ModuleMissing)
        return "DockPerf module: NOT INSTALLED";
    return info->backup ? "DockPerf module: UPDATE AVAILABLE (older build)" :
                          "DockPerf module: NOT INSTALLED (kaiHEN module present)";
}

#define CANDIDATES_MAX (KAIHEN_INI_MAX_GAMES + GAMES_MAX + INSTALLED_MAX)

static void add_candidate(uint64_t *out, unsigned *count, unsigned max, uint64_t id)
{
    if (id >> 56 != 0x04 || *count >= max)
        return;
    for (unsigned i = 0; i < *count; i++) {
        if (out[i] == id)
            return;
    }
    out[(*count)++] = id;
}

// The program IDs the whitelist rows offer, each once: those kaihen.ini lists, the Switch 2 games
// seen, then the installed Switch 2 games and KaiVesper hosts not played yet.
static unsigned whitelist_candidates(uint64_t *out, unsigned max)
{
    unsigned count = kaihen_ini_attached_games(app.kaihen_ini, out, max);
    for (unsigned g = 0; g < app.game_count; g++)
        add_candidate(out, &count, max, app.games[g].program_id);
    for (unsigned i = 0; i < app.installed_count; i++)
        add_candidate(out, &count, max, app.installed[i].program_id);
    return count;
}

// The games seen under a program ID: the first one's name, and how many more there are.
static void program_label(uint64_t id, char *out, unsigned size)
{
    unsigned found = 0;
    char first[GAME_NAME_SIZE] = "";
    for (unsigned g = 0; g < app.game_count; g++) {
        if (app.games[g].program_id != id)
            continue;
        if (!found++)
            games_label(&app.games[g], first, sizeof(first));
    }
    if (found > 1) {
        snprintf(out, size, "%.40s (+%u more on this host)", first, found - 1);
        return;
    }
    if (found) {
        snprintf(out, size, "%s", first);
        return;
    }
    for (unsigned i = 0; i < app.installed_count; i++) {
        if (app.installed[i].program_id == id) {
            snprintf(out, size, "%.44s (not played yet)",
                     app.installed[i].name[0] ? app.installed[i].name : "Unknown installed game");
            return;
        }
    }
    snprintf(out, size, "Unknown game (not played yet)");
}

#define MODULE_ACTIONS 2
static void draw_module(void)
{
    header("Module and whitelist");
    printf("\x1b[36m[ MODULE STATUS ]\x1b[0m\n");
    wrapped_text(module_state_text(&app.module), "  ", 2);
    if (app.module.backup)
        wrapped_text("Original kaiHEN module: SAVED (restorable).", "  ", 2);
    const int global = kaihen_ini_global_attach(app.kaihen_ini);
    if (!app.kaihen_ini_readable)
        wrapped_text("Global access: UNKNOWN. The permission file could not be read.",
                     "  ", 2);
    else if (global)
        wrapped_text("Global access: ON. Every eligible game may load this module; disable global access to use the per-game list.",
                     "  ", 2);
    else
        wrapped_text("Global access: OFF. Only individually allowed hosts load the module.", "  ", 2);
    if (!app.kaihen_ini_readable)
        wrapped_text("Warning: whitelist changes are disabled until the file can be read.",
                     "  ", 2);
    wrapped_text("Safety: never add the game that starts Kaihen. Under KaiVesper, adding a host makes every game on that host load the module.",
                 "  ", 2);
    printf("\n\x1b[36m[ ACTIONS ]\x1b[0m\n");
    wrapped_row(app.module_row == 0, "Install / update DockPerf game module");
    wrapped_row(app.module_row == 1, "Restore kaiHEN's original module");
    wrapped_text("These actions replace the attach module. The saved original can be restored; changes apply when a game starts.",
                 "  ", 2);

    printf("\n\x1b[36m[ WHITELIST BY HOST ]\x1b[0m\n");
    static uint64_t ids[CANDIDATES_MAX];
    const unsigned count = whitelist_candidates(ids, CANDIDATES_MAX);
    if (!count)
        wrapped_text("No eligible Switch 2 games found.", "  ", 2);
    const int visible = ROWS > 20 ? (ROWS - 20) / 3 : 1;
    const int selected = app.module_row - MODULE_ACTIONS;
    if (selected >= 0 && selected < app.module_top)
        app.module_top = selected;
    if (selected >= app.module_top + visible)
        app.module_top = selected - visible + 1;
    for (unsigned i = (unsigned)app.module_top; i < count && i < (unsigned)app.module_top + visible; i++) {
        const int own = app.kaihen_ini_readable ? kaihen_ini_game_attach(app.kaihen_ini, ids[i]) : -1;
        char label[128];
        program_label(ids[i], label, sizeof(label));
        char id[24], row[176];
        snprintf(id, sizeof(id), "%04X...%04X",
                 (unsigned)(ids[i] >> 48), (unsigned)(ids[i] & 0xffff));
        snprintf(row, sizeof(row), "%s", label);
        wrapped_row(app.module_row == (int)(MODULE_ACTIONS + i), row);
        const char *state = own == 1 ? "ALLOWED" : own == 0 ? "NOT ALLOWED" : "UNKNOWN";
        const char *color = own == 1 ? "\x1b[32m" : own == 0 ? "\x1b[31m" : "\x1b[33m";
        printf("  Host: %s   Module: %s%s\x1b[0m\n", id, color, state);
    }
    if (count)
        printf("Showing %u-%u of %u\n", (unsigned)app.module_top + 1,
               (unsigned)app.module_top + (count - (unsigned)app.module_top < (unsigned)visible ?
                                             count - (unsigned)app.module_top : (unsigned)visible), count);
    wrapped_text("Whitelist changes apply after a reboot and starting Kaihen.", "  ", 2);
    footer("Up/Down move   A select/toggle   B back");
}

static int log_line_rows(const char *line)
{
    const int width = COLUMNS > 3 ? COLUMNS - 3 : 1;
    const int length = (int)strlen(line);
    return length ? (length + width - 1) / width : 1;
}

static int log_total_rows(void)
{
    int rows = 0;
    for (unsigned i = 0; i < app.log_count; i++)
        rows += log_line_rows(app.log_lines[i]);
    return rows;
}

static void clear_log_lines(void)
{
    for (unsigned i = 0; i < app.log_count; i++)
        free(app.log_lines[i]);
    app.log_count = 0;
}

static bool append_log_line(const char *line, size_t length)
{
    while (length && line[length - 1] == '\r')
        length--;
    char *copy = malloc(length + 1);
    if (!copy)
        return false;
    memcpy(copy, line, length);
    copy[length] = '\0';
    if (app.log_count == 256) {
        free(app.log_lines[0]);
        memmove(app.log_lines, app.log_lines + 1, sizeof(app.log_lines[0]) * 255);
        app.log_count--;
    }
    app.log_lines[app.log_count++] = copy;
    return true;
}

static void load_log(void)
{
    clear_log_lines();
    FILE *file = fopen(LOG_PATH, "rb");
    if (!file) {
        if (errno != ENOENT)
            say("Could not open the log (error code %d).", errno);
        return;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        say("Could not seek to the end of the log.");
        return;
    }
    const long size = ftell(file);
    if (size < 0) {
        fclose(file);
        say("Could not read the log size.");
        return;
    }
    const long start = size > 64 * 1024 ? size - 64 * 1024 : 0;
    if (fseek(file, start, SEEK_SET) != 0) {
        fclose(file);
        say("Could not read the log.");
        return;
    }
    long offset = start;
    if (start > 0) {
        int c;
        while (offset < size && (c = fgetc(file)) != EOF) {
            offset++;
            if (c == '\n')
                break;
        }
    }
    size_t capacity = 128, length = 0;
    char *line = malloc(capacity);
    if (!line) {
        fclose(file);
        say("Not enough memory to load the log.");
        return;
    }
    bool ok = true;
    while (offset < size) {
        const int c = fgetc(file);
        if (c == EOF) {
            ok = false;
            break;
        }
        offset++;
        if (c == '\n') {
            if (!append_log_line(line, length)) {
                ok = false;
                break;
            }
            length = 0;
            continue;
        }
        if (length + 1 >= capacity) {
            const size_t next_capacity = capacity * 2;
            char *next = realloc(line, next_capacity);
            if (!next) {
                ok = false;
                break;
            }
            line = next;
            capacity = next_capacity;
        }
        line[length++] = c == '\t' ? ' ' : (c >= 0x20 && c < 0x7f ? (char)c : '?');
    }
    if (ok && length && !append_log_line(line, length))
        ok = false;
    free(line);
    fclose(file);
    if (!ok) {
        clear_log_lines();
        say("Could not load the complete log (not enough memory or a read error).");
        return;
    }
    const int visible = ROWS > 5 ? ROWS - 5 : 1;
    const int total = log_total_rows();
    app.log_top = total > visible ? total - visible : 0;
}

static void draw_log(void)
{
    header("Log");
    const int visible = ROWS > 5 ? ROWS - 5 : 1;
    if (!app.log_count)
        wrapped_text("No log is available yet.", "  ", 2);
    int row = 0;
    int skipped = 0;
    const int width = COLUMNS > 3 ? COLUMNS - 3 : 1;
    for (unsigned i = 0; i < app.log_count && row < visible; i++) {
        const char *line = app.log_lines[i];
        const int length = (int)strlen(line);
        const int segments = log_line_rows(line);
        for (int segment = 0; segment < segments && row < visible; segment++) {
            if (skipped++ < app.log_top)
                continue;
            const int offset = segment * width;
            const int remaining = length - offset;
            const int chunk = remaining < width ? remaining : width;
            printf("  %.*s\n", chunk > 0 ? chunk : 0, chunk > 0 ? line + offset : "");
            row++;
        }
    }
    char position[64];
    snprintf(position, sizeof(position), "Line %d of %d",
             app.log_top + 1, log_total_rows() > 0 ? log_total_rows() : 1);
    wrapped_text(position, "  ", 2);
    footer("Up/Down scroll   X reload   B back");
}

static void draw(void)
{
    switch (app.screen) {
        case ScreenMenu: draw_menu(); break;
        case ScreenStatus: draw_status(); break;
        case ScreenGames: draw_games(); break;
        case ScreenEditor: draw_editor(); break;
        case ScreenModule: draw_module(); break;
        case ScreenLog: draw_log(); break;
    }
    // The key line ends without a newline: flush it, or it waits in stdout's buffer.
    fflush(stdout);
    consoleUpdate(NULL);
}

//----------------------------------------------------------------------------- the editor

static void open_editor(int game)
{
    Editor *e = &app.editor;
    memset(e, 0, sizeof(*e));
    e->game = game;
    e->is_default = game < 0;
    e->whitelist = -1;
    DockPerfProfile profile;
    if (e->is_default) {
        e->key = (DockPerfKey){ .kind = DockPerfKey_Default };
        profile = app.defaults;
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
    return FieldCount + (e->is_default ? 1 : 2 + (e->exists ? 1 : 0));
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
    const int save_row = e->is_default ? FieldCount : FieldCount + 1;
    if (down & HidNpadButton_AnyUp)
        e->row = (e->row + rows - 1) % rows;
    if (down & HidNpadButton_AnyDown)
        e->row = (e->row + 1) % rows;
    const int step = down & HidNpadButton_AnyRight ? 1 : down & HidNpadButton_AnyLeft ? -1 : 0;
    if (step && e->row < FieldCount)
        change_field(e, e->row, step);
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
        else if (e->row == whitelist_row && e->whitelist >= 0) {
            e->whitelist = !e->whitelist;
            e->dirty = true;
        }
    }
    if (down & HidNpadButton_B)
        app.screen = e->is_default ? ScreenMenu : ScreenGames;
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

static void input(u64 down)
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
            if (app.game_count && (down & HidNpadButton_AnyUp))
                app.game_row = (app.game_row + (int)app.game_count - 1) % (int)app.game_count;
            if (app.game_count && (down & HidNpadButton_AnyDown))
                app.game_row = (app.game_row + 1) % (int)app.game_count;
            if (app.game_count && (down & HidNpadButton_A)) {
                // The visible rows are grouped; map the row to the first raw entry.
                unsigned raw = app.game_row < (int)app.game_count ? (unsigned)app.game_row : 0;
                open_editor((int)raw);
            }
            if (down & HidNpadButton_B)
                app.screen = ScreenMenu;
            break;
        case ScreenEditor: editor_input(down); break;
        case ScreenModule: module_input(down); break;
        case ScreenLog: {
            const int visible = ROWS - 5;
            const int total = log_total_rows();
            const int bottom = total > visible ? total - visible : 0;
            if ((down & HidNpadButton_AnyUp) && app.log_top > 0)
                app.log_top = app.log_top > 10 ? app.log_top - 10 : 0;
            if ((down & HidNpadButton_AnyDown) && app.log_top < bottom)
                app.log_top = app.log_top + 10 < bottom ? app.log_top + 10 : bottom;
            if (down & HidNpadButton_X)
                load_log();
            if (down & HidNpadButton_B)
                app.screen = ScreenMenu;
            break;
        }
    }
}

int main(void)
{
    PrintConsole *console = consoleInit(NULL);
    if (console && console->windowWidth >= 40 && console->windowHeight >= 20) {
        screen_columns = console->windowWidth;
        screen_rows = console->windowHeight;
    }
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    client_open(&app.client);
    reload();
    draw();
    u64 last_refresh = armGetSystemTick();
    while (appletMainLoop()) {
        padUpdate(&pad);
        const u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus)
            break;
        input(down);
        const u64 now = armGetSystemTick();
        const bool refresh = app.screen == ScreenStatus && now - last_refresh >= armGetSystemTickFreq();
        if (down || refresh) {
            if (refresh)
                last_refresh = now;
            draw();
        }
        svcSleepThread(16 * 1000000LL);
    }
    client_close(&app.client);
    free(app.kaihen_ini);
    clear_log_lines();
    consoleExit(NULL);
    return 0;
}
