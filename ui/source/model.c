// Data behind the screens: files, profiles, the game list and the log.
#include "app.h"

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
bool write_text(const char *path, const char *text)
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
    return mode == DockPerfMode_Docked ? "docked" :
           mode == DockPerfMode_Handheld ? "handheld" :
           mode == DockPerfMode_HandheldPlus ? "handheld+" : "system";
}

void field_text(int field, int64_t value, char *out, unsigned size)
{
    switch (field) {
        case FieldMode: snprintf(out, size, "%s", mode_name(value)); break;
        case FieldNotify: snprintf(out, size, "%s", value ? "on" : "off"); break;
        default: rates_format((uint32_t)value, out, size); break;
    }
}

int64_t profile_field(const DockPerfProfile *profile, int field)
{
    switch (field) {
        case FieldMode: return profile->mode;
        case FieldNotify: return profile->notify;
        case FieldCpu: return profile->cpu_hz;
        case FieldGpu: return profile->gpu_hz;
        default: return profile->mem_hz;
    }
}

const uint32_t field_bit[FieldCount] = {
    DockPerfField_Mode, DockPerfField_Notify, DockPerfField_Cpu, DockPerfField_Gpu, DockPerfField_Mem,
};

int find_game(const uint8_t *build_id)
{
    for (unsigned i = 0; i < app.game_count; i++) {
        if (!memcmp(app.games[i].build_id, build_id, DOCKPERF_BUILD_ID_SIZE))
            return (int)i;
    }
    return -1;
}

DockPerfKey build_key(const Game *game)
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

void requested_clocks(const DockPerfStatus *status, DockPerfProfile *out)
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

void clock_actual(uint32_t hz, bool holding, char *out, unsigned size)
{
    if (!holding && !hz) {
        snprintf(out, size, "%s", ui_str(S_CLOCK_PAUSED));
        return;
    }
    rates_format(hz, out, size);
}

const char *clock_status(bool holding, uint32_t actual_hz, uint32_t requested_hz)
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

void reload(void)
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

int game_groups(GameEntry *grouped)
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

bool delete_seen_build(const uint8_t *build_id)
{
    char target_hex[DOCKPERF_BUILD_ID_SIZE * 2 + 1], section[80];
    hex(build_id, DOCKPERF_BUILD_ID_SIZE, target_hex);
    snprintf(section, sizeof(section), "[build.%s]", target_hex);

    char *ini = read_text(SEEN_PATH);
    if (!ini)
        return false;
    char *out = malloc(strlen(ini) + 1);
    if (!out) {
        free(ini);
        return false;
    }

    size_t used = 0;
    bool skip = false;
    for (const char *p = ini; *p; ) {
        const char *eol = strchr(p, '\n');
        const size_t line_len = eol ? (size_t)(eol - p + 1) : strlen(p);
        if (p[0] == '[') {
            char hdr[80];
            size_t n = line_len < sizeof(hdr) - 1 ? line_len : sizeof(hdr) - 1;
            memcpy(hdr, p, n);
            while (n > 0 && (hdr[n - 1] == '\n' || hdr[n - 1] == '\r' || hdr[n - 1] == ' '))
                n--;
            hdr[n] = '\0';
            skip = strcasecmp(hdr, section) == 0;
        }
        if (!skip) {
            memcpy(out + used, p, line_len);
            used += line_len;
        }
        p += line_len;
    }
    out[used] = '\0';

    const bool ok = write_text(SEEN_PATH, out);
    free(out);
    free(ini);
    if (ok) {
        DockPerfKey key = { .kind = DockPerfKey_Build };
        memcpy(key.key, build_id, DOCKPERF_BUILD_ID_SIZE);
        client_delete_profile(&app.client, &key);
        reload();
    }
    return ok;
}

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
unsigned whitelist_candidates(uint64_t *out, unsigned max)
{
    unsigned count = kaihen_ini_attached_games(app.kaihen_ini, out, max);
    for (unsigned g = 0; g < app.game_count; g++)
        add_candidate(out, &count, max, app.games[g].program_id);
    for (unsigned i = 0; i < app.installed_count; i++)
        add_candidate(out, &count, max, app.installed[i].program_id);
    return count;
}

// The games seen under a program ID: the first one's name, and how many more there are.
void program_label(uint64_t id, char *out, unsigned size)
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

static int log_line_rows(const char *line)
{
    const int width = COLUMNS > 3 ? COLUMNS - 3 : 1;
    const int length = (int)strlen(line);
    return length ? (length + width - 1) / width : 1;
}

int log_total_rows(void)
{
    int rows = 0;
    for (unsigned i = 0; i < app.log_count; i++)
        rows += log_line_rows(app.log_lines[i]);
    return rows;
}

void clear_log_lines(void)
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

void load_log(void)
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

void compact_log_line(const char *line, char *out, unsigned size)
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
