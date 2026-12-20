    const unsigned indent = 2;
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
        used = (unsigned)snprintf(row, sizeof(row), "  ");
        memcpy(row + used, "\x1b[7;1m", 6);
        used += 6;
    } else {
        row[0] = ' ';
        row[1] = ' ';
        used = indent;
    }
