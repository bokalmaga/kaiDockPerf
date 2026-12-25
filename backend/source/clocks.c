// The three clock sessions: reading, setting and the supported rates.
#include "backend.h"

static const PcvModuleId clock_modules[ClockCount] = { PcvModuleId_CpuBus, PcvModuleId_GPU, PcvModuleId_EMC };

void connect_clocks(Services *services)
{
    for (int i = 0; i < ClockCount; i++) {
        if (!services->clocks.open) {
            services->clock[i].result = services->clocks.result;
            continue;
        }
        if (!services->clock[i].open) {
            const Result rc = clkrstOpenSession(&services->clock_session[i], clock_modules[i], 3);
            services->clock[i] = (Connection){ .result = rc, .open = R_SUCCEEDED(rc) };
        }
    }
}

uint32_t clock_get(void *context, int clock, uint32_t *hz)
{
    Services *services = context;
    if (!services->clock[clock].open)
        return services->clock[clock].result ? services->clock[clock].result : ResultNotFound;
    return clkrstGetClockRate(&services->clock_session[clock], hz);
}

uint32_t clock_set(void *context, int clock, uint32_t hz)
{
    Services *services = context;
    if (!services->clock[clock].open)
        return services->clock[clock].result ? services->clock[clock].result : ResultNotFound;
    return clkrstSetClockRate(&services->clock_session[clock], hz);
}

void log_rates(FILE *log, Services *services, int clock, RateTable *last, u64 elapsed_ms)
{
    if (!services->clock[clock].open)
        return;
    RateTable rates = { 0 };
    PcvClockRatesListType type = 0;
    s32 count = 0;
    rates.result = clkrstGetPossibleClockRates(&services->clock_session[clock], rates.hz, MaxRates, &type,
                                               &count);
    rates.type = (int)type;
    rates.count = R_FAILED(rates.result) || count < 0 ? 0 : count;
    const s32 shown = rates.count > MaxRates ? MaxRates : rates.count;
    if (!last->valid || rates.result != last->result || rates.type != last->type || rates.count != last->count ||
        memcmp(rates.hz, last->hz, (size_t)shown * sizeof(rates.hz[0]))) {
        fprintf(log, "t_ms=%" PRIu64 " rates=%s rc=0x%08" PRIx32 " list_type=%d count=%" PRId32 " hz=",
                (uint64_t)elapsed_ms, clock_names[clock], rates.result, rates.type, rates.count);
        for (s32 i = 0; i < shown; i++)
            fprintf(log, "%s%" PRIu32, i ? "," : "", rates.hz[i]);
        fputc('\n', log);
        rates.valid = true;
        *last = rates;
    }
}
