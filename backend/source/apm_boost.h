#pragma once
#include <stdbool.h>

typedef struct {
    int (*get_mode)(int *out_mode);
    int (*set_boost)(void);
    int (*set_normal)(void);
} ApmIo;

typedef struct {
    int set_rc;
    int get_rc;
    int mode_before;
    int mode_after;
    bool is_boost;
} ApmBoostResult;

const char *apm_mode_name(int mode_enum);
int apm_read_mode(const ApmIo *io, int *out_mode);
ApmBoostResult apm_enter_boost(const ApmIo *io);
const ApmIo *apm_io_switch(void);
