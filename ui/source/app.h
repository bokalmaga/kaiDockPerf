// Types, shared state and the functions the frontend's source files share.
#pragma once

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

#define SEEN_PATH "sdmc:/kaihen/config/dockperf-seen.ini"
#define KAIHEN_INI_PATH "sdmc:/kaihen/config/kaihen.ini"
#define LOG_PATH "sdmc:/kaihen/logs/dockperf.log"
#define VESPER_ROOT "sdmc:/ns2jb-modloader"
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

#define CANDIDATES_MAX (KAIHEN_INI_MAX_GAMES + GAMES_MAX + INSTALLED_MAX)

#define MODULE_ACTIONS 2

//----------------------------------------------------------------------------- shared between files

void say(const char *format, ...);
void hex(const uint8_t *bytes, unsigned size, char *out);
void short_id(const uint8_t *bytes, unsigned size, char *out, unsigned out_size);
void wrapped_text(const char *text, const char *continuation, unsigned first_column);
extern int ui_selfcheck_rows;
extern int ui_selfcheck_max_len;
extern int ui_selfcheck_overlaps;
void fixed_row(bool selected, const char *text);
void fixed_rowf(bool selected, const char *format, ...);
void header(const char *title);
void footer(const char *keys);
void section_row(const char *title);
void aligned_row(bool selected, const char *left, UiColor lcol, const char *right, UiColor rcol);
void kv_row(const char *key, const char *val, UiColor vcol);
bool write_text(const char *path, const char *text);
void field_text(int field, int64_t value, char *out, unsigned size);
int64_t profile_field(const DockPerfProfile *profile, int field);
extern const uint32_t field_bit[FieldCount];
int find_game(const uint8_t *build_id);
DockPerfKey build_key(const Game *game);
void requested_clocks(const DockPerfStatus *status, DockPerfProfile *out);
void clock_actual(uint32_t hz, bool holding, char *out, unsigned size);
const char *clock_status(bool holding, uint32_t actual_hz, uint32_t requested_hz);
void reload(void);
int game_groups(GameEntry *grouped);
bool delete_seen_build(const uint8_t *build_id);
unsigned whitelist_candidates(uint64_t *out, unsigned max);
void program_label(uint64_t id, char *out, unsigned size);
int log_total_rows(void);
void clear_log_lines(void);
void load_log(void);
void compact_log_line(const char *line, char *out, unsigned size);
void draw(void);
void input(u64 down);
extern int screen_columns, screen_rows;
extern PrintConsole *ui_console;
extern bool allow_footer_row;
typedef struct {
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
} App;
extern App app;
