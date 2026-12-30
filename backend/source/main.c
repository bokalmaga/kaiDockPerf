// DockPerf's backend: a resident Kaihen plugin. It reads power, focus, temperature and clocks
// each sample, holds the profile's clocks in plugged handheld play, tells the in-game module what
// mode to report, keeps dockperf.ini and the log, and serves the frontend and the module over IPC.
//
// Replacing this plugin needs a reboot and a Kaihen run, which often fails. So it never exits,
// every alternative the tests may need is chosen from dockperf.ini, and a failed service call is
// logged and retried, never fatal.
#include "backend.h"

u32 __nx_applet_type = AppletType_None;
_Static_assert(HEAP_SIZE % 0x200000 == 0, "the heap size must be a multiple of 2 MiB");
size_t __nx_heap_size = HEAP_SIZE;

void __appInit(void) {}
void __appExit(void) {}

Shared shared;
//----------------------------------------------------------------------------- the main loop
static void log_config(FILE *log, const Config *config, const ConfigReport *report, u64 elapsed_ms)
{
    const DockPerfGlobal *g = &config->global;
    const DockPerfProfile *d = &config->defaults;
    const TestConfig *t = &config->test;
    fprintf(log,
            "t_ms=%" PRIu64 " config=%s bad_sections=%u first_bad_line=%u unknown_keys=%u from_temp=%d"
            " enabled=%u log=%u diag=%u interval_ms=%" PRIu32 " soc_limit_c=%" PRIu32 " soc_resume_c=%" PRIu32
            " log_heartbeat_ms=%" PRIu32 " log_quiet=%u log_file=%u"
            " force_gpu_lock=%u gpu_lock_retry_ms=%" PRIu32 " gpu_lock_max_retries=%" PRIu32
            " default_mode=%s cpu_hz=%" PRIu32 " gpu_hz=%" PRIu32 " mem_hz=%" PRIu32 " notify=%u exceptions=%u"
            " test_hook=%u test_method=%u test_spoof_op=%u test_spoof_perf=%u test_inject=%u test_poll=%u"
            " test_identify_module=%u test_force=%u\n",
            (uint64_t)elapsed_ms,
            report->status > 0 ? "loaded" : report->status == 0 ? "defaults" : "unreadable_defaults",
            report->bad_sections, report->first_bad_line, report->unknown_keys, report->from_temp, g->enabled,
            g->log, g->diag, g->interval_ms, g->soc_limit_c, g->soc_resume_c,
            g->log_heartbeat_ms, g->log_quiet, g->log_file, g->force_gpu_lock, g->gpu_lock_retry_ms,
            g->gpu_lock_max_retries, config_mode_name(d->mode),
            d->cpu_hz, d->gpu_hz, d->mem_hz, d->notify, config->exception_count, t->hook, t->hook_method,
            t->spoof_op, t->spoof_perf, t->inject, t->poll, t->identify_module, t->force);
    for (unsigned i = 0; i < config->exception_count; i++) {
        const DockPerfProfile *p = &config->exceptions[i];
        char name[64];
        config_format_key(&p->key, name, sizeof(name));
        fprintf(log, "t_ms=%" PRIu64 " exception=%s set=0x%02" PRIx32 " mode=%s cpu_hz=%" PRIu32 " gpu_hz=%" PRIu32
                " mem_hz=%" PRIu32 " notify=%u\n",
                (uint64_t)elapsed_ms, name, p->set_mask, config_mode_name(p->mode), p->cpu_hz, p->gpu_hz,
                p->mem_hz, p->notify);
    }
}
static bool config_changed(const Config *a, const ConfigReport *ra, const Config *b, const ConfigReport *rb)
{
    return memcmp(a, b, sizeof(*a)) || ra->status != rb->status || ra->bad_sections != rb->bad_sections ||
            ra->unknown_keys != rb->unknown_keys || ra->first_bad_line != rb->first_bad_line;
}
static void save_seen(const SeenList *seen)
{
    char temp[] = SEEN_PATH ".tmp";
    FILE *file = fopen(temp, "w");
    if (!file)
        return;
    bool ok = seen_write(file, seen);
    ok = fclose(file) == 0 && ok;
    if (ok && (unlink(SEEN_PATH) == 0 || errno == ENOENT))
        rename(temp, SEEN_PATH);
}
static char discard_buffer[16384];
static void run(LogSink *sink, Services *services, Handle exit_event)
{
    FILE *discard = fmemopen(discard_buffer, sizeof(discard_buffer), "w");
    FILE *log = sink->stage;
    fprintf(log, "schema=dockperf1 backend_version=%d protocol=%d\n", BACKEND_VERSION, DOCKPERF_PROTOCOL_VERSION);
    static SeenList seen;
    {
        FILE *file = fopen(SEEN_PATH, "r");
        if (file) {
            seen_parse(file, &seen);
            fclose(file);
        }
    }
    static Config config, previous;
    ConfigReport report = { 0 }, previous_report = { .status = 99 };
    config_defaults(&previous);
    bool logging = true;
    static HoldState hold;
    static MailboxLink link = { .process = INVALID_HANDLE };
    static char line_buffer[8192];
    const ClockIo io = { .get = clock_get, .set = clock_set, .context = services };
    u64 last_line_ms = 0, elapsed_ms = 0, previous_ms = 0;
    u64 last_pid = 0;
    unsigned identify_tries = 0; // failed build ID lookups for this game
    s32 focus_since = -1;        // play events up to here predate this game
    int last_state = -1;
    bool relog = true;
    ApmPerformanceMode rates_mode = ApmPerformanceMode_Invalid;
    bool battery_ok = false, was_on_battery = false;
    bool have_stat = false;
    struct stat last_stat = { 0 };
    const u64 start_tick = armGetSystemTick();
    for (;;) {
        // Only re-read and re-parse dockperf.ini from SD when the file changed on disk or IPC marked it dirty.
        struct stat st;
        const bool stat_ok = stat(CONFIG_PATH, &st) == 0;
        const bool file_changed = !have_stat || stat_ok != (last_stat.st_size >= 0) ||
                (stat_ok && (st.st_mtime != last_stat.st_mtime || st.st_size != last_stat.st_size)) ||
                access(CONFIG_PATH ".tmp", F_OK) == 0;
        mutexLock(&shared.lock);
        const bool dirty = shared.config_dirty;
        shared.config_dirty = false;
        if (dirty)
            config = shared.config;
        mutexUnlock(&shared.lock);
        if (file_changed) {
            config_load(CONFIG_PATH, &config, &report);
            have_stat = true;
            if (stat_ok)
                last_stat = st;
            else
                last_stat.st_size = -1;
        }
        const bool changed = dirty || config_changed(&config, &report, &previous, &previous_report);
        if (changed || relog) {
            // The line that turns logging off is still logged, as is the one that turns it on.
            log_config(config.global.log || previous.global.log ? sink->stage : discard, &config, &report,
                    elapsed_ms);
        }
        if (config.global.log && !logging) {
            mutexLock(&shared.lock);
            for (int i = 0; i < ClockCount; i++)
                shared.rates[i].valid = false;
            mutexUnlock(&shared.lock);
        }
        logging = config.global.log && config.global.log_file;
        log = logging ? sink->stage : discard;
        if (log == discard)
            fseek(discard, 0, SEEK_SET);
        previous = config;
        previous_report = report;
        relog = false;
        mutexLock(&shared.lock);
        shared.config = config;
        mutexUnlock(&shared.lock);
        if (!services->firmware.open) {
            connect_service(&services->firmware, initialize_firmware, "set_sys", log, elapsed_ms);
            if (services->firmware.open)
                fprintf(log, "t_ms=%" PRIu64 " firmware_packed=0x%08" PRIx32 "\n", (uint64_t)elapsed_ms,
                    (uint32_t)hosversionGet());
        }
        connect_service(&services->pdm, pdmqryInitialize, "pdm_qry", log, elapsed_ms);
        connect_service(&services->psm, psmInitialize, "psm", log, elapsed_ms);
        connect_service(&services->apm, apmInitialize, "apm", log, elapsed_ms);
        connect_service(&services->clocks, clkrstInitialize, "clkrst", log, elapsed_ms);
        connect_clocks(services);
        // The application, and a new launch.
        u64 pid = 0, program_id = 0;
        Result pid_rc = pmdmntInitialize();
        if (R_SUCCEEDED(pid_rc)) {
            pid_rc = pmdmntGetApplicationProcessId(&pid);
            if (R_FAILED(pid_rc))
                pid = 0;
            if (pid && R_FAILED(pmdmntGetProgramId(&program_id, pid)))
            program_id = 0;
        if (!pid) {
            bool pdm_focus = false;
            const u64 pdm_program = read_pdm_application(services, &pdm_focus);
            if (pdm_program) {
                program_id = pdm_program;
                if (R_FAILED(pmdmntGetProcessId(&pid, program_id)))
                    pid = 0;
            }
        }
    pmdmntExit();
        }
        // A busy service is not a closed game: keep the last one until a query answers.
        if (R_FAILED(pid_rc) && pid_rc != NO_APPLICATION_RESULT && last_pid) {
            pid = last_pid;
            mutexLock(&shared.lock);
            program_id = shared.launch.program_id;
            mutexUnlock(&shared.lock);
        }
        if (pid && pid == last_pid && identify_tries && identify_tries < 5) {
            mutexLock(&shared.lock);
            Launch again = shared.launch;
            mutexUnlock(&shared.lock);
            if (again.pid == pid && !again.identified) {
                identify(log, &again, elapsed_ms);
                mutexLock(&shared.lock);
                if (shared.launch.pid == pid && again.identified && !shared.launch.identified) {
                    memcpy(shared.launch.build_id, again.build_id, DOCKPERF_BUILD_ID_SIZE);
                    shared.launch.identified = true;
                }
                mutexUnlock(&shared.lock);
                identify_tries = again.identified ? 0 : identify_tries + 1;
            }
        }
        if (pid != last_pid) {
            identify_tries = 0;
            focus_since = read_event_mark(services);
            if (last_pid)
                fprintf(log, "t_ms=%" PRIu64 " exit pid=%" PRIu64 "\n", (uint64_t)elapsed_ms, (uint64_t)last_pid);
            mutexLock(&shared.lock);
            begin_launch(&shared.launch, pid);
            shared.launch.program_id = program_id;
            Launch snapshot = shared.launch;
            mutexUnlock(&shared.lock);
            if (pid) {
                identify(log, &snapshot, elapsed_ms);
                identify_tries = snapshot.identified ? 0 : 1;
                mutexLock(&shared.lock);
                if (shared.launch.pid == pid) {
                    shared.launch.ldr_rc = snapshot.ldr_rc;
                    if (snapshot.identified && !shared.launch.identified) {
                        memcpy(shared.launch.build_id, snapshot.build_id, DOCKPERF_BUILD_ID_SIZE);
                        shared.launch.identified = true;
                    }
                }
                mutexUnlock(&shared.lock);
                if (snapshot.identified) {
                    seen_add(&seen, snapshot.build_id, program_id, (program_id >> 56) == 0x04);
                    save_seen(&seen);
                }
            }
            last_pid = pid;
        }
        memset(line_buffer, 0, sizeof(line_buffer));
        FILE *line = fmemopen(line_buffer, sizeof(line_buffer) - 1, "w");
        FILE *out = line ? line : log;
        fprintf(out, "t_ms=%" PRIu64 " gap_ms=%" PRIu64, (uint64_t)elapsed_ms, (uint64_t)(elapsed_ms - previous_ms));
        if (pid)
            fprintf(out, " pid=%" PRIu64, (uint64_t)pid);
        else if (R_FAILED(pid_rc) && pid_rc != NO_APPLICATION_RESULT)
            fprintf(out, " service=pm_dmnt pid_rc=0x%08" PRIx32, (uint32_t)pid_rc);
        const bool by_events = (pid || program_id) && read_focus(out, services, program_id, focus_since);
        const uint32_t game_focus = pid && link.pid == pid ? link.live_focus : 0;
        const bool focus = policy_focus_answer(by_events, game_focus);
        if (game_focus)
            fprintf(out, " game_focus=%" PRIu32, game_focus);
        const bool plugged = read_power(out, &services->psm);
        ApmPerformanceMode apm_mode = ApmPerformanceMode_Invalid;
        const Result apm_rc = services->apm.open ? apmGetPerformanceMode(&apm_mode) : services->apm.result;
        const bool real_known = R_SUCCEEDED(apm_rc) &&
                (apm_mode == ApmPerformanceMode_Normal || apm_mode == ApmPerformanceMode_Boost);
        const bool real_docked = real_known && apm_mode == ApmPerformanceMode_Boost;
        // Supported rates are asked for again only after a failure or a performance mode change. This
        // thread is their only writer, so it asks without the lock and takes it just to publish.
        for (int i = 0; i < ClockCount; i++) {
            RateTable table = shared.rates[i];
            if (table.valid && !table.result && apm_mode == rates_mode)
                continue;
            log_rates(log, services, i, &table, elapsed_ms);
            mutexLock(&shared.lock);
            shared.rates[i] = table;
            mutexUnlock(&shared.lock);
        }
        rates_mode = apm_mode;
        if (real_known)
            fprintf(out, " apm=%d", (int)apm_mode);
        else
            fprintf(out, " service=apm apm_rc=0x%08" PRIx32, (uint32_t)apm_rc);
        const s32 soc_mc = read_temperature(out, services, elapsed_ms);
        u32 charge_pct = 0;
        bool charge_known = false;
        if (!plugged && config.global.battery_floor_pct && services->psm.open) {
            charge_known = R_SUCCEEDED(psmGetBatteryChargePercentage(&charge_pct));
            if (charge_known)
                fprintf(out, " battery=%" PRIu32, charge_pct);
        }
        // "powered" decides what may boost; "plugged" stays the real charger state in the status.
        const bool powered = policy_powered(plugged, config.global.battery_floor_pct, charge_known, charge_pct,
                                            soc_mc != INT32_MIN, &battery_ok);
        const bool on_battery = powered && !plugged;
        if (on_battery)
            fputs(" battery_boost=1", out);
        static u32 idle_now[ClockCount] = { 0 };
        static u64 last_idle_clock_ms = 0;
        u32 now[ClockCount] = { idle_now[0], idle_now[1], idle_now[2] };
        if (pid != 0 || hold_active(&hold) || last_idle_clock_ms == 0 || elapsed_ms - last_idle_clock_ms >= 2000u) {
            if (pid == 0 && !hold_active(&hold)) last_idle_clock_ms = elapsed_ms;
            for (int i = 0; i < ClockCount; i++) {
                const Result rc = clock_get(services, i, &now[i]);
                if (R_FAILED(rc)) {
                    now[i] = 0;
                    fprintf(out, " service=clkrst %s_rc=0x%08" PRIx32, clock_names[i], (uint32_t)rc);
                } else
                    fprintf(out, " %s_hz=%" PRIu32, clock_names[i], now[i]);
                idle_now[i] = now[i];
            }
        }
        // The profile, the hold and what the game is told.
        mutexLock(&shared.lock);
        Launch launch = shared.launch;
        mutexUnlock(&shared.lock);
        DockPerfProfile profile;
        u8 source;
        config_resolve(&config, pid ? launch_build_id(&launch, &config.test) : NULL, program_id, &profile, &source);
        if (pid)
            fprintf(out, " profile=%s source=%u", config_mode_name(profile.mode), source);
        const bool enabled = config.global.enabled;
        const bool eligible = pid && policy_hold_eligible(enabled, &profile, focus, powered, real_known, real_docked);
        const u32 target[ClockCount] = { profile.cpu_hz, profile.gpu_hz, profile.mem_hz };
        bool event = on_battery != was_on_battery;
        was_on_battery = on_battery;
        RateTable rates[ClockCount];
        mutexLock(&shared.lock);
        memcpy(rates, shared.rates, sizeof(rates));
        mutexUnlock(&shared.lock);
        if (!enabled || !pid) {
            if (hold_active(&hold)) {
                hold_release(out, &io, apm_io_switch(), &hold, real_docked, !enabled ? "disabled" : "exit");
                event = true;
            }
            if (!pid)
                hold = (HoldState){ .hot = hold.hot };
        } else {
            const HoldInput input = {
                .target = target, .eligible = eligible, .docked = real_docked, .now = now, .soc_mc = soc_mc,
                        .limit_mc = (s32)config.global.soc_limit_c * 1000, .resume_mc = (s32)config.global.soc_resume_c * 1000,
                        .pid = pid, .elapsed_ms = elapsed_ms,
                        .force_gpu_lock = config.global.force_gpu_lock,
                        .gpu_lock_retry_ms = config.global.gpu_lock_retry_ms,
                        .gpu_lock_max_retries = config.global.gpu_lock_max_retries,
            };
            event |= hold_run(out, &io, apm_io_switch(), rates, &hold, &input);
        }
        mutexLock(&shared.lock);
        shared.plugged = powered;
        shared.real_known = real_known;
        shared.real_docked = real_docked;
        shared.hot = hold.hot;
        u8 op = DOCKPERF_REPORT_PASSTHROUGH, perf = DOCKPERF_REPORT_PASSTHROUGH;
        if (pid && shared.launch.pid == pid) {
            const ReportInput report_input = {
                .enabled = enabled, .profile = &profile, .test = &config.test, .plugged = powered,
                        .real_known = real_known, .real_docked = real_docked, .hot = hold.hot, .failed = hold.failed,
                        .holding = hold.holding,
            };
            policy_report(&shared.launch.report, &report_input, &op, &perf);
            if (set_command(&shared.launch, op, perf, profile.notify && config.test.inject))
                event = true;
        }
        launch = shared.launch;
        const bool report_pending = shared.launch.report_pending;
        shared.launch.report_pending = false;
        const bool registration_new = launch.registered && !launch.registration_logged;
        shared.launch.registration_logged |= launch.registered;
        shared.status = (DockPerfStatus){
            .program_id = program_id, .cpu_hz = now[ClockCpu], .gpu_hz = now[ClockGpu], .mem_hz = now[ClockMem],
                    .soc_mc = soc_mc,
                    .soc_limit_mc = (int32_t)config.global.soc_limit_c * 1000,
                    .soc_resume_mc = (int32_t)config.global.soc_resume_c * 1000,
                    .flags = (pid ? DockPerfStatus_Running : 0) | (focus ? DockPerfStatus_Focus : 0) |
                    (plugged ? DockPerfStatus_Plugged : 0) | (real_docked ? DockPerfStatus_RealDocked : 0) |
                    (hold.holding ? DockPerfStatus_Holding : 0) | (hold.hot ? DockPerfStatus_Hot : 0) |
                    (hold.failed ? DockPerfStatus_Failed : 0) | (launch.registered ? DockPerfStatus_Module : 0),
                    .report_op = op, .report_perf = perf, .mode = profile.mode, .source = source,
        };
        const u8 *status_id = pid ? launch_build_id(&launch, &config.test) : NULL;
        if (status_id)
            memcpy(shared.status.build_id, status_id, DOCKPERF_BUILD_ID_SIZE);
        mutexUnlock(&shared.lock);
        if (pid)
            fprintf(out, " report_op=%u report_perf=%u seq=%" PRIu32 " module=%d", op, perf, launch.command.seq,
                launch.registered);
        if (registration_new) {
            char id[DOCKPERF_BUILD_ID_SIZE * 2 + 1];
            format_id(id, launch.module_build_id, DOCKPERF_BUILD_ID_SIZE);
            fprintf(out, " module_event=registered module_version=%" PRIu32 " mailbox=0x%010" PRIx64
                    " module_build_id=%s", launch.module_version, (uint64_t)launch.mailbox, id);
            if (launch.identified && memcmp(launch.build_id, launch.module_build_id, DOCKPERF_BUILD_ID_SIZE))
                fputs(" build_id_match=0", out);
            else if (launch.identified)
                fputs(" build_id_match=1", out);
            event = true;
        }
        if (report_pending) {
            const DockPerfModuleReport *r = &launch.module_report;
            fprintf(out, " module_event=hooks modules=%" PRIu32 " found=0x%02" PRIx32 " done=0x%02" PRIx32
                    " failed=0x%02" PRIx32 " via_code=0x%02" PRIx32 " slots=%" PRIu32 " last_rc=0x%08" PRIx32,
                    r->modules, r->found_mask, r->done_mask, r->failed_mask, r->method_mask, r->slots, r->last_rc);
            event = true;
        }
        if (pid)
            event |= mailbox_sync(out, services, &link, &launch, config.test.poll);
        else if (link.pid)
            mailbox_close(&link);
        fputc('\n', out);
        if (line) {
            fclose(line);
            const int state = (pid != 0) | focus << 1 | plugged << 2 | real_docked << 3 | real_known << 4 |
                    hold.holding << 5 | (op != DOCKPERF_REPORT_PASSTHROUGH) << 6 | launch.registered << 7;
            const u64 heartbeat_ms = config.global.log_quiet ? config.global.log_heartbeat_ms : 1000u;
            if (config.global.diag || event || state != last_state || elapsed_ms - last_line_ms >= heartbeat_ms ||
                    !elapsed_ms) {
                fputs(line_buffer, log);
                last_line_ms = elapsed_ms;
            }
            last_state = state;
        }
        const bool restarted = logging ? log_commit(sink, elapsed_ms) : false;   // SD write, unlocked
        mutexLock(&shared.lock);
        shared.log_size = (u64)sink->sd_size;
        shared.log_lost = sink->lost;
        if (restarted) {
            for (int i = 0; i < ClockCount; i++)
                shared.rates[i].valid = false;
        }
        mutexUnlock(&shared.lock);
        if (restarted)
            relog = true;
        previous_ms = elapsed_ms;
        if (exit_event != INVALID_HANDLE) {
            s32 idx = -1;
            const Result wait_rc = svcWaitSynchronization(&idx, &exit_event, 1, (u64)config.global.interval_ms * 1000000ULL);
            if (R_SUCCEEDED(wait_rc)) {
                if (hold_active(&hold)) {
                    hold_release(sink->stage, &io, apm_io_switch(), &hold, real_docked, "plugin_exit");
                    if (logging)
                        log_commit(sink, elapsed_ms);
                }
                if (link.pid)
                    mailbox_close(&link);
                break;
            }
        } else {
            svcSleepThread((s64)config.global.interval_ms * 1000000);
        }
        elapsed_ms = armTicksToNs(armGetSystemTick() - start_tick) / 1000000;
    }
}
//----------------------------------------------------------------------------- startup
static char stage_buffer[LOG_STAGE_SIZE];

// kaiHEN 1.0.0+ starts plugins on all cores under a program whose main thread has an 8 KiB stack:
// config_parse alone needs 6 KiB, so the plugin runs on a stack of its own.
#define PLUGIN_STACK_SIZE 0x10000

static int plugin_main(void *context)
{
    (void)context;
    Handle ready = INVALID_HANDLE, control = INVALID_HANDLE;
    Result rc = pluginRuntimeInitializeWithService(&ready, &control);
    if (R_FAILED(rc))
        return EXIT_FAILURE;
    static Services services;
    static LogSink sink;
    mutexInit(&shared.lock);
    shared.services = &services;
    config_defaults(&shared.config);
    // Serve and report ready first: SD and system service calls during kaiHEN's start can hang
    // the boot (HEN is busy with RO while it sets up LayeredFS).
    static PluginService service;
    const Result service_rc = pluginServiceStart(&service, control, handle_command, NULL);
    Handle exit_event = INVALID_HANDLE;
    if (R_SUCCEEDED(service_rc) && R_FAILED(pluginServiceAcceptExit(&service, &exit_event)))
        exit_event = INVALID_HANDLE;
    svcSignalEvent(ready);
    svcSleepThread(UINT64_C(2000000000));
    rc = fsInitialize();
    if (R_SUCCEEDED(rc))
        rc = fsdevMountSdmc();
    if (R_SUCCEEDED(rc)) {
        mkdir("sdmc:/kaihen/logs", 0777);
        mkdir("sdmc:/kaihen/config", 0777);
        // Each start begins an empty log; the loop then opens it only to append.
        FILE *created = fopen(LOG_PATH, "w");
        if (created)
            fclose(created);
    }
    FILE *stage = fmemopen(stage_buffer, sizeof(stage_buffer), "w");
    sink = (LogSink){ .path = LOG_PATH, .stage = stage, .buffer = stage_buffer, .buffer_size = sizeof(stage_buffer) };
    if (stage && R_SUCCEEDED(rc) && access(CONFIG_PATH, F_OK) != 0 && access(CONFIG_PATH ".tmp", F_OK) != 0) {
        if (!config_save(CONFIG_PATH, &shared.config))
            fputs("warning=config_create_failed\n", stage);
    }
    if (!stage || R_FAILED(rc)) {
        // Without SD or memory there is nothing to log to; keep serving without clocks.
        for (;;)
            svcSleepThread(UINT64_C(3600000000000));
    }
    if (R_FAILED(service_rc))
        fprintf(stage, "warning=service_start_rc=0x%08" PRIx32 "\n", (uint32_t)service_rc);
    run(&sink, &services, exit_event);
    if (R_SUCCEEDED(service_rc))
        pluginServiceStop(&service);
    fsdevUnmountAll();
    fsExit();
    pluginRuntimeExit();
    return EXIT_SUCCESS;
}

int main(void)
{
    return pluginRunWithStack(plugin_main, NULL, PLUGIN_STACK_SIZE);
}
