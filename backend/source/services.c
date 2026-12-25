// Opening the system services, and the results the backend returns.
#include "backend.h"

const Result ResultBadInput = MAKERESULT(Module_Libnx, LibnxError_BadInput);
const Result ResultNotFound = MAKERESULT(Module_Libnx, LibnxError_NotFound);
const Result ResultIo = MAKERESULT(Module_Libnx, LibnxError_IoError);

//----------------------------------------------------------------------------- services

void connect_service(Connection *connection, Result (*initialize)(void), const char *name, FILE *log,
                            u64 elapsed_ms)
{
    if (connection->open)
        return;
    const Result rc = initialize();
    if (!elapsed_ms || rc != connection->result)
        fprintf(log, "t_ms=%" PRIu64 " service=%s rc=0x%08" PRIx32 "\n", (uint64_t)elapsed_ms, name,
                (uint32_t)rc);
    connection->result = rc;
    connection->open = R_SUCCEEDED(rc);
}

Result initialize_firmware(void)
{
    Result rc = setsysInitialize();
    if (R_SUCCEEDED(rc)) {
        SetSysFirmwareVersion firmware;
        rc = setsysGetFirmwareVersion(&firmware);
        setsysExit();
        if (R_SUCCEEDED(rc))
            hosversionSet(MAKEHOSVERSION(firmware.major, firmware.minor, firmware.micro));
    }
    return rc;
}

Result initialize_ro(void)
{
    return kaihenOpenProcessMemoryService(&shared.services->ro_service);
}
