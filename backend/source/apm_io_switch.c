#include "apm_boost.h"

#include <switch.h>

static int apm_io_get_mode(int *out_mode)
{
    if (!out_mode)
        return -1;
    ApmPerformanceMode mode = ApmPerformanceMode_Invalid;
    Result rc = apmGetPerformanceMode(&mode);
    if (R_FAILED(rc))
        return (int)rc;
    *out_mode = (int)mode;
    return 0;
}

static int apm_io_set_boost(void)
{
    return (int)apmSetPerformanceMode(ApmPerformanceMode_Boost);
}

static int apm_io_set_normal(void)
{
    return (int)apmSetPerformanceMode(ApmPerformanceMode_Normal);
}

const ApmIo *apm_io_switch(void)
{
    static const ApmIo io = {
        .get_mode = apm_io_get_mode,
        .set_boost = apm_io_set_boost,
        .set_normal = apm_io_set_normal,
    };
    return &io;
}
