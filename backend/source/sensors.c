// What each sample reads: game focus, power supply and SoC temperature.
#include "backend.h"

//----------------------------------------------------------------------------- sampling

static const char *focus_hint(int event_type)
{
    switch (event_type) {
        case PdmAppletEventType_InFocus: return "in_focus";
        case PdmAppletEventType_OutOfFocus:
        case PdmAppletEventType_OutOfFocus4: return "out_of_focus";
        case PdmAppletEventType_Launch: return "launch";
        case PdmAppletEventType_Exit:
        case PdmAppletEventType_Exit5:
        case PdmAppletEventType_Exit6: return "exit";
        default: return "unknown";
    }
}

u64 read_pdm_application(const Services *services, bool *out_in_focus)
{
    static PdmPlayEvent events[FocusWindow];
    s32 total = 0, first = 0, last = 0, count = 0;
    if (!services->pdm.open) {
        if (out_in_focus)
            *out_in_focus = false;
        return 0;
    }
    Result rc = pdmqryGetAvailablePlayEventRange(&total, &first, &last);
    if (R_SUCCEEDED(rc) && total > 0 && first >= 0 && last >= first) {
        s32 from = last - (FocusWindow - 1);
        if (from < first)
            from = first;
        rc = pdmqryQueryPlayEvent(from, events, FocusWindow, &count);
        if (R_FAILED(rc) || count < 0 || count > FocusWindow)
            count = 0;
    }
    if (R_FAILED(rc)) {
        if (out_in_focus)
            *out_in_focus = false;
        return 0;
    }
    u64 active_program = 0;
    bool focus = false;
    for (s32 i = 0; i < count; i++) {
        const PdmPlayEvent *event = &events[i];
        if (event->play_event_type != PdmPlayEventType_Applet)
            continue;
        const u32 *id = event->event_data.applet.program_id;
        const u64 program = ((u64)id[0] << 32) | id[1];
        const u8 applet = event->event_data.applet.applet_id;
        const u8 kind = event->event_data.applet.event_type;
        if (applet == AppletId_application && program) {
            if (kind == PdmAppletEventType_Exit || kind == PdmAppletEventType_Exit5 || kind == PdmAppletEventType_Exit6) {
                if (active_program == program) {
                    active_program = 0;
                    focus = false;
                }
            } else {
                active_program = program;
                focus = kind == PdmAppletEventType_InFocus;
            }
        } else if (applet == AppletId_OverlayApplet && kind == PdmAppletEventType_InFocus) {
            focus = false;
        }
    }
    if (out_in_focus)
        *out_in_focus = focus;
    return active_program;
}

// The application's last focus event says whether it is in front. Another application or applet
// coming into focus after it (HOME Menu, an applet) means it is not.
bool read_focus(FILE *log, const Services *services, u64 program_id)
{
    static PdmPlayEvent events[FocusWindow];
    s32 total = 0, first = 0, last = 0, count = 0;
    Result rc = services->pdm.result;
    if (services->pdm.open)
        rc = pdmqryGetAvailablePlayEventRange(&total, &first, &last);
    if (R_SUCCEEDED(rc) && total > 0 && first >= 0 && last >= first) {
        s32 from = last - (FocusWindow - 1);
        if (from < first)
            from = first;
        rc = pdmqryQueryPlayEvent(from, events, FocusWindow, &count);
        if (R_FAILED(rc) || count < 0 || count > FocusWindow)
            count = 0;
    }
    if (R_FAILED(rc))
        fprintf(log, " pdm_rc=0x%08" PRIx32, (uint32_t)rc);
    int applet_event = -1;
    bool focus = false;
    for (s32 i = 0; i < count; i++) {
        const PdmPlayEvent *event = &events[i];
        if (event->play_event_type != PdmPlayEventType_Applet)
            continue;
        const u32 *id = event->event_data.applet.program_id;
        const u64 program = ((u64)id[0] << 32) | id[1];
        const u8 applet = event->event_data.applet.applet_id;
        const u8 kind = event->event_data.applet.event_type;
        if (program_id && program == program_id && applet == AppletId_application) {
            applet_event = kind;
            focus = kind == PdmAppletEventType_InFocus;
        } else if (applet != AppletId_OverlayApplet && kind == PdmAppletEventType_InFocus) {
            focus = false;
        }
    }
    fprintf(log, " focus=%s", program_id ? focus_hint(applet_event) : "none");
    return focus;
}

bool read_power(FILE *log, const Connection *psm)
{
    PsmChargerType charger;
    bool enough;
    if (!psm->open) {
        fputs(" supply=unknown", log);
        return false;
    }
    const Result charger_rc = psmGetChargerType(&charger);
    const Result enough_rc = psmIsEnoughPowerSupplied(&enough);
    if (R_FAILED(charger_rc) || R_FAILED(enough_rc)) {
        fprintf(log, " service=psm charger_rc=0x%08" PRIx32 " service=psm enough_rc=0x%08" PRIx32,
                (uint32_t)charger_rc, (uint32_t)enough_rc);
        return false;
    }
    fprintf(log, " charger=%u enough=%d", (unsigned)charger, enough);
    return charger == PsmChargerType_EnoughPower && enough;
}

s32 read_temperature(FILE *log, Services *services, u64 elapsed_ms)
{
    connect_service(&services->ts, tsInitialize, "ts", log, elapsed_ms);
    if (services->ts.open && !services->soc_sensor.open) {
        const Result rc = tsOpenSession(&services->soc_session, TsDeviceCode_LocationExternal);
services->soc_sensor = (Connection){ .result = rc, .open = R_SUCCEEDED(rc) };
}
float celsius = 0.0f;
Result rc = services->ts.open ? services->soc_sensor.result : services->ts.result;
if (services->soc_sensor.open)
rc = tsSessionGetTemperature(&services->soc_session, &celsius);
if (R_FAILED(rc)) {
fprintf(log, " soc_temp_rc=0x%08" PRIx32, (uint32_t)rc);
return INT32_MIN;
}
const double milli = (double)celsius * 1000;
if (!(milli > INT32_MIN && milli <= INT32_MAX))
return INT32_MIN;
fprintf(log, " soc_temp_mc=%" PRId32, (int32_t)milli);
return (s32)milli;
}
