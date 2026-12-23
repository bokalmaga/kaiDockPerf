#define TESLA_INIT_IMPL
#include <tesla.hpp>
#include <cstdio>
#include <cstring>

extern "C" {
#include "client.h"
#include "rates.h"
}

namespace ult {
    std::atomic<size_t> DOWNLOAD_READ_BUFFER{65536};
    std::atomic<size_t> DOWNLOAD_WRITE_BUFFER{65536};
    std::atomic<size_t> UNZIP_READ_BUFFER{65536};
    std::atomic<size_t> UNZIP_WRITE_BUFFER{65536};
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

    tsl::elm::ListItem* statusItem = nullptr;
    tsl::elm::ListItem* clocksItem = nullptr;
    tsl::elm::ListItem* tempItem = nullptr;
    tsl::elm::ToggleListItem* enableToggle = nullptr;
    tsl::elm::ToggleListItem* gpuLockToggle = nullptr;
    tsl::elm::ListItem* modeItem = nullptr;
    tsl::elm::ListItem* tempLimitItem = nullptr;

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
        if (statusItem) {
            if (client.state == ClientOffline) {
                statusItem->setValue("Offline (INI)");
            } else if (!hasStatus) {
                statusItem->setValue("No IPC");
            } else if (status.flags & DockPerfStatus_Hot) {
                statusItem->setValue("Thermal Release");
            } else if (status.flags & DockPerfStatus_Holding) {
                statusItem->setValue("Holding Clocks");
            } else if (status.flags & DockPerfStatus_Running) {
                statusItem->setValue("Game Idle");
            } else {
                statusItem->setValue("Standby");
            }
        }

        if (clocksItem) {
            if (hasStatus && (status.cpu_hz || status.gpu_hz || status.mem_hz)) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%u/%u/%u MHz",
                              status.cpu_hz / 1000000u,
                              status.gpu_hz / 1000000u,
                              status.mem_hz / 1000000u);
                clocksItem->setValue(buf);
            } else {
                clocksItem->setValue("--/--/-- MHz");
            }
        }

        if (tempItem) {
            if (hasStatus && status.soc_mc > -100000) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.1f C", status.soc_mc / 1000.0f);
                tempItem->setValue(buf);
            } else {
                tempItem->setValue("--.- C");
            }
        }

        if (enableToggle && hasGlobal) {
            enableToggle->setState(globalCfg.enabled != 0);
        }

        if (gpuLockToggle && hasGlobal) {
            gpuLockToggle->setState(globalCfg.force_gpu_lock != 0);
        }

        if (modeItem) {
            modeItem->setText(targetingGame ? "Active Game Mode" : "Default Mode");
            modeItem->setValue(modeName(activeProfile.mode));
        }

        if (tempLimitItem && hasGlobal) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%d C", globalCfg.soc_limit_c);
            tempLimitItem->setValue(buf);
        }
    }

public:
    DockPerfGui() {
        client_open(&client);
        refreshData();
    }

    ~DockPerfGui() override {
        client_close(&client);
    }

    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("kaiDockPerf", APP_VERSION);
        auto* list = new tsl::elm::List();

        list->addItem(new tsl::elm::CategoryHeader("Live Status"));

        statusItem = new tsl::elm::ListItem("State", "...");
        list->addItem(statusItem);

        clocksItem = new tsl::elm::ListItem("CPU / GPU / MEM", "...");
        list->addItem(clocksItem);

        tempItem = new tsl::elm::ListItem("SoC Temp", "...");
        list->addItem(tempItem);

        list->addItem(new tsl::elm::CategoryHeader("Controls"));

        enableToggle = new tsl::elm::ToggleListItem("Plugin Enabled", hasGlobal && globalCfg.enabled != 0);
        enableToggle->setStateChangedListener([this](bool state) {
            if (!hasGlobal) return;
            globalCfg.enabled = state ? 1 : 0;
            client_set_global(&client, &globalCfg);
            refreshData();
            syncLabels();
        });
        list->addItem(enableToggle);

        modeItem = new tsl::elm::ListItem("Target Mode", "...");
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

        gpuLockToggle = new tsl::elm::ToggleListItem("Force GPU Lock", hasGlobal && globalCfg.force_gpu_lock != 0);
        gpuLockToggle->setStateChangedListener([this](bool state) {
            if (!hasGlobal) return;
            globalCfg.force_gpu_lock = state ? 1 : 0;
            client_set_global(&client, &globalCfg);
            refreshData();
            syncLabels();
        });
        list->addItem(gpuLockToggle);

        tempLimitItem = new tsl::elm::ListItem("SoC Temp Limit", "...");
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

        syncLabels();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        u64 now = armTicksToNs(armGetSystemTick());
        if (now - lastTick >= 500000000ULL) { // refresh every 500 ms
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
