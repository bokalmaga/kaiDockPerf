// Game launches and the commands served to the frontend and the in-game module.
#include "backend.h"

void format_id(char *out, const u8 *id, size_t bytes)
{
    for (size_t i = 0; i < bytes; i++)
        sprintf(out + i * 2, "%02X", id[i]);
}
// Loader's debug service has very few sessions: hold it only for the query. libnx counts
// references, so both threads may call this.
static Result query_modules(u64 pid, LoaderModuleInfo *modules, s32 *count)
{
    Result rc = ldrDmntInitialize();
    if (R_SUCCEEDED(rc)) {
        rc = ldrDmntGetProcessModuleInfo(pid, modules, MAX_MODULES, count);
        ldrDmntExit();
    }
    return rc;
}

// Main's build ID from Loader: rtld is the first module and main the second, as dmnt:cht finds it.
void identify(FILE *log, Launch *launch, u64 elapsed_ms)
{
    LoaderModuleInfo modules[MAX_MODULES];
    s32 count = 0;
    Result rc = query_modules(launch->pid, modules, &count);
    launch->ldr_rc = rc;
    fprintf(log, "t_ms=%" PRIu64 " launch pid=%" PRIu64 " program=%016" PRIX64 " ldr_rc=0x%08" PRIx32,
            (uint64_t)elapsed_ms, (uint64_t)launch->pid, (uint64_t)launch->program_id, (uint32_t)rc);
    if (R_SUCCEEDED(rc) && count > 0) {
        if (count > MAX_MODULES)
            count = MAX_MODULES;
        fprintf(log, " modules=%" PRId32, (int32_t)count);
        for (s32 i = 0; i < count; i++) {
            char id[DOCKPERF_BUILD_ID_SIZE * 2 + 1];
            format_id(id, modules[i].build_id, DOCKPERF_BUILD_ID_SIZE);
            fprintf(log, " m%" PRId32 "=%s@%010" PRIx64 "+%" PRIx64, (int32_t)i, id,
                    (uint64_t)modules[i].base_address, (uint64_t)modules[i].size);
        }
        memcpy(launch->build_id, modules[count >= 2 ? 1 : 0].build_id, DOCKPERF_BUILD_ID_SIZE);
        launch->identified = true;
        char id[DOCKPERF_BUILD_ID_SIZE * 2 + 1];
        format_id(id, launch->build_id, DOCKPERF_BUILD_ID_SIZE);
        fprintf(log, " build_id=%s", id);
    }
    fputc('\n', log);
}
// The build ID the profile is looked up by: Loader's, or the module's with [test] identify = module.
const u8 *launch_build_id(const Launch *launch, const TestConfig *test)
{
    static const u8 zero[DOCKPERF_BUILD_ID_SIZE];
    const bool module_known = memcmp(launch->module_build_id, zero, sizeof(zero)) != 0;
    if (test->identify_module)
        return module_known ? launch->module_build_id : NULL;
    if (launch->identified)
        return launch->build_id;
    return module_known ? launch->module_build_id : NULL;
}
static bool command_equal(const DockPerfMailboxCommand *a, const DockPerfMailboxCommand *b)
{
    return a->report_op == b->report_op && a->report_perf == b->report_perf && a->notify == b->notify;
}
// Called with the lock held: sets the command the module should apply, raising seq on a change.
bool set_command(Launch *launch, u8 op, u8 perf, u8 notify)
{
    const DockPerfMailboxCommand next = { .seq = launch->command.seq, .report_op = op, .report_perf = perf,
                .notify = notify };
    if (command_equal(&next, &launch->command) && launch->command.seq)
        return false;
    launch->command = next;
    launch->command.seq++;
    return true;
}
//----------------------------------------------------------------------------- IPC
static u32 module_flags(const TestConfig *test, const DockPerfProfile *profile)
{
    u32 flags = 0;
    if (test->hook != HookNone)
        flags |= DockPerfModuleFlag_Hook;
    if (test->hook == HookSpoof)
        flags |= DockPerfModuleFlag_Spoof;
    if (test->spoof_op)
        flags |= DockPerfModuleFlag_SpoofOp;
    if (test->spoof_perf)
        flags |= DockPerfModuleFlag_SpoofPerf;
    if (test->inject && profile->notify)
        flags |= DockPerfModuleFlag_Inject;
    if (test->poll)
        flags |= DockPerfModuleFlag_Poll;
    if (test->identify_module)
        flags |= DockPerfModuleFlag_SendBuildId;
    return flags;
}
// The lock is held. A new launch seen first by the handler or the loop starts clean.
void begin_launch(Launch *launch, u64 pid)
{
    if (launch->pid == pid)
        return;
    *launch = (Launch){ .pid = pid };
}
static Result handle_register(const void *input, size_t input_size, void *output, size_t *output_size)
{
    DockPerfModuleRegistration request;
    if (input_size < sizeof(request))
        return ResultBadInput;
    memcpy(&request, input, sizeof(request));
    if (request.protocol != DOCKPERF_PROTOCOL_VERSION || !request.process_id)
        return ResultBadInput;
    // Loader's view of the game, before taking the lock: it is another IPC call.
    LoaderModuleInfo modules[MAX_MODULES];
    s32 count = 0;
    const Result ldr_rc = query_modules(request.process_id, modules, &count);
    u64 program_id = 0;
    // pm:dmnt has very few sessions and the overlay needs one too: hold it only for the query.
    if (R_SUCCEEDED(pmdmntInitialize())) {
        if (R_FAILED(pmdmntGetProgramId(&program_id, request.process_id)))
            program_id = 0;
        pmdmntExit();
    }
    mutexLock(&shared.lock);
    Launch *launch = &shared.launch;
    begin_launch(launch, request.process_id);
    launch->registered = true;
    launch->mailbox = request.mailbox_address;
    launch->module_version = request.module_version;
    memcpy(launch->module_build_id, request.build_id, DOCKPERF_BUILD_ID_SIZE);
    if (R_SUCCEEDED(ldr_rc) && count > 0 && !launch->identified) {
        memcpy(launch->build_id, modules[count >= 2 ? 1 : 0].build_id, DOCKPERF_BUILD_ID_SIZE);
        launch->identified = true;
        launch->ldr_rc = ldr_rc;
    }
    launch->program_id = program_id;
    const Config *config = &shared.config;
    DockPerfProfile profile;
    u8 source;
    config_resolve(config, launch_build_id(launch, &config->test), program_id, &profile, &source);
    const ReportInput report = {
        .enabled = config->global.enabled, .profile = &profile, .test = &config->test,
                .plugged = shared.plugged, .real_known = shared.real_known, .real_docked = shared.real_docked,
                .hot = shared.hot, .registering = true,
    };
    u8 op, perf;
    policy_report(&launch->report, &report, &op, &perf);
    set_command(launch, op, perf, profile.notify && config->test.inject);
    DockPerfModuleReply reply = {
        .protocol = DOCKPERF_PROTOCOL_VERSION,
                .flags = config->global.enabled ? module_flags(&config->test, &profile) : 0,
                .hook_method = config->test.hook_method,
                .mode = config->global.enabled ? profile.mode : DockPerfMode_System,
                .report_op = op, .report_perf = perf,
                .notify = launch->command.notify,
                .seq = launch->command.seq,
    };
    // A forced report needs hooks even for a system profile.
    if (config->global.enabled && config->test.force != ForceNone && reply.mode == DockPerfMode_System)
        reply.mode = config->test.force == ForceDocked ? DockPerfMode_Docked : DockPerfMode_Handheld;
    mutexUnlock(&shared.lock);
    memcpy(output, &reply, sizeof(reply));
    *output_size = sizeof(reply);
    return 0;
}
Result handle_command(u32 command, const void *input, size_t input_size, void *output,
        size_t *output_size, void *context)
{
    (void)context;
    Result rc = 0;
    switch (command) {
    case DockPerfCommand_GetVersion: {
            const u32 reply[2] = { DOCKPERF_PROTOCOL_VERSION, BACKEND_VERSION };
            memcpy(output, reply, sizeof(reply));
            *output_size = sizeof(reply);
            return 0;
        }
    case DockPerfCommand_GetStatus:
        mutexLock(&shared.lock);
        memcpy(output, &shared.status, sizeof(shared.status));
        mutexUnlock(&shared.lock);
        *output_size = sizeof(shared.status);
        return 0;
    case DockPerfCommand_GetProfile: {
            DockPerfKey key;
            if (input_size < sizeof(key))
                return ResultBadInput;
            memcpy(&key, input, sizeof(key));
            mutexLock(&shared.lock);
            const int index = key.kind == DockPerfKey_Default ? -2 : config_find(&shared.config, &key);
            if (index == -1)
                rc = ResultNotFound;
            else {
                const DockPerfProfile *profile = index == -2 ? &shared.config.defaults
                        : &shared.config.exceptions[index];
                memcpy(output, profile, sizeof(*profile));
                *output_size = sizeof(*profile);
            }
            mutexUnlock(&shared.lock);
            return rc;
        }
    case DockPerfCommand_GetProfileAt: {
            u32 index;
            if (input_size < sizeof(index))
                return ResultBadInput;
            memcpy(&index, input, sizeof(index));
            mutexLock(&shared.lock);
            if (index >= shared.config.exception_count)
                rc = ResultNotFound;
            else {
                memcpy(output, &shared.config.exceptions[index].key, sizeof(DockPerfKey));
                *output_size = sizeof(DockPerfKey);
            }
            mutexUnlock(&shared.lock);
            return rc;
        }
    case DockPerfCommand_SetProfile:
    case DockPerfCommand_DeleteProfile:
    case DockPerfCommand_SetGlobal: {
            static Mutex save_lock = { 0 };
            static Config next;
            mutexLock(&save_lock);
            mutexLock(&shared.lock);
            next = shared.config;
            mutexUnlock(&shared.lock);
            bool ok;
            if (command == DockPerfCommand_SetProfile) {
                DockPerfProfile profile;
                ok = input_size >= sizeof(profile);
                if (ok) {
                    memcpy(&profile, input, sizeof(profile));
                    ok = config_set_profile(&next, &profile);
                }
            } else if (command == DockPerfCommand_DeleteProfile) {
                DockPerfKey key;
                ok = input_size >= sizeof(key);
                if (ok) {
                    memcpy(&key, input, sizeof(key));
                    ok = config_delete_profile(&next, &key);
                }
            } else {
                ok = input_size >= sizeof(DockPerfGlobal);
                if (ok) {
                    memcpy(&next.global, input, sizeof(DockPerfGlobal));
                    ok = config_global_valid(&next.global);
                }
            }
            if (!ok)
                rc = command == DockPerfCommand_DeleteProfile ? ResultNotFound : ResultBadInput;
            else if (!config_save(CONFIG_PATH, &next))
                rc = ResultIo;
            else {
                mutexLock(&shared.lock);
                shared.config = next;
                shared.config_dirty = true;
                mutexUnlock(&shared.lock);
            }
            mutexUnlock(&save_lock);
            *output_size = 0;
            return rc;
        }
    case DockPerfCommand_GetGlobal:
        mutexLock(&shared.lock);
        memcpy(output, &shared.config.global, sizeof(DockPerfGlobal));
        mutexUnlock(&shared.lock);
        *output_size = sizeof(DockPerfGlobal);
        return 0;
    case DockPerfCommand_GetClockRange: {
            u32 clock;
            if (input_size < sizeof(clock))
                return ResultBadInput;
            memcpy(&clock, input, sizeof(clock));
            if (clock >= ClockCount)
                return ResultBadInput;
            static const u32 caps[ClockCount] = { CPU_MAX_HZ, GPU_MAX_HZ, MEM_MAX_HZ };
            DockPerfClockRange range = { .cap_hz = caps[clock] };
            mutexLock(&shared.lock);
            const RateTable *rates = &shared.rates[clock];
            if (rates->valid && !rates->result && rates->count > 0) {
                range.list_type = (u32)rates->type;
                const s32 shown = rates->count > MaxRates ? MaxRates : rates->count;
                range.min_hz = rates->hz[0];
                range.max_hz = rates->type == RatesRange && shown >= 2 ? rates->hz[1] : rates->hz[shown - 1];
            }
            mutexUnlock(&shared.lock);
            memcpy(output, &range, sizeof(range));
            *output_size = sizeof(range);
            return 0;
        }
    case DockPerfCommand_GetLogInfo: {
            mutexLock(&shared.lock);
            const DockPerfLogInfo info = {
                .sd_size = shared.log_size, .enabled = shared.config.global.log,
                        .lost = shared.log_lost,
            };
            mutexUnlock(&shared.lock);
            memcpy(output, &info, sizeof(info));
            *output_size = sizeof(info);
            return 0;
        }
    case DockPerfCommand_ModuleRegister:
        return handle_register(input, input_size, output, output_size);
    case DockPerfCommand_ModuleReport: {
            DockPerfModuleReport report;
            if (input_size < sizeof(report))
                return ResultBadInput;
            memcpy(&report, input, sizeof(report));
            mutexLock(&shared.lock);
            if (report.process_id == shared.launch.pid) {
                shared.launch.module_report = report;
                shared.launch.report_pending = true;
            } else
                rc = ResultNotFound;
            mutexUnlock(&shared.lock);
            *output_size = 0;
            return rc;
        }
    case DockPerfCommand_ModulePoll: {
            u64 pid;
            if (input_size < sizeof(pid))
                return ResultBadInput;
            memcpy(&pid, input, sizeof(pid));
            mutexLock(&shared.lock);
            if (pid != shared.launch.pid)
                rc = ResultNotFound;
            else {
                memcpy(output, &shared.launch.command, sizeof(DockPerfMailboxCommand));
                *output_size = sizeof(DockPerfMailboxCommand);
            }
            mutexUnlock(&shared.lock);
            return rc;
        }
    default:
        return ResultBadInput;
    }
}
