// Text and value rules for the DockPerf overlay. No Tesla or IPC code, so it builds on a host too.
// Include after client.h and rates.h.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace labels {

inline const char* modeName(uint8_t mode) {
    switch (mode) {
        case DockPerfMode_System:       return "System";
        case DockPerfMode_Docked:       return "Docked";
        case DockPerfMode_Handheld:     return "Handheld";
        case DockPerfMode_HandheldPlus: return "Handheld+";
        default:                        return "Unknown";
    }
}

inline uint8_t nextMode(uint8_t mode) {
    return (mode + 1) % 4;
}

// The next lower temperature limit offered, wrapping back to the highest.
inline uint32_t lowerTempLimit(uint32_t current) {
    static const uint32_t limits[] = { 75, 70, 65, 60, 55, 50 };
    for (uint32_t limit : limits) {
        if (limit < current) return limit;
    }
    return limits[0];
}

// Battery boost choices, safest first: off, then how far the battery may drain.
inline uint8_t nextBatteryFloor(uint8_t current) {
    static const uint8_t floors[] = { 0, 50, 40, 30, 20 };
    const unsigned count = sizeof(floors) / sizeof(floors[0]);
    for (unsigned i = 0; i < count; ++i) {
        if (floors[i] == current) return floors[(i + 1) % count];
    }
    return 0;
}

inline void formatBatteryFloor(uint8_t floor, char* out, size_t size) {
    if (floor) {
        std::snprintf(out, size, "Down to %u%%", static_cast<unsigned>(floor));
    } else {
        std::snprintf(out, size, "Off");
    }
}

inline void formatRate(uint32_t hz, char* out, size_t size) {
    if (hz == 0) {
        std::snprintf(out, size, "System (Auto)");
    } else {
        rates_format(hz, out, size);
    }
}

inline void formatTempLimit(uint32_t celsius, char* out, size_t size) {
    if (celsius) {
        std::snprintf(out, size, "%u\u00B0C", static_cast<unsigned>(celsius));
    } else {
        std::snprintf(out, size, "--");
    }
}

inline void formatAppLine(bool hasStatus, const DockPerfStatus& status, uint8_t mode, char* out, size_t size) {
    if (hasStatus && (status.flags & DockPerfStatus_Running) && status.program_id != 0) {
        std::snprintf(out, size, "App: %016llX  Profile: %s",
                      static_cast<unsigned long long>(status.program_id), modeName(mode));
    } else {
        std::snprintf(out, size, "App ID: None (Home)  Profile: %s", modeName(mode));
    }
}

// "RAM 2133", or "RAM 2133\u21923200" while the saved rate is not the live one yet.
inline void formatClock(const char* name, uint32_t liveHz, uint32_t savedHz, char* out, size_t size) {
    const unsigned live = liveHz / 1000000u;
    const unsigned saved = savedHz / 1000000u;
    if (saved && saved != live) {
        std::snprintf(out, size, "%s %u\u2192%u", name, live, saved);
    } else {
        std::snprintf(out, size, "%s %u", name, live);
    }
}

inline void formatClockLine(bool hasStatus, const DockPerfStatus& status, const DockPerfProfile& saved,
                            char* out, size_t size) {
    if (!hasStatus || !(status.cpu_hz || status.gpu_hz || status.mem_hz)) {
        std::snprintf(out, size, "CPU ---  GPU ---  RAM --- MHz");
        return;
    }
    char cpu[32], gpu[32], mem[32];
    formatClock("CPU", status.cpu_hz, saved.cpu_hz, cpu, sizeof(cpu));
    formatClock("GPU", status.gpu_hz, saved.gpu_hz, gpu, sizeof(gpu));
    formatClock("RAM", status.mem_hz, saved.mem_hz, mem, sizeof(mem));
    std::snprintf(out, size, "%s  %s  %s MHz", cpu, gpu, mem);
}

inline void formatSensorLine(bool hasStatus, const DockPerfStatus& status, char* out, size_t size) {
    if (!hasStatus) {
        std::snprintf(out, size, "Temp: --   Power: --");
        return;
    }
    char temp[32] = "--";
    if (status.soc_mc != INT32_MIN) {
        std::snprintf(temp, sizeof(temp), "%d / %d\u00B0C",
                      static_cast<int>(status.soc_mc / 1000),
                      static_cast<int>(status.soc_limit_mc / 1000));
    }
    std::snprintf(out, size, "Temp: %s   Power: %s", temp,
                  (status.flags & DockPerfStatus_Plugged) ? "Charger"
                  : (status.flags & DockPerfStatus_Holding) ? "Battery boost" : "Battery");
}

// Why clocks are not held, from the flags every backend sends.
inline const char* reasonFromFlags(uint32_t flags, bool dockPerfOn, bool batteryBoost) {
    if (!dockPerfOn)                        return "DockPerf is off";
    if (flags & DockPerfStatus_Holding)     return "Holding custom clocks";
    if (!(flags & DockPerfStatus_Running))  return "No game running";
    if (flags & DockPerfStatus_Hot)         return "Too hot: cooling down";
    if (!(flags & DockPerfStatus_Plugged) && !batteryBoost) return "Plug in the charger";
    if (flags & DockPerfStatus_RealDocked)  return "Docked: system clocks";
    if (!(flags & DockPerfStatus_Focus))    return "Game not in focus";
    if (flags & DockPerfStatus_Failed)      return "Failed: restart the game";
    if (!(flags & DockPerfStatus_Plugged))  return "Battery: low or starting";
    return "Waiting to start";
}

inline const char* statusText(bool offline, bool hasStatus, const DockPerfStatus& status,
                              bool dockPerfOn, bool batteryBoost) {
    if (offline)    return "Offline (INI fallback)";
    if (!hasStatus) return "Connecting to backend...";

#ifdef DOCKPERF_STATUS_REASON_SHIFT   // newer backends also say why clocks are not held
    // Indexed by DockPerfReason; index 0 comes from an older backend.
    static const char* const reasons[DockPerfReason_Count] = {
        "Standby", "Holding custom clocks", "No game running", "DockPerf is off",
        "This mode does not hold clocks", "Cannot find the game", "Game not in focus", "Plug in the charger",
        "Power mode unknown", "Docked: system clocks", "Battery below floor", "No temperature reading",
        "Too hot: cooling down", "Clock change failed", "Waiting to start",
    };
    const uint32_t reason = (status.flags >> DOCKPERF_STATUS_REASON_SHIFT) & 0xFFu;
    if (status.flags & DockPerfStatus_Warm) return "Warm: GPU stepped down";
    if (reason != 0 && reason < DockPerfReason_Count) return reasons[reason];
#endif

    return reasonFromFlags(status.flags, dockPerfOn, batteryBoost);
}

} // namespace labels
