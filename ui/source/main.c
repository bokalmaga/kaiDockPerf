// DockPerf frontend: shared state and the main loop.
#include "app.h"

// The console's size in characters, read at start; ROWS excludes the final blank row.
int screen_columns = 80, screen_rows = 45;
PrintConsole *ui_console;
bool allow_footer_row;

App app;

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
