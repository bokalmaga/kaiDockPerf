// The in-game module's mailbox: writing commands and reading telemetry.
#include "backend.h"

void mailbox_close(MailboxLink *link)
{
    if (link->process != INVALID_HANDLE)
        svcCloseHandle(link->process);
    *link = (MailboxLink){ .process = INVALID_HANDLE };
}
// Writes the command when it changed and reads the telemetry over an open service.
static bool mailbox_exchange(FILE *line, Service *ro, MailboxLink *link, const Launch *launch, bool poll)
{
    bool event = false;
    if (link->process == INVALID_HANDLE) {
        const Result rc = kaihenGetApplicationProcess(ro, launch->pid, &link->process);
        const bool news = rc != link->process_rc;
        link->process_rc = rc;
        if (R_FAILED(rc)) {
            link->process = INVALID_HANDLE;
            if (news)
                fprintf(line, " mailbox_process_rc=0x%08" PRIx32, (uint32_t)rc);
            return news;
        }
    }
    if (!poll && link->written_seq != launch->command.seq) {
        const Result rc = kaihenWriteApplicationMemory(ro, link->process,
                launch->mailbox + DOCKPERF_MAILBOX_COMMAND_OFFSET,
                &launch->command, sizeof(launch->command));
        if (rc != link->write_rc || R_SUCCEEDED(rc)) {
            fprintf(line, " mailbox_write_rc=0x%08" PRIx32 " mailbox_seq=%" PRIu32 " report_op=%u report_perf=%u",
                    (uint32_t)rc, launch->command.seq, launch->command.report_op, launch->command.report_perf);
            event = true;
        }
        link->write_rc = rc;
        if (R_SUCCEEDED(rc))
            link->written_seq = launch->command.seq;
    }
    DockPerfMailbox box;
    const Result rc = kaihenReadApplicationMemory(ro, link->process, launch->mailbox, &box,
            sizeof(box));
    if (rc != link->read_rc) {
        fprintf(line, " mailbox_read_rc=0x%08" PRIx32, (uint32_t)rc);
        event = true;
    }
    link->read_rc = rc;
    if (R_FAILED(rc) || box.magic != DOCKPERF_MAILBOX_MAGIC) {
        link->live_focus = 0;
        return event;
    }
    const bool changed = !link->last_valid || box.real_op != link->last.real_op ||
            box.real_perf != link->last.real_perf ||
            box.delivered_seq != link->last.delivered_seq || box.injected != link->last.injected ||
            box.op_notify != link->last.op_notify || box.perf_notify != link->last.perf_notify;
    // Call counts are logged when the first call of a hook arrives, and with any other change.
    bool first_call = false;
    for (int i = 0; i < DockPerfHook_Count; i++)
        first_call |= link->last_valid && !link->last.calls[i] && box.calls[i];
    if (changed || first_call || !link->last_valid) {
        fprintf(line, " game_real_op=%" PRId32 " game_real_perf=%" PRId32 " game_seq=%" PRIu32
                " game_injected=%" PRIu32 " game_op_notify=%" PRIu32 " game_perf_notify=%" PRIu32 " game_calls=",
                box.real_op, box.real_perf, box.delivered_seq, box.injected, box.op_notify, box.perf_notify);
        for (int i = 0; i < DockPerfHook_Count; i++)
            fprintf(line, "%s%" PRIu32, i ? "," : "", box.calls[i]);
        event = true;
    }
    // A suspended or idle game cannot correct an old answer, so it counts only while calls advance.
    uint32_t calls = 0, before = 0;
    for (int i = 0; i < DockPerfHook_Count; i++) {
        calls += box.calls[i];
        before += link->last.calls[i];
    }
    link->live_focus = link->last_valid && calls != before && box.size >= sizeof(box) ? box.focus : 0;
    if (box.size >= sizeof(box) && (!link->last_valid || box.focus != link->last.focus)) {
        fprintf(line, " game_focus_now=%" PRIu32, box.focus);
        event = true;
    }
    link->last = box;
    link->last_valid = true;
    return event;
}

// ro:dmnt has few sessions and HEN and other plugins need them, so it is held only for the
// exchange. Returns true when something belongs in the log, which it writes to line.
bool mailbox_sync(FILE *line, Services *services, MailboxLink *link, const Launch *launch, bool poll)
{
    if (link->pid != launch->pid) {
        mailbox_close(link);
        link->pid = launch->pid;
    }
    if (!launch->registered || !launch->mailbox)
        return false;
    Service ro;
    const Result rc = kaihenOpenProcessMemoryService(&ro);
    const bool news = rc != services->ro_rc;
    services->ro_rc = rc;
    if (R_FAILED(rc)) {
        link->live_focus = 0;
        if (news)
            fprintf(line, " ro_dmnt_rc=0x%08" PRIx32, (uint32_t)rc);
        return news;
    }
    const bool event = mailbox_exchange(line, &ro, link, launch, poll);
    serviceClose(&ro);
    return event;
}
