// dockperf-ui: DockPerf's frontend, a text console NRO started from hbmenu. Screens: status, the
// games DockPerf has seen and their exceptions, [default], the in-game module and kaihen.ini's
// whitelist, and the log. NRO and game never run together, so a change applies at the game's next
// launch; a kaihen.ini change at the next reboot and Kaihen run.
#include <stdarg.h>
#include <assert.h>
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
#include "ui_strings.h"
#include "ui_bars.h"

#define UI_VERSION "1"
#define SEEN_PATH "sdmc:/kaihen/config/dockperf-seen.ini"
#define KAIHEN_INI_PATH "sdmc:/kaihen/config/kaihen.ini"
#define LOG_PATH "sdmc:/kaihen/logs/dockperf.log"
#define VESPER_ROOT "sdmc:/ns2jb-modloader"
// The console's size in characters, read at start; ROWS excludes the final blank row.
static int screen_columns = 80, screen_rows = 45;
static PrintConsole *ui_console;
static bool allow_footer_row;
#define COLUMNS screen_columns
#define ROWS (screen_rows - 1)

// The module this frontend installs: hook/build/subsdk, bundled by source/module_blob.s.
extern const uint8_t dockperf_module_start[], dockperf_module_end[];

typedef enum { ScreenMenu, ScreenStatus, ScreenGames, ScreenBuilds, ScreenEditor, ScreenModule, ScreenLog } Screen;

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
    int activity_log;
} Editor;

static struct {
    Screen screen;
    int menu_row;
    Client client;
    DockPerfProfile defaults;
    DockPerfGlobal global;
    Game games[GAMES_MAX];
    InstalledProgram installed[INSTALLED_MAX];
    unsigned installed_count;
    unsigned game_count;
    int game_row, game_top;
    uint64_t game_program_id;
    int build_row, build_top;
    Editor editor;
    Screen editor_return_screen;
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

static bool row_warning_enabled(void)
{
    static bool initialized;
    static bool enabled;
    if (!initialized) {
        Config config;
        ConfigReport report;
        config_load(DOCKPERF_CONFIG_PATH, &config, &report);
        enabled = config.global.log_quiet == 0;
        initialized = true;
    }
    return enabled;
}

static unsigned visible_length(const char *text)
{
    unsigned length = 0;
    while (*text && *text != '\n' && *text != '\r') {
        if ((unsigned char)*text == 0x1b) {
            text++;
            while (*text && *text != 'm')
                text++;
            if (*text)
                text++;
        } else {
            if ((unsigned char)*text >= 0x20 && (unsigned char)*text < 0x7f)
                length++;
            else if (*text == '\t')
                length++;
            text++;
        }
    }
    return length;
}

static void copy_visible_range(char *out, size_t size, const char *text,
                               unsigned start, unsigned count)
{
    unsigned visible = 0;
    size_t used = 0;
    char style[32] = "";
    const unsigned end = start + count;
    while (*text && *text != '\n' && *text != '\r') {
        if ((unsigned char)*text == 0x1b) {
            const char *escape = text++;
            while (*text && *text != 'm')
                text++;
            if (*text)
                text++;
            const size_t length = (size_t)(text - escape);
            if (visible < start) {
                if (length < sizeof(style)) {
                    memcpy(style, escape, length);
                    style[length] = '\0';
                }
            } else if (visible < end && length < size - used) {
                memcpy(out + used, escape, length);
                used += length;
            }
            continue;
        }
        const unsigned char c = (unsigned char)*text++;
        if (c < 0x20 || c >= 0x7f)
            continue;
        if (visible >= start && visible < end && used + 1 < size)
            out[used++] = (char)c;
        visible++;
        if (visible >= end)
            break;
    }
    if (style[0] && start && used + strlen(style) < size) {
        memmove(out + strlen(style), out, used);
        memcpy(out, style, strlen(style));
        used += strlen(style);
    }
    out[used] = '\0';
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
    const unsigned columns = COLUMNS < 80 ? (unsigned)COLUMNS : 80;
    const int width = columns > 1 ? (int)columns - 1 : 1;
    const unsigned indent = (unsigned)strlen(continuation);
    unsigned column = first_column;
    if (indent_first) {
        for (unsigned i = 0; i < first_column; i++)
            putchar(' ');
    }
    const char *p = text;
    while (*p) {
        if (ui_console && ui_console->cursorY >= screen_rows - 2)
            break;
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

static int ui_selfcheck_rows;
static int ui_selfcheck_max_len;
static int ui_selfcheck_overlaps;

static void fixed_row(bool selected, const char *text)
{
    char row[1024];
    const unsigned columns = COLUMNS < 80 ? (unsigned)COLUMNS : 80;
    const unsigned limit = columns > 1 ? columns - 1 : 1;
    const unsigned indent = 1;
    const unsigned content_limit = limit > indent ? limit - indent : 0;
    const unsigned full_length = visible_length(text);
    ui_selfcheck_rows++;
    if ((int)full_length > ui_selfcheck_max_len)
        ui_selfcheck_max_len = (int)full_length;
    unsigned used = 0;
    static bool warned;
    if (ui_console && ui_console->cursorY >= screen_rows - 2 && !allow_footer_row)
        return;
    if (selected) {
        used = (unsigned)snprintf(row, sizeof(row), " ");
        memcpy(row + used, "\x1b[7m", 4);
        used += 4;
    } else {
        row[0] = ' ';
        used = indent;
    }

    if (full_length > content_limit) {
        const unsigned retained = content_limit > 3 ? content_limit - 3 : 0;
        const unsigned left = retained / 2;
        const unsigned right = retained - left;
        char part[768];
        copy_visible_range(part, sizeof(part), text, 0, left);
        const size_t part_length = strlen(part);
        memcpy(row + used, part, part_length);
        used += (unsigned)part_length;
        if (content_limit >= 3) {
            memcpy(row + used, "\x1b[0m", sizeof("\x1b[0m") - 1);
            used += sizeof("\x1b[0m") - 1;
            memcpy(row + used, "...", 3);
            used += 3;
        }
        if (right) {
            copy_visible_range(part, sizeof(part), text, full_length - right, right);
            const size_t suffix_length = strlen(part);
            memcpy(row + used, part, suffix_length);
            used += (unsigned)suffix_length;
        }
        if (!warned && row_warning_enabled()) {
            fprintf(stderr, "dockperf-ui: warning: console row truncated to %u columns\n", columns);
            warned = true;
        }
    } else {
        copy_visible_range(row + used, sizeof(row) - used, text, 0, full_length);
        used += (unsigned)strlen(row + used);
    }
    memcpy(row + used, "\x1b[0m", sizeof("\x1b[0m"));
    const int before = ui_console ? ui_console->cursorY : -1;
    printf("%s\n", row);
    if (ui_console)
        assert(ui_console->cursorY == before + 1);
}

static void fixed_rowf(bool selected, const char *format, ...)
{
    char text[768];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    fixed_row(selected, text);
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

static const char *mode_display_name(int64_t mode)
{
    return mode == DockPerfMode_Docked ? "Docked" : mode == DockPerfMode_Handheld ? "Handheld" : "System";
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

static void ui_temp_bar(float current_c, float limit_c)
{
    putchar(' ');
    ui_bar_temp(current_c, limit_c, 12);
    ui_put_colored(" |", COL_ACCENT);
    putchar('\n');
}

static void clock_actual(uint32_t hz, bool holding, char *out, unsigned size)
{
    if (!holding && !hz) {
        snprintf(out, size, "%s", ui_str(S_CLOCK_PAUSED));
        return;
    }
    rates_format(hz, out, size);
}

static const char *clock_status(bool holding, uint32_t actual_hz, uint32_t requested_hz)
{
    if (!holding)
        return ui_str(S_CLOCK_PAUSED);
    if (actual_hz < requested_hz && requested_hz - actual_hz > 5000000u)
        return "Reset by system";
    if (!requested_hz)
        return ui_str(S_VALUE_SYSTEM);
    return ui_str(S_CLOCK_ON);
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
    if (!client_get_global(&app.client, &app.global))
        memset(&app.global, 0, sizeof(app.global));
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
    (void)title;
    consoleClear();
    const char *connection = app.client.state == ClientOnline ? "Connected" : "Not connected";
    const bool paused = app.screen == ScreenMenu || app.screen == ScreenEditor ||
                        app.screen == ScreenGames || app.screen == ScreenBuilds ||
                        app.screen == ScreenModule || app.screen == ScreenLog;
    const char *boost = app.client.state != ClientOnline ? "Boost OFF" :
                        paused ? "Boost Paused" : app.global.enabled ? "Boost ON" : "Boost OFF";
    UiColor boost_role = app.client.state != ClientOnline ? COL_BAD :
                         paused ? COL_WARN : app.global.enabled ? COL_GOOD : COL_BAD;
    char title_row[256];
    title_row[0] = '\0';
    ui_append_colored(title_row, sizeof(title_row), "DockPerf 1.0", COL_TITLE);
    ui_append_colored(title_row, sizeof(title_row), " - ", COL_NEUTRAL);
    ui_append_colored(title_row, sizeof(title_row), connection,
                      app.client.state == ClientOnline ? COL_GOOD : COL_BAD);
    ui_append_colored(title_row, sizeof(title_row), " - ", COL_NEUTRAL);
    ui_append_colored(title_row, sizeof(title_row), boost, boost_role);
    fixed_row(false, title_row);
    char separator[80];
    const unsigned columns = COLUMNS < 80 ? (unsigned)COLUMNS : 80;
    const unsigned length = columns > 3 ? columns - 3 : 1;
    memset(separator, '-', length);
    separator[length] = '\0';
    fixed_row(false, separator);
}

// Keep the combined context and keys on the reserved row above the final blank row.
static void footer(const char *keys)
{
    char controls[512];
    if (ui_console) {
        ui_console->cursorX = 0;
        ui_console->cursorY = screen_rows - 2;
    }
    controls[0] = '\0';
    if (app.message[0]) {
        ui_append_colored(controls, sizeof(controls), app.message, COL_WARN);
        ui_append_colored(controls, sizeof(controls), "  ", COL_NEUTRAL);
    }
    ui_append_colored(controls, sizeof(controls), keys, COL_TITLE);
    ui_append_colored(controls, sizeof(controls), "   + exit", COL_TITLE);
    allow_footer_row = true;
    fixed_row(false, controls);
    allow_footer_row = false;
}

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
    ui_append_colored(pill, sizeof(pill), "Boost: ", COL_LABEL);
    ui_append_colored(pill, sizeof(pill),
                      s.flags & DockPerfStatus_Holding ? "ON" : "Paused",
                      s.flags & DockPerfStatus_Holding ? COL_GOOD : COL_WARN);
    ui_append_colored(pill, sizeof(pill), "   ", COL_NEUTRAL);
    ui_append_colored(pill, sizeof(pill), "Temp: ", COL_LABEL);
    char temp_text[64];
    snprintf(temp_text, sizeof(temp_text), "%d C ",
             s.soc_mc == INT32_MIN ? 0 : s.soc_mc / 1000);
    ui_append_colored(pill, sizeof(pill), temp_text, COL_LABEL);
    const char *temp_state = s.soc_mc == INT32_MIN ? "Unknown" :
                             s.soc_mc / 1000 >= s.soc_limit_mc / 1000 ? "Too hot" :
                             s.soc_mc / 1000 >= s.soc_limit_mc / 1000 - 10 ? "Warm" : "Safe";
    UiColor temp_role = s.soc_mc == INT32_MIN ? COL_NEUTRAL :
                        s.soc_mc / 1000 >= s.soc_limit_mc / 1000 ? COL_BAD :
                        s.soc_mc / 1000 >= s.soc_limit_mc / 1000 - 10 ? COL_WARN : COL_GOOD;
    ui_append_colored(pill, sizeof(pill), temp_state, temp_role);
    ui_append_colored(pill, sizeof(pill), "   ", COL_NEUTRAL);
    ui_append_colored(pill, sizeof(pill), "Game: ", COL_LABEL);
    ui_append_colored(pill, sizeof(pill), game_label, COL_LABEL);
    fixed_row(false, pill);
    char border[64];
    border[0] = '\0';
    ui_append_colored(border, sizeof(border), "+-- ", COL_ACCENT);
    ui_append_colored(border, sizeof(border), "[ SYSTEM ]", COL_TITLE);
    ui_append_colored(border, sizeof(border), " ---------------------+", COL_ACCENT);
    fixed_row(false, border);
    char power[128];
    power[0] = '\0';
    ui_append_colored(power, sizeof(power), "  ", COL_LABEL);
    ui_append_colored(power, sizeof(power), "Power", COL_LABEL);
    ui_append_colored(power, sizeof(power), " : ", COL_ACCENT);
    ui_append_colored(power, sizeof(power),
                      s.flags & DockPerfStatus_Plugged ? "Plugged in" : "On battery",
                      s.flags & DockPerfStatus_Plugged ? COL_GOOD : COL_WARN);
    ui_append_colored(power, sizeof(power), " |", COL_ACCENT);
    fixed_row(false, power);
    if (s.soc_mc != INT32_MIN) {
        const float temp = s.soc_mc / 1000.0f;
        ui_temp_bar(temp, s.soc_limit_mc / 1000.0f);
    } else {
        const float limit = s.soc_limit_mc / 1000.0f;
        char unknown[256];
        unknown[0] = '\0';
        ui_append_colored(unknown, sizeof(unknown), "  Temp", COL_LABEL);
        ui_append_colored(unknown, sizeof(unknown), " : ", COL_ACCENT);
        ui_append_colored(unknown, sizeof(unknown), "Unknown", COL_NEUTRAL);
        ui_append_colored(unknown, sizeof(unknown), "   ", COL_NEUTRAL);
        if (limit <= 0.0f)
            ui_append_colored(unknown, sizeof(unknown), "Limit: N/A", COL_WARN);
        else {
            char limit_text[32];
            snprintf(limit_text, sizeof(limit_text), "Limit: %.1f C  Safe", limit);
            ui_append_colored(unknown, sizeof(unknown), limit_text, COL_GOOD);
        }
        ui_append_colored(unknown, sizeof(unknown), " |", COL_ACCENT);
        fixed_row(false, unknown);
    }
    char boost[128];
    boost[0] = '\0';
    ui_append_colored(boost, sizeof(boost), "  Boost", COL_LABEL);
    ui_append_colored(boost, sizeof(boost), " : ", COL_ACCENT);
    ui_append_colored(boost, sizeof(boost),
                      s.flags & DockPerfStatus_Holding ? "ON" : "Paused",
                      s.flags & DockPerfStatus_Holding ? COL_GOOD : COL_WARN);
    ui_append_colored(boost, sizeof(boost), " |", COL_ACCENT);
    fixed_row(false, boost);
    const bool hold_active = (s.flags & DockPerfStatus_Holding) != 0;
    char support[160];
    support[0] = '\0';
    ui_append_colored(support, sizeof(support), "  Game support", COL_LABEL);
    ui_append_colored(support, sizeof(support), " : ", COL_ACCENT);
    if (s.flags & DockPerfStatus_Module)
        ui_append_colored(support, sizeof(support), "Active", COL_GOOD);
    else if (hold_active)
        ui_append_colored(support, sizeof(support), "Inactive", COL_BAD);
    else
        ui_append_colored(support, sizeof(support), "Not active (menu took over)", COL_BAD);
    ui_append_colored(support, sizeof(support), " |", COL_ACCENT);
    fixed_row(false, support);
    char bottom[64];
    bottom[0] = '\0';
    ui_append_colored(bottom, sizeof(bottom), "+------------------------------------+", COL_ACCENT);
    fixed_row(false, bottom);

    printf("\n");
    char game_section[128];
    game_section[0] = '\0';
    ui_append_colored(game_section, sizeof(game_section), "[ FOREGROUND GAME ]", COL_TITLE);
    fixed_row(false, game_section);
    char id[33], pid[24], cpu[24], gpu[24], mem[24];
    short_id(s.build_id, DOCKPERF_BUILD_ID_SIZE, id, sizeof(id));
    snprintf(pid, sizeof(pid), "%016llX", (unsigned long long)s.program_id);
    const int game = find_game(s.build_id);
    char label[GAME_NAME_SIZE] = "Name unavailable";
    if (game >= 0)
        games_label(&app.games[game], label, sizeof(label));
    char foreground_row[256];
    foreground_row[0] = '\0';
    ui_append_colored(foreground_row, sizeof(foreground_row), "  Title", COL_LABEL);
    ui_append_colored(foreground_row, sizeof(foreground_row), " : ", COL_ACCENT);
    ui_append_colored(foreground_row, sizeof(foreground_row), label, COL_LABEL);
    fixed_row(false, foreground_row);
    foreground_row[0] = '\0';
    ui_append_colored(foreground_row, sizeof(foreground_row), "  Program ID", COL_LABEL);
    ui_append_colored(foreground_row, sizeof(foreground_row), " : ", COL_ACCENT);
    ui_append_colored(foreground_row, sizeof(foreground_row), pid, COL_LABEL);
    fixed_row(false, foreground_row);
    foreground_row[0] = '\0';
    ui_append_colored(foreground_row, sizeof(foreground_row), "  Build ID", COL_LABEL);
    ui_append_colored(foreground_row, sizeof(foreground_row), " : ", COL_ACCENT);
    ui_append_colored(foreground_row, sizeof(foreground_row), id, COL_LABEL);
    fixed_row(false, foreground_row);
    char preset[256];
    preset[0] = '\0';
    ui_append_colored(preset, sizeof(preset), "  Preset", COL_LABEL);
    ui_append_colored(preset, sizeof(preset), " : ", COL_ACCENT);
    ui_append_colored(preset, sizeof(preset),
                      s.mode == DockPerfMode_Docked ? "Default -> Docked" :
                      s.mode == DockPerfMode_System ? "Default -> system" : "Default -> Handheld",
                      s.mode == DockPerfMode_Docked ? COL_LABEL :
                      s.mode == DockPerfMode_System ? COL_WARN : COL_LABEL);
    fixed_row(false, preset);
    char sees[256];
    sees[0] = '\0';
    ui_append_colored(sees, sizeof(sees), "  Game sees", COL_LABEL);
    ui_append_colored(sees, sizeof(sees), " : ", COL_ACCENT);
    ui_append_colored(sees, sizeof(sees),
                      hold_active ? "Docked, Boosted" : "Handheld (system reset)",
                      hold_active ? COL_GOOD : COL_BAD);
    fixed_row(false, sees);
    printf("\n");
    char clocks_section[128];
    clocks_section[0] = '\0';
    ui_append_colored(clocks_section, sizeof(clocks_section), "[ CLOCKS ]", COL_TITLE);
    fixed_row(false, clocks_section);
    clock_actual(s.cpu_hz, hold_active, cpu, sizeof(cpu));
    clock_actual(s.gpu_hz, hold_active, gpu, sizeof(gpu));
    clock_actual(s.mem_hz, hold_active, mem, sizeof(mem));
    DockPerfProfile requested;
    requested_clocks(&s, &requested);
    char cpu_req[24], gpu_req[24], mem_req[24];
    rates_format(requested.cpu_hz, cpu_req, sizeof(cpu_req));
    rates_format(requested.gpu_hz, gpu_req, sizeof(gpu_req));
    rates_format(requested.mem_hz, mem_req, sizeof(mem_req));
    char header_clock[128];
    header_clock[0] = '\0';
    ui_append_colored(header_clock, sizeof(header_clock), " Domain   Now          Target       Result           Bar", COL_TITLE);
    fixed_row(false, header_clock);

    const struct { const char *domain; const char *now; const char *target; unsigned now_hz; unsigned target_hz; } clock_rows[] = {
        { "CPU", cpu, cpu_req, s.cpu_hz, requested.cpu_hz },
        { "GPU", gpu, gpu_req, s.gpu_hz, requested.gpu_hz },
        { "Memory", mem, mem_req, s.mem_hz, requested.mem_hz },
    };
    for (unsigned i = 0; i < 3; i++) {
        const char *result = i == 0 ? (hold_active ? "ON" : "Normal") :
                             clock_status(hold_active, clock_rows[i].now_hz, clock_rows[i].target_hz);
        UiColor now_role = strcmp(result, "ON") == 0 ? COL_GOOD :
                           strcmp(result, "Paused") == 0 ? COL_WARN :
                           strcmp(result, "Reset by system") == 0 ? COL_BAD : COL_LABEL;
        UiColor result_role = now_role == COL_GOOD ? COL_GOOD :
                              now_role == COL_WARN ? COL_WARN :
                              now_role == COL_BAD ? COL_BAD : COL_LABEL;
        putchar(' ');
        char padded[32];
        snprintf(padded, sizeof(padded), "%-10s", clock_rows[i].domain);
        ui_put_colored(padded, COL_LABEL);
        snprintf(padded, sizeof(padded), "%-12s", clock_rows[i].now);
        ui_put_colored(padded, now_role);
        snprintf(padded, sizeof(padded), "%-12s",
                 strcmp(clock_rows[i].target, "system") == 0 ? "system" : clock_rows[i].target);
        ui_put_colored(padded, strcmp(clock_rows[i].target, "system") == 0 ? COL_NEUTRAL : COL_LABEL);
        snprintf(padded, sizeof(padded), "%-18s", result);
        ui_put_colored(padded, result_role);
        ui_bar_clock(clock_rows[i].now_hz / 1000000u,
                     clock_rows[i].target_hz / 1000000u, 10);
        putchar('\n');
    }
    if (hold_active) {
        char hold[128];
        hold[0] = '\0';
        ui_append_colored(hold, sizeof(hold), "[ HOLD ACTIVE ] Boost is on.", COL_GOOD);
        fixed_row(false, hold);
    } else {
        char paused[256];
        paused[0] = '\0';
        ui_append_colored(paused, sizeof(paused),
                          "[ BOOST PAUSED ] Menu is open - boost resumes when you return.", COL_WARN);
        fixed_row(false, paused);
    }
    if (s.flags & DockPerfStatus_Hot)
    {
        char hot[256];
        hot[0] = '\0';
        ui_append_colored(hot, sizeof(hot),
                          "[ ! ] Temperature safety cutoff active. Clocks released.", COL_WARN);
        fixed_row(false, hot);
    }
    fixed_row(false, "");
    fixed_rowf(false, "%s; %u lines lost",
               log.enabled ? ui_str(S_LOG_ON) : ui_str(S_LOG_OFF), (unsigned)log.lost);
    footer("B back   (status refreshes every second)");
}

static int game_groups(GameEntry *grouped);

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

static int game_groups(GameEntry *grouped)
{
    int count = 0;
    for (unsigned i = 0; i < app.game_count; i++) {
        grouped[count].program_id = app.games[i].program_id;
        memcpy(grouped[count].build_id, app.games[i].build_id, DOCKPERF_BUILD_ID_SIZE);
        grouped[count].module_allowed =
            app.kaihen_ini_readable && kaihen_ini_attaches(app.kaihen_ini, app.games[i].program_id);
        grouped[count].extra_builds = 0;
        games_label(&app.games[i], grouped[count].title, sizeof(grouped[count].title));
        count++;
    }
    return ui_group_games(grouped, count);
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
    footer("Up/Down select build   A edit   B back");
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
        snprintf(out, size, "%.40s (+%u variants)", first, found - 1);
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
    header(ui_str(S_SCREEN_SUPPORT));
    fixed_row(false, "");
    char section[128];
    section[0] = '\0';
    ui_append_colored(section, sizeof(section), "[ MODULE STATUS ]", COL_TITLE);
    fixed_row(false, section);
    fixed_row(false, "");
    char module_status[128];
    module_status[0] = '\0';
    ui_append_colored(module_status, sizeof(module_status), "  DockPerf Module", COL_LABEL);
    ui_append_colored(module_status, sizeof(module_status), " : ", COL_ACCENT);
    const char *module_text = app.module.state == ModuleCurrent ? "INSTALLED (Active)" :
                              app.module.state == ModuleMissing ? "NOT INSTALLED" : "UPDATE AVAILABLE";
    ui_append_colored(module_status, sizeof(module_status), module_text,
                      app.module.state == ModuleCurrent ? COL_GOOD :
                      app.module.state == ModuleMissing ? COL_BAD : COL_WARN);
    fixed_row(false, module_status);
    fixed_row(false, "");
    char original[128];
    original[0] = '\0';
    ui_append_colored(original, sizeof(original), "  Original kaiHEN", COL_LABEL);
    ui_append_colored(original, sizeof(original), " : ", COL_ACCENT);
    ui_append_colored(original, sizeof(original),
                      app.module.backup ? "SAVED (Restorable)" : "NOT SAVED",
                      app.module.backup ? COL_GOOD : COL_BAD);
    fixed_row(false, original);
    fixed_row(false, "");
    const int global = kaihen_ini_global_attach(app.kaihen_ini);
    char access[160];
    access[0] = '\0';
    ui_append_colored(access, sizeof(access), "  Global Access", COL_LABEL);
    ui_append_colored(access, sizeof(access), " : ", COL_ACCENT);
    if (!app.kaihen_ini_readable)
        ui_append_colored(access, sizeof(access), "UNKNOWN", COL_WARN);
    else
        ui_append_colored(access, sizeof(access), global ? ui_str(S_SUPPORT_ACCESS_ON) :
                          ui_str(S_SUPPORT_ACCESS_OFF), global ? COL_WARN : COL_NEUTRAL);
    fixed_row(false, access);
    fixed_row(false, "");
    section[0] = '\0';
    ui_append_colored(section, sizeof(section), "[ Setup ]", COL_TITLE);
    fixed_row(false, section);
    fixed_row(false, "");
    fixed_row(app.module_row == 0, ui_str(S_ACTION_ENABLE));
    fixed_row(app.module_row == 1, ui_str(S_ACTION_UNDO));

    fixed_row(false, "");
    section[0] = '\0';
    ui_append_colored(section, sizeof(section), "[ Approved games ]", COL_TITLE);
    fixed_row(false, section);
    fixed_row(false, "");
    static uint64_t ids[CANDIDATES_MAX];
    const unsigned count = whitelist_candidates(ids, CANDIDATES_MAX);
    if (!count)
        wrapped_text("No eligible Switch 2 games found.", "  ", 2);
    const int fixed_rows = 15;
    const int rows_for_hosts = (screen_rows - 5 - fixed_rows) / 2;
    const int visible = rows_for_hosts > 0 ? rows_for_hosts : 0;
    const int selected = app.module_row - MODULE_ACTIONS;
    if (visible > 0) {
        if (selected >= 0 && selected < app.module_top)
            app.module_top = selected;
        if (selected >= app.module_top + visible)
            app.module_top = selected - visible + 1;
    }
    if (count && !visible)
        fixed_row(false, "Console too short to show whitelist entries.");
    for (unsigned i = (unsigned)app.module_top; i < count && i < (unsigned)app.module_top + visible; i++) {
        const int own = app.kaihen_ini_readable ? kaihen_ini_game_attach(app.kaihen_ini, ids[i]) : -1;
        char label[128];
        program_label(ids[i], label, sizeof(label));
        const char *check = own == 1 ? "[x]" : "[ ]";
        const char *state = own == 1 ? ui_str(S_APPROVED_YES) : own == 0 ? ui_str(S_APPROVED_NO) : "Unknown";
        char host_row[256];
        host_row[0] = '\0';
        ui_append_colored(host_row, sizeof(host_row), "  Host", COL_LABEL);
        ui_append_colored(host_row, sizeof(host_row), ": ", COL_ACCENT);
        char host[128];
        snprintf(host, sizeof(host), "%016llX", (unsigned long long)ids[i]);
        ui_append_colored(host_row, sizeof(host_row), host, COL_LABEL);
        ui_append_colored(host_row, sizeof(host_row), " ", COL_LABEL);
        ui_append_colored(host_row, sizeof(host_row), label, COL_LABEL);
        fixed_row(false, host_row);
        char whitelist_row[128];
        whitelist_row[0] = '\0';
        ui_append_colored(whitelist_row, sizeof(whitelist_row), "    ", COL_LABEL);
        ui_append_colored(whitelist_row, sizeof(whitelist_row), check,
                          own == 1 ? COL_GOOD : own == 0 ? COL_BAD : COL_WARN);
        ui_append_colored(whitelist_row, sizeof(whitelist_row), " ", COL_LABEL);
        ui_append_colored(whitelist_row, sizeof(whitelist_row), state,
                          own == 1 ? COL_GOOD : own == 0 ? COL_BAD : COL_NEUTRAL);
        fixed_row(app.module_row == (int)(MODULE_ACTIONS + i), whitelist_row);
    }
    if (count && visible)
        fixed_rowf(false, "Showing %u-%u of %u", (unsigned)app.module_top + 1,
                   (unsigned)app.module_top + (count - (unsigned)app.module_top < (unsigned)visible ?
                                                 count - (unsigned)app.module_top : (unsigned)visible), count);
    wrapped_text(ui_str(S_SUPPORT_REBOOT_NOTE), "  ", 2);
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
    app.log_top = app.log_count > (unsigned)visible ? app.log_count - (unsigned)visible : 0;
}

static void compact_log_line(const char *line, char *out, unsigned size)
{
    unsigned t_ms = 0;
    const char *t = strstr(line, "t_ms=");
    if (t)
        t_ms = (unsigned)strtoull(t + 5, NULL, 10);
    const unsigned seconds = (t_ms / 1000u) % 86400u;
    const unsigned hh = seconds / 3600u, mm = (seconds / 60u) % 60u, ss = seconds % 60u;
    char message[256] = "";
    if (strstr(line, "[WARN] GPU overridden"))
        snprintf(message, sizeof(message), "System reset GPU -> 561 MHz");
    else if (strstr(line, "hold_event=start"))
        snprintf(message, sizeof(message), "Game start");
    else if (strstr(line, "gpu_apply_observed_hz=")) {
        uint32_t gpu = 0;
        const char *gpu_field = strstr(line, "gpu_apply_observed_hz=");
        if (gpu_field)
            gpu = (uint32_t)strtoull(gpu_field + strlen("gpu_apply_observed_hz="), NULL, 10);
        snprintf(message, sizeof(message), "Boost ON    GPU %u MHz",
                 gpu ? gpu / 1000000u : 0u);
    } else if (strstr(line, " temp_c=")) {
        int temp = 0;
        const char *temp_field = strstr(line, "temp_c=");
        if (temp_field)
            temp = (int)strtol(temp_field + 7, NULL, 10);
        snprintf(message, sizeof(message), "Temp %d C", temp);
    } else {
        snprintf(message, sizeof(message), "%.120s", line);
    }
    snprintf(out, size, "%02u:%02u:%02u  %s", hh, mm, ss, message);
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

static void draw(void)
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
            if (count && (down & HidNpadButton_A)) {
                int row = 0;
                for (unsigned i = 0; i < app.game_count; i++) {
                    if (app.games[i].program_id == app.game_program_id && row++ == app.build_row) {
                        open_editor((int)i);
                        break;
                    }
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

int main(void)
{
    ui_console = consoleInit(NULL);
    if (ui_console && ui_console->windowWidth >= 40 && ui_console->windowHeight >= 20) {
        screen_columns = ui_console->windowWidth;
        screen_rows = ui_console->windowHeight;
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
        const u64 interval = app.screen == ScreenStatus ? armGetSystemTickFreq() :
                             5 * armGetSystemTickFreq();
        const bool refresh = now - last_refresh >= interval;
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
