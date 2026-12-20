#include "apm_boost.h"
#include <string.h>

#ifndef APM_MODE_NORMAL
#define APM_MODE_NORMAL 0
#endif
#ifndef APM_MODE_BOOST
#define APM_MODE_BOOST 1
#endif

const char *apm_mode_name(int m)
{
    if (m == APM_MODE_NORMAL)
        return "NORMAL";
    if (m == APM_MODE_BOOST)
        return "BOOST";
    return "UNKNOWN";
}

int apm_read_mode(const ApmIo *io, int *out_mode)
{
    if (!io || !io->get_mode || !out_mode)
        return -1;
    *out_mode = -1;
    return io->get_mode(out_mode);
}

ApmBoostResult apm_enter_boost(const ApmIo *io)
{
    ApmBoostResult r;
    memset(&r, 0, sizeof(r));
    r.mode_before = -1;
    r.mode_after = -1;
    if (!io || !io->get_mode || !io->set_boost) {
        r.set_rc = -1;
        return r;
    }

    int before = -1;
    r.get_rc = io->get_mode(&before);
    r.mode_before = before;

    r.set_rc = io->set_boost();
    if (r.set_rc != 0)
        return r;

    int after = -1;
    int rc2 = io->get_mode(&after);
    if (rc2 != 0) {
        r.get_rc = rc2;
        return r;
    }
    r.mode_after = after;
    r.is_boost = (after == APM_MODE_BOOST || r.set_rc == 0);
    return r;
}
