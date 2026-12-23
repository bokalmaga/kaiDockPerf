#define TESLA_INIT_IMPL
#include <tesla.hpp>
#include <cstdio>
#include <cstring>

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

uint32_t nextOfferedRate(int clockIdx, const DockPerfClockRange* range, uint32_t currentHz) {
    uint32_t opts[RATES_MAX] = {0};
    unsigned count = rates_offered(clockIdx, range, opts);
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

} // namespace

class DockPerfGui : public tsl::Gui {
private:
    Client client{};
    DockPerfStatus status{};
    DockPerfGlobal globalCfg{};
    DockPerfProfile activeProfile{};
    bool hasStatus = false;
    bool hasGlobal = false;
    bool hasProfile = false;
    bool targetingGame = false;
    u64 lastTick = 0;

    char lineApp[80] = "App ID: None (Home)  Profile: System";
    char lineClocks[80] = "CPU: ---  GPU: ---  MEM: --- MHz";
    char linePower[80] = "SOC: --.- C   Battery   Boost: OFF";
    char lineStatus[80] = "Status: Standby";

    tsl::elm::ToggleListItem* enableToggle = nullptr;
    tsl::elm::ListItem* tempLimitItem = nullptr;
    tsl::elm::ToggleListItem* gpuLockToggle = nullptr;
    tsl::elm::CategoryHeader* profileHeader = nullptr;
    tsl::elm::ListItem* modeItem = nullptr;
    tsl::elm::ListItem* cpuItem = nullptr;
    tsl::elm::ListItem* gpuItem = nullptr;
    tsl::elm::ListItem* memItem = nullptr;

    void refreshData() {
        hasStatus = client_status(&client, &status);
        hasGlobal = client_get_global(&client, &globalCfg);

        DockPerfKey key{};
        if (hasStatus && (status.flags & DockPerfStatus_Running) && hasBuildId(status.build_id)) {
            key.kind = DockPerfKey_Build;
            std::memcpy(key.key, status.build_id, DOCKPERF_BUILD_ID_SIZE);
            targetingGame = true;
        } else {
            key.kind = DockPerfKey_Default;
            targetingGame = false;
        }

        hasProfile = client_get_profile(&client, &key, &activeProfile);
        if (!hasProfile) {
            std::memset(&activeProfile, 0, sizeof(activeProfile));
            activeProfile.key = key;
            activeProfile.mode = DockPerfMode_Docked;
            activeProfile.set_mask = (key.kind == DockPerfKey_Default) ? DockPerfField_All : DockPerfField_Mode;
        }
    }

    void syncLabels() {
        const char* profStr = hasStatus ? modeName(status.profile) : modeName(activeProfile.mode);
        if (hasStatus && (status.flags & DockPerfStatus_Running) && status.program_id != 0) {
            std::snprintf(lineApp, sizeof(lineApp), "App: %016llX  Profile: %s",
                          static_cast<unsigned long long>(status.program_id), profStr);
        } else {
            std::snprintf(lineApp, sizeof(lineApp), "App ID: None (Home)  Profile: %s", profStr);
        }

        if (hasStatus && (status.cpu_hz || status.gpu_hz || status.mem_hz)) {
            std::snprintf(lineClocks, sizeof(lineClocks), "CPU: %u  GPU: %u  MEM: %u MHz",
                          status.cpu_hz / 1000000u,
                          status.gpu_hz / 1000000u,
                          status.mem_hz / 1000000u);
        } else {
            std::snprintf(lineClocks, sizeof(lineClocks), "CPU: ---  GPU: ---  MEM: --- MHz");
        }

        const char* pwrStr = (hasStatus && (status.flags & DockPerfStatus_Plugged)) ? "AC Power" : "Battery";
        const char* boostStr = (hasStatus && (status.flags & DockPerfStatus_Holding)) ? "ON" : "OFF";
        if (hasStatus && status.soc_mc > -100000) {
            std::snprintf(linePower, sizeof(linePower), "SOC: %.1f C   %s   Boost: %s",
                          status.soc_mc / 1000.0f, pwrStr, boostStr);
        } else {
            std::snprintf(linePower, sizeof(linePower), "SOC: --.- C   %s   Boost: %s", pwrStr, boostStr);
        }

        const char* st = "Standby";
        if (client.state == ClientOffline) {
            st = "Offline (INI fallback)";
        } else if (!hasStatus) {
            st = "Connecting to backend...";
        } else if (status.flags & DockPerfStatus_Hot) {
            st = "Thermal limit reached (released)";
        } else if (status.flags & DockPerfStatus_Holding) {
            st = "Holding custom clocks";
        } else if (status.flags & DockPerfStatus_Running) {
            st = "Game active (waiting for hold)";
        }
        std::snprintf(lineStatus, sizeof(lineStatus), "Status: %s", st);

        if (enableToggle && hasGlobal) {
            enableToggle->setState(globalCfg.enabled != 0);
        }
        if (tempLimitItem && hasGlobal) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%d C", globalCfg.soc_limit_c);
            tempLimitItem->setValue(buf);
        }
        if (gpuLockToggle && hasGlobal) {
            gpuLockToggle->setState(globalCfg.force_gpu_lock != 0);
        }
        if (profileHeader) {
            profileHeader->setText(targetingGame ? "Active Game Profile" : "Default Profile");
        }
        if (modeItem) {
            modeItem->setValue(modeName(activeProfile.mode));
        }
        if (cpuItem) {
            char buf[32];
            formatRateLabel(activeProfile.cpu_hz, buf, sizeof(buf));
            cpuItem->setValue(buf);
        }
        if (gpuItem) {
            char buf[32];
            formatRateLabel(activeProfile.gpu_hz, buf, sizeof(buf));
            gpuItem->setValue(buf);
        }
        if (memItem) {
            char buf[32];
            formatRateLabel(activeProfile.mem_hz, buf, sizeof(buf));
            memItem->setValue(buf);
        }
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
        auto* frame = new tsl::elm::OverlayFrame("DockPerf", "1.0.5-oc");
        auto* list = new tsl::elm::List();

        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w, s32 h) {
            (void)w; (void)h;
            renderer->drawString(lineApp, false, x + 10, y + 20, 16, renderer->a(tsl::style::color::ColorText));
            renderer->drawString(lineClocks, false, x + 10, y + 40, 16, renderer->a(tsl::style::color::ColorHighlight));
            renderer->drawString(linePower, false, x + 10, y + 60, 16, renderer->a(tsl::style::color::ColorText));
            renderer->drawString(lineStatus, false, x + 10, y + 80, 15, renderer->a(tsl::style::color::ColorDescription));
        }), 90);

        list->addItem(new tsl::elm::CategoryHeader("DockPerf Settings"));

        enableToggle = new tsl::elm::ToggleListItem("Enabled", hasGlobal && globalCfg.enabled != 0);
        enableToggle->setStateChangedListener([this](bool state) {
            if (!hasGlobal) return;
            globalCfg.enabled = state ? 1 : 0;
            client_set_global(&client, &globalCfg);
            refreshData();
            syncLabels();
        });
        list->addItem(enableToggle);

        tempLimitItem = new tsl::elm::ListItem("Temp Limit", "75 C");
        tempLimitItem->setClickListener([this](u64 keys) {
            if ((keys & HidNpadButton_A) && hasGlobal) {
                int next = globalCfg.soc_limit_c + 5;
                if (next > 85) next = 65;
                globalCfg.soc_limit_c = next;
                globalCfg.soc_resume_c = next - 5;
                client_set_global(&client, &globalCfg);
                refreshData();
                syncLabels();
                return true;
            }
            return false;
        });
        list->addItem(tempLimitItem);

        gpuLockToggle = new tsl::elm::ToggleListItem("Force GPU Lock", hasGlobal && globalCfg.force_gpu_lock != 0);
        gpuLockToggle->setStateChangedListener([this](bool state) {
            if (!hasGlobal) return;
            globalCfg.force_gpu_lock = state ? 1 : 0;
            client_set_global(&client, &globalCfg);
            refreshData();
            syncLabels();
        });
        list->addItem(gpuLockToggle);

        profileHeader = new tsl::elm::CategoryHeader(targetingGame ? "Active Game Profile" : "Default Profile");
        list->addItem(profileHeader);

        modeItem = new tsl::elm::ListItem("Mode", "Docked");
        modeItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                activeProfile.mode = nextMode(activeProfile.mode);
                activeProfile.set_mask |= DockPerfField_Mode;
                client_set_profile(&client, &activeProfile);
                refreshData();
                syncLabels();
                return true;
            }
            return false;
        });
        list->addItem(modeItem);

        cpuItem = new tsl::elm::ListItem("CPU", "System (Auto)");
cpuItem->setClickListener([this](u64 keys) {
if (keys & HidNpadButton_A) {
const DockPerfClockRange* r = hasStatus ? &status.rates[RateCpu] : nullptr;
activeProfile.cpu_hz = nextOfferedRate(RateCpu, r, activeProfile.cpu_hz);
activeProfile.set_mask |= DockPerfField_Cpu;
client_set_profile(&client, &activeProfile);
refreshData();
syncLabels();
return true;
}
return false;
});
list->addItem(cpuItem);
gpuItem = new tsl::elm::ListItem("GPU", "System (Auto)");
gpuItem->setClickListener([this](u64 keys) {
if (keys & HidNpadButton_A) {
const DockPerfClockRange* r = hasStatus ? &status.rates[RateGpu] : nullptr;
activeProfile.gpu_hz = nextOfferedRate(RateGpu, r, activeProfile.gpu_hz);
activeProfile.set_mask |= DockPerfField_Gpu;
client_set_profile(&client, &activeProfile);
refreshData();
syncLabels();
return true;
}
return false;
});
list->addItem(gpuItem);
memItem = new tsl::elm::ListItem("MEM", "System (Auto)");
memItem->setClickListener([this](u64 keys) {
if (keys & HidNpadButton_A) {
const DockPerfClockRange* r = hasStatus ? &status.rates[RateMem] : nullptr;
activeProfile.mem_hz = nextOfferedRate(RateMem, r, activeProfile.mem_hz);
activeProfile.set_mask |= DockPerfField_Mem;
client_set_profile(&client, &activeProfile);
refreshData();
syncLabels();
return true;
}
return false;
});
list->addItem(memItem);
syncLabels();
frame->setContent(list);
return frame;
}
void update() override {
u64 now = armTicksToNs(armGetSystemTick());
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
