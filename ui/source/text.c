// Console text: wrapping, fixed-width rows, and the header and footer every screen uses.
#include "app.h"

//----------------------------------------------------------------------------- helpers

void say(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(app.message, sizeof(app.message), format, args);
    va_end(args);
}

void hex(const uint8_t *bytes, unsigned size, char *out)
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

void short_id(const uint8_t *bytes, unsigned size, char *out, unsigned out_size)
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

void wrapped_text(const char *text, const char *continuation, unsigned first_column)
{
    wrap_text(text, continuation, first_column, true);
}

int ui_selfcheck_rows;
int ui_selfcheck_max_len;
int ui_selfcheck_overlaps;

void fixed_row(bool selected, const char *text)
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

void fixed_rowf(bool selected, const char *format, ...)
{
    char text[768];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    fixed_row(selected, text);
}

//----------------------------------------------------------------------------- drawing

void header(const char *title)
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
void footer(const char *keys)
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

void section_row(const char *title)
{
    char buf[128];
    buf[0] = '\0';
    ui_append_colored(buf, sizeof(buf), title, COL_TITLE);
    fixed_row(false, buf);
}

void aligned_row(bool selected, const char *left, UiColor lcol, const char *right, UiColor rcol)
{
    char row[512], spaces[80];
    row[0] = '\0';
    int pad = 76 - (int)visible_length(left) - (int)visible_length(right);
    if (pad < 2) pad = 2;
    if (pad >= (int)sizeof(spaces)) pad = (int)sizeof(spaces) - 1;
    memset(spaces, ' ', (size_t)pad);
    spaces[pad] = '\0';

    ui_append_colored(row, sizeof(row), left, lcol);
    ui_append_colored(row, sizeof(row), spaces, COL_LABEL);
    ui_append_colored(row, sizeof(row), right, rcol);
    fixed_row(selected, row);
}

void kv_row(const char *key, const char *val, UiColor vcol)
{
    char left[128];
    snprintf(left, sizeof(left), "  %s", key);
    aligned_row(false, left, COL_LABEL, val, vcol);
}
