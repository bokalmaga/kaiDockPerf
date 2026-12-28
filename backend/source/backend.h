// Types, shared state and the functions the backend's source files share.
#pragma once

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <switch.h>
#include <kaihen.h>
#include <kaihen/plugin.h>

#include "config.h"
#include "hold.h"
#include "apm_boost.h"
#include "logsink.h"
#include "policy.h"
#include "seen.h"

#define BACKEND_VERSION 1
#define CONFIG_PATH "sdmc:/kaihen/config/dockperf.ini"
#define SEEN_PATH "sdmc:/kaihen/config/dockperf-seen.ini"
#define LOG_PATH "sdmc:/kaihen/logs/dockperf.log"
#define NO_APPLICATION_RESULT 0x20f
#define MAX_MODULES 16

enum { FocusWindow = 64 };
// svcSetHeapSize takes only multiples of 2 MiB; any other size aborts the plugin before main, so it
// never registers mig:usr and Kaihen's bootstrap waits for it until the launch times out.
#define HEAP_SIZE 0x200000

typedef struct {
    Result result;
    bool open;
} Connection;

typedef struct {
    Connection firmware, pdm, psm, apm, clocks, ts, soc_sensor;
    TsSession soc_session;
    Result ro_rc; // the last ro:dmnt open, so that a failure is logged once
    ClkrstSession clock_session[ClockCount];
    Connection clock[ClockCount];
} Services;

// One launch of a game, as the main loop and the IPC handler both see it.
typedef struct {
    u64 pid;
    u64 program_id;
    u8 build_id[DOCKPERF_BUILD_ID_SIZE]; // from ldr:dmnt
    u8 module_build_id[DOCKPERF_BUILD_ID_SIZE];
    Result ldr_rc;
    bool identified;   // ldr:dmnt answered
    bool registered;   // the module registered
    u64 mailbox;
    u32 module_version;
    ReportState report;
    DockPerfMailboxCommand command; // what the module should report now
    bool report_pending;            // the module sent a report the log has not shown
    DockPerfModuleReport module_report;
    bool registration_logged;
} Launch;

// State shared by the main loop and the IPC worker thread.
typedef struct {
    Mutex lock;
    Config config;
    bool config_dirty;
    DockPerfStatus status;
    RateTable rates[ClockCount];
    Launch launch;
    // The last sample's inputs, for the module's decision at launch.
    bool plugged, real_known, real_docked, hot;
    u64 log_size;       // published after each log write
    unsigned log_lost;
    Services *services;
} Shared;
//----------------------------------------------------------------------------- the module's mailbox
typedef struct {
Handle process;
u64 pid;
Result process_rc;
u32 written_seq;
Result write_rc;
DockPerfMailbox last; // the telemetry last logged
bool last_valid;
Result read_rc;
    uint32_t live_focus; // the game's focus state while its calls advance, else 0
} MailboxLink;

//----------------------------------------------------------------------------- shared between files

extern const Result ResultBadInput;
extern const Result ResultNotFound;
extern const Result ResultIo;
void connect_service(Connection *connection, Result (*initialize)(void), const char *name, FILE *log,
                            u64 elapsed_ms);
Result initialize_firmware(void);
void connect_clocks(Services *services);
uint32_t clock_get(void *context, int clock, uint32_t *hz);
uint32_t clock_set(void *context, int clock, uint32_t hz);
void log_rates(FILE *log, Services *services, int clock, RateTable *last, u64 elapsed_ms);
bool read_focus(FILE *log, const Services *services, u64 program_id, s32 since);
s32 read_event_mark(const Services *services);
u64 read_pdm_application(const Services *services, bool *out_in_focus);
bool read_power(FILE *log, const Connection *psm);
s32 read_temperature(FILE *log, Services *services, u64 elapsed_ms);
void format_id(char *out, const u8 *id, size_t bytes);
void identify(FILE *log, Launch *launch, u64 elapsed_ms);
const u8 *launch_build_id(const Launch *launch, const TestConfig *test);
bool set_command(Launch *launch, u8 op, u8 perf, u8 notify);
void begin_launch(Launch *launch, u64 pid);
Result handle_command(u32 command, const void *input, size_t input_size, void *output,
size_t *output_size, void *context);
void mailbox_close(MailboxLink *link);
bool mailbox_sync(FILE *line, Services *services, MailboxLink *link, const Launch *launch, bool poll);
extern Shared shared;
