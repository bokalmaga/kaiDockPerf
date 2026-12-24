#include <sys/stat.h>
// DockPerf overlay: live clocks, temperature and power; pick Mode / CPU / GPU / MEM, then press "Apply & Save".
#define TESLA_INIT_IMPL
#include <tesla.hpp>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef APP_VERSION
#define APP_VERSION "1.0.6-oc"
#endif

namespace ult {
    size_t DOWNLOAD_READ_BUFFER{65536};
    size_t DOWNLOAD_WRITE_BUFFER{65536};
    size_t UNZIP_READ_BUFFER{65536};
    size_t UNZIP_WRITE_BUFFER{65536};
}

extern "C" {
#include "client.h"
#include "rates.h"
}

namespace {

const char* modeName(uint8_t mode) {
    switch (mode) {
        case DockPerfMode_System:       return "System";
        case DockPerfMode_Docked:       return "Docked";
        case DockPerfMode_Handheld:     return "Handheld";
        case DockPerfMode_HandheldPlus: return "Handheld+";
        default:                        return "Unknown";
    }
}

uint8_t nextMode(uint8_t mode) {
    return (mode + 1) % 4;
}

bool hasBuildId(const uint8_t id[DOCKPERF_BUILD_ID_SIZE]) {
    for (int i = 0; i < DOCKPERF_BUILD_ID_SIZE; ++i) {
        if (id[i] != 0) return true;
    }
    return false;
}

// The next rate to offer after currentHz. The range comes from the backend: the rates are
// limited by it, and a missing range (all zeros) is handled by rates_offered.
uint32_t nextOfferedRate(Client* client, int clockIdx, uint32_t currentHz) {
    DockPerfClockRange range;
    std::memset(&range, 0, sizeof(range));
    client_clock_range(client, clockIdx, &range);
    uint32_t opts[RATES_MAX] = {0};
    const unsigned count = rates_offered(clockIdx, &range, opts);
    if (count == 0) return 0;
    for (unsigned i = 0; i < count; ++i) {
        if (opts[i] == currentHz) {
            return opts[(i + 1) % count];
        }
    }
    return opts[0];
}

void formatRateLabel(uint32_t hz, char* out, size_t outSize) {
    if (hz == 0) {
        std::snprintf(out, outSize, "System (Auto)");
    } else {
        rates_format(hz, out, outSize);
    }
}

#ifdef DOCKPERF_STATUS_REASON_SHIFT   // newer backends also say why clocks are not held
// Why clocks are or are not held, indexed by DockPerfReason (index 0 = an older backend).
const char* const kReasonLabels[DockPerfReason_Count] = {
    "Standby", "Holding custom clocks", "No game running", "DockPerf is off",
    "This mode does not hold clocks", "Cannot find the game", "Game not in focus", "Plug in the charger",
    "Power mode unknown", "Docked: system clocks", "Battery below floor", "No temperature reading",
    "Too hot: cooling down", "Clock change failed", "Waiting to start",
};
#endif

// "MEM 2133", or "MEM 2133\u21923200" while the saved rate is not the live one yet.
void formatClock(const char* name, uint32_t liveHz, uint32_t savedHz, char* out, size_t outSize) {
    const unsigned live = liveHz / 1000000u;
    const unsigned saved = savedHz / 1000000u;
    if (saved && saved != live) {
        std::snprintf(out, outSize, "%s %u\u2192%u", name, live, saved);
    } else {
        std::snprintf(out, outSize, "%s %u", name, live);
    }
}

// The next lower temperature limit offered, wrapping back to the highest.
uint32_t lowerTempLimit(uint32_t current) {
    static const uint32_t limits[] = { 75, 70, 65, 60, 55, 50 };
    for (uint32_t limit : limits) {
        if (limit < current) return limit;
    }
    return limits[0];
}

bool sameKey(const DockPerfKey& a, const DockPerfKey& b) {
    return a.kind == b.kind && std::memcmp(a.key, b.key, sizeof(a.key)) == 0;
}

} // namespace

class DockPerfGui : public tsl::Gui {
private:
    Client client{};
    DockPerfStatus status{};
    DockPerfProfile profile{};   // the profile being edited; sent only by Apply & Save
    DockPerfProfile saved{};     // what the backend has stored, for the targets
    DockPerfKey key{};
    bool hasStatus = false;
    bool hasKey = false;
    bool targetingGame = false;
    bool dirty = false;          // the profile has changes that are not applied yet
    bool dockPerfOn = true;      // the global Enabled setting
    uint32_t tempLimit = 0;      // degrees C, 0 until read; sent only by Apply & Save
    bool limitDirty = false;
    u64 lastTick = 0;
    unsigned ticks = 0;

    char lineApp[80] = "App ID: None (Home)  Profile: System";
    char lineClocks[96] = "CPU ---  GPU ---  MEM --- MHz";
    char lineSensors[80] = "Temp: --  Power: --";
    char lineStatus[80] = "Status: Standby";
    char applyNote[24] = "";

    tsl::elm::CategoryHeader* profileHeader = nullptr;
    tsl::elm::ListItem* modeItem = nullptr;
    tsl::elm::ListItem* cpuItem = nullptr;
    tsl::elm::ListItem* gpuItem = nullptr;
    tsl::elm::ListItem* memItem = nullptr;
    tsl::elm::ListItem* limitItem = nullptr;
    tsl::elm::ListItem* applyItem = nullptr;

    // Reads the profile the backend has for the current key (the game's, or the default).
    void loadProfile() {
        if (!client_get_profile(&client, &key, &profile)) {
            std::memset(&profile, 0, sizeof(profile));
            profile.key = key;
            profile.mode = DockPerfMode_Docked;
            profile.set_mask = (key.kind == DockPerfKey_Default) ? DockPerfField_All : DockPerfField_Mode;
        }
        saved = profile;
        dirty = false;
    }

    void refreshData() {
        hasStatus = client_status(&client, &status);
        DockPerfGlobal global;
        if ((ticks % 4) == 0 && client_get_global(&client, &global)) {
            dockPerfOn = global.enabled != 0;
            if (!limitDirty) {
                tempLimit = global.soc_limit_c;
            }
        }

        DockPerfKey wanted{};
        bool game = false;
        if (hasStatus && (status.flags & DockPerfStatus_Running) && hasBuildId(status.build_id)) {
            wanted.kind = DockPerfKey_Build;
            std::memcpy(wanted.key, status.build_id, DOCKPERF_BUILD_ID_SIZE);
            game = true;
        } else {
            wanted.kind = DockPerfKey_Default;
        }
        targetingGame = game;

        // A new game or a first read: start again from what the backend has, dropping any draft.
        // Otherwise, with nothing pending, pick up outside changes every few seconds.
        if (!hasKey || !sameKey(key, wanted)) {
            key = wanted;
            hasKey = true;
            loadProfile();
            applyNote[0] = '\0';
        } else if (!dirty && (ticks % 4) == 0) {
            loadProfile();
        }
        ++ticks;
    }

    void syncLabels() {
        const char* profStr = modeName(profile.mode);
        if (hasStatus && (status.flags & DockPerfStatus_Running) && status.program_id != 0) {
            std::snprintf(lineApp, sizeof(lineApp), "App: %016llX  Profile: %s",
                          static_cast<unsigned long long>(status.program_id), profStr);
        } else {
            std::snprintf(lineApp, sizeof(lineApp), "App ID: None (Home)  Profile: %s", profStr);
        }

        if (hasStatus && (status.cpu_hz || status.gpu_hz || status.mem_hz)) {
            char cpu[32], gpu[32], mem[32];
            formatClock("CPU", status.cpu_hz, saved.cpu_hz, cpu, sizeof(cpu));
            formatClock("GPU", status.gpu_hz, saved.gpu_hz, gpu, sizeof(gpu));
            formatClock("MEM", status.mem_hz, saved.mem_hz, mem, sizeof(mem));
            std::snprintf(lineClocks, sizeof(lineClocks), "%s  %s  %s MHz", cpu, gpu, mem);
        } else {
            std::snprintf(lineClocks, sizeof(lineClocks), "CPU ---  GPU ---  MEM --- MHz");
        }

        if (hasStatus) {
            char temp[32] = "--";
            if (status.soc_mc != INT32_MIN) {
                std::snprintf(temp, sizeof(temp), "%d / %d\u00B0C",
                              static_cast<int>(status.soc_mc / 1000),
                              static_cast<int>(status.soc_limit_mc / 1000));
            }
            std::snprintf(lineSensors, sizeof(lineSensors), "Temp: %s   Power: %s", temp,
                          (status.flags & DockPerfStatus_Plugged) ? "Charger" : "Battery");
        } else {
            std::snprintf(lineSensors, sizeof(lineSensors), "Temp: --   Power: --");
        }

        const char* st = "Standby";
        if (client.state == ClientOffline) {
            st = "Offline (INI fallback)";
        } else if (!hasStatus) {
            st = "Connecting to backend...";
        } else {
            // Say why clocks are not held, from the flags every backend sends.
            const uint32_t f = status.flags;
            if (!dockPerfOn) {
                st = "DockPerf is off";
            } else if (f & DockPerfStatus_Holding) {
                st = "Holding custom clocks";
            } else if (!(f & DockPerfStatus_Running)) {
                st = "No game running";
            } else if (f & DockPerfStatus_Hot) {
                st = "Too hot: cooling down";
            } else if (!(f & DockPerfStatus_Plugged)) {
                st = "Plug in the charger";
            } else if (f & DockPerfStatus_RealDocked) {
                st = "Docked: system clocks";
            } else if (!(f & DockPerfStatus_Focus)) {
                st = "Game not in focus";
            } else if (f & DockPerfStatus_Failed) {
                st = "Failed: restart the game";
            } else {
                st = "Waiting to start";
            }
#ifdef DOCKPERF_STATUS_REASON_SHIFT
            const uint32_t reason = (status.flags >> DOCKPERF_STATUS_REASON_SHIFT) & 0xFFu;
            if (status.flags & DockPerfStatus_Warm) {
                st = "Warm: GPU stepped down";
            } else if (reason != 0 && reason < DockPerfReason_Count) {
                st = kReasonLabels[reason];
            }
#endif
        }
        std::snprintf(lineStatus, sizeof(lineStatus), "Status: %s", st);

        if (profileHeader) {
            profileHeader->setText(targetingGame ? "Active Game Profile" : "Default Profile");
        }
        if (modeItem) {
            modeItem->setValue(modeName(profile.mode));
        }
        char buf[32];
        if (cpuItem) {
            formatRateLabel(profile.cpu_hz, buf, sizeof(buf));
            cpuItem->setValue(buf);
        }
        if (gpuItem) {
            formatRateLabel(profile.gpu_hz, buf, sizeof(buf));
            gpuItem->setValue(buf);
        }
        if (memItem) {
            formatRateLabel(profile.mem_hz, buf, sizeof(buf));
            memItem->setValue(buf);
        }
        if (applyItem) {
            applyItem->setValue((dirty || limitDirty) ? "Pending changes" : applyNote);
        }
        if (limitItem) {
            if (tempLimit) {
                std::snprintf(buf, sizeof(buf), "%u\u00B0C", static_cast<unsigned>(tempLimit));
            } else {
                std::snprintf(buf, sizeof(buf), "--");
            }
            limitItem->setValue(buf);
        }
    }

    void edited() {
        dirty = true;
        noteCleared();
    }

    void noteCleared() {
        applyNote[0] = '\0';
        syncLabels();
    }

    // The temperature limit is a global setting; clocks resume 10 C under it.
    bool sendLimit() {
        DockPerfGlobal global;
        if (!client_get_global(&client, &global)) return false;
        global.soc_limit_c = tempLimit;
        global.soc_resume_c = tempLimit - 10;
        return R_SUCCEEDED(client_set_global(&client, &global));
    }

    void apply() {
        if (!dirty && !limitDirty) {
            std::snprintf(applyNote, sizeof(applyNote), "Nothing to apply");
        } else {
            bool ok = true;
            if (dirty) {
                if (R_SUCCEEDED(client_set_profile(&client, &profile))) {
                    loadProfile();   // show what the backend stored
                } else {
                    ok = false;
                }
            }
            if (limitDirty) {
                if (sendLimit()) {
                    limitDirty = false;
                } else {
                    ok = false;
                }
            }
            std::snprintf(applyNote, sizeof(applyNote), ok ? "Saved" : "Failed");
        }
        syncLabels();
    }

public:
    DockPerfGui() {
        client_open(&client);
        refreshData();
        syncLabels();
    }

    ~DockPerfGui() override {
        client_close(&client);
    }

    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("DockPerf", APP_VERSION);
        auto* list = new tsl::elm::List();

        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w, s32 h) {
            (void)w; (void)h;
            renderer->drawString(lineApp, false, x + 10, y + 20, 16, renderer->a(tsl::style::color::ColorText));
            renderer->drawString(lineClocks, false, x + 10, y + 40, 15, renderer->a(tsl::style::color::ColorHighlight));
            renderer->drawString(lineSensors, false, x + 10, y + 60, 15, renderer->a(tsl::style::color::ColorText));
            renderer->drawString(lineStatus, false, x + 10, y + 80, 15, renderer->a(tsl::style::color::ColorDescription));
        }), 94);

        profileHeader = new tsl::elm::CategoryHeader(targetingGame ? "Active Game Profile" : "Default Profile");
        list->addItem(profileHeader);

        modeItem = new tsl::elm::ListItem("Mode", "Docked");
        modeItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                profile.mode = nextMode(profile.mode);
                profile.set_mask |= DockPerfField_Mode;
                edited();
                return true;
            }
            return false;
        });
        list->addItem(modeItem);

        cpuItem = new tsl::elm::ListItem("CPU", "System (Auto)");
        cpuItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                profile.cpu_hz = nextOfferedRate(&client, RateCpu, profile.cpu_hz);
                profile.set_mask |= DockPerfField_Cpu;
                edited();
                return true;
            }
            return false;
        });
        list->addItem(cpuItem);

        gpuItem = new tsl::elm::ListItem("GPU", "System (Auto)");
        gpuItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                profile.gpu_hz = nextOfferedRate(&client, RateGpu, profile.gpu_hz);
                profile.set_mask |= DockPerfField_Gpu;
                edited();
                return true;
            }
            return false;
        });
        list->addItem(gpuItem);

        memItem = new tsl::elm::ListItem("MEM", "System (Auto)");
        memItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                profile.mem_hz = nextOfferedRate(&client, RateMem, profile.mem_hz);
                profile.set_mask |= DockPerfField_Mem;
                edited();
                return true;
            }
            return false;
        });
        list->addItem(memItem);

        limitItem = new tsl::elm::ListItem("Temp Limit", "--");
        limitItem->setClickListener([this](u64 keys) {
            if ((keys & HidNpadButton_A) && tempLimit) {
                tempLimit = lowerTempLimit(tempLimit);
                limitDirty = true;
                noteCleared();
                syncLabels();
                return true;
            }
            return false;
        });
        list->addItem(limitItem);

        applyItem = new tsl::elm::ListItem("Apply & Save", "");
        applyItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                apply();
                return true;
            }
            return false;
        });
        list->addItem(applyItem);

        // One press back to the game; changes not applied are dropped.
        auto* exitItem = new tsl::elm::ListItem("Exit", "");
        exitItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                mkdir("sdmc:/config", 0777);
                mkdir("sdmc:/config/nx-ovlloader", 0777);
                }
                if (tsl::cfg::launchCombo == 0) {
                    std::string comboStr = ult::parseValueFromIniSection(ult::ULTRAHAND_CONFIG_INI_PATH, ult::ULTRAHAND_PROJECT_NAME, "key_combo");
                    u64 parsed = comboStr.empty() ? 0 : tsl::hlp::stringToKeyCode(comboStr);
                    tsl::cfg::launchCombo = parsed ? parsed : (HidNpadButton_ZL | HidNpadButton_ZR | HidNpadButton_Down);
                }
                tsl::Overlay::get()->hide(true);
                return true;
            }
            return false;
        });
        list->addItem(exitItem);

        syncLabels();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        const u64 now = armTicksToNs(armGetSystemTick());
        if (now - lastTick >= 500000000ULL) {
            lastTick = now;
            refreshData();
            syncLabels();
        }
    }
};

class DockPerfOverlay : public tsl::Overlay {
public:
    std::unique_ptr<tsl::Gui> loadInitialGui() override {
        return initially<DockPerfGui>();
    }
};

int main(int argc, char** argv) {
    return tsl::loop<DockPerfOverlay>(argc, argv);
}
