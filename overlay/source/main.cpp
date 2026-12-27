// DockPerf overlay: live clocks, temperature and power; pick Mode / CPU / GPU / RAM, then press "Apply & Save".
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

#include "labels.hpp"

namespace {

bool hasBuildId(const uint8_t id[DOCKPERF_BUILD_ID_SIZE]) {
    for (int i = 0; i < DOCKPERF_BUILD_ID_SIZE; ++i) {
        if (id[i] != 0) return true;
    }
    return false;
}

bool sameKey(const DockPerfKey& a, const DockPerfKey& b) {
    return a.kind == b.kind && std::memcmp(a.key, b.key, sizeof(a.key)) == 0;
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

// A list item that runs action when A is pressed. The action says whether it used the press.
template <typename Action>
tsl::elm::ListItem* addButton(tsl::elm::List* list, const char* title, const char* value, Action action) {
    auto* item = new tsl::elm::ListItem(title, value);
    item->setClickListener([action](u64 keys) {
        return (keys & HidNpadButton_A) && action();
    });
    list->addItem(item);
    return item;
}

// One of the CPU / GPU / RAM rows.
struct ClockRow {
    const char* title;
    int rate;                               // RateCpu, RateGpu or RateMem
    uint32_t DockPerfProfile::*hz;          // the profile field it edits
    uint32_t mask;                          // its bit in set_mask
    tsl::elm::ListItem* item = nullptr;
    uint32_t shownHz = UINT32_MAX;          // what the item currently shows
};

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
    uint8_t batteryFloor = 0;    // 0 = off; sent only by Apply & Save
    bool batteryDirty = false;
    u64 lastTick = 0;
    unsigned ticks = 0;

    char lineApp[80] = "App ID: None (Home)  Profile: System";
    char lineClocks[128] = "CPU ---  GPU ---  RAM --- MHz";
    char lineSensors[80] = "Temp: --  Power: --";
    char lineStatus[80] = "Status: Standby";
    char applyNote[24] = "";

    ClockRow clocks[3] = {
        { "CPU", RateCpu, &DockPerfProfile::cpu_hz, DockPerfField_Cpu },
        { "GPU", RateGpu, &DockPerfProfile::gpu_hz, DockPerfField_Gpu },
        { "RAM", RateMem, &DockPerfProfile::mem_hz, DockPerfField_Mem },
    };
    tsl::elm::CategoryHeader* profileHeader = nullptr;
    tsl::elm::ListItem* modeItem = nullptr;
    tsl::elm::ListItem* limitItem = nullptr;
    tsl::elm::ListItem* batteryItem = nullptr;
    tsl::elm::ListItem* applyItem = nullptr;
    uint32_t shownLimit = UINT32_MAX;
    char shownApply[32] = "";

    const char* profileTitle() const {
        return targetingGame ? "Active Game Profile" : "Default Profile";
    }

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

    // Global settings, read every fourth refresh.
    void refreshGlobal() {
        DockPerfGlobal global;
        if ((ticks % 4) != 0 || !client_get_global(&client, &global)) return;
        dockPerfOn = global.enabled != 0;
        if (!batteryDirty) {
            batteryFloor = global.battery_floor_pct;
        }
        if (!limitDirty) {
            tempLimit = global.soc_limit_c;
        }
    }

    // Which profile to edit: the running game's, or the default.
    void refreshProfile() {
        DockPerfKey wanted{};
        targetingGame = hasStatus && (status.flags & DockPerfStatus_Running) && hasBuildId(status.build_id);
        if (targetingGame) {
            wanted.kind = DockPerfKey_Build;
            std::memcpy(wanted.key, status.build_id, DOCKPERF_BUILD_ID_SIZE);
        } else {
            wanted.kind = DockPerfKey_Default;
        }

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
    }

    void refreshData() {
        hasStatus = client_status(&client, &status);
        refreshGlobal();
        refreshProfile();
        ++ticks;
    }

    void syncStatusLines() {
        labels::formatAppLine(hasStatus, status, profile.mode, lineApp, sizeof(lineApp));
        labels::formatClockLine(hasStatus, status, saved, lineClocks, sizeof(lineClocks));
        labels::formatSensorLine(hasStatus, status, lineSensors, sizeof(lineSensors));
        std::snprintf(lineStatus, sizeof(lineStatus), "Status: %s",
                      labels::statusText(client.state == ClientOffline, hasStatus, status, dockPerfOn, batteryFloor != 0));
    }

    // Item values are only set when they change.
    void syncItems() {
        if (profileHeader) {
            profileHeader->setText(profileTitle());
        }
        if (modeItem) {
            modeItem->setValue(labels::modeName(profile.mode));
        }
        char buf[32];
        for (ClockRow& row : clocks) {
            const uint32_t hz = profile.*row.hz;
            if (row.item && hz != row.shownHz) {
                row.shownHz = hz;
                labels::formatRate(hz, buf, sizeof(buf));
                row.item->setValue(buf);
            }
        }
        if (applyItem) {
            // A result note wins, so that "Failed" shows while the change is still pending.
            const char* text = applyNote[0] ? applyNote : (dirty || limitDirty || batteryDirty) ? "Pending changes" : "";
            if (std::strcmp(text, shownApply) != 0) {
                std::snprintf(shownApply, sizeof(shownApply), "%s", text);
                applyItem->setValue(shownApply);
            }
        }
        if (batteryItem) {
            labels::formatBatteryFloor(batteryFloor, buf, sizeof(buf));
            batteryItem->setValue(buf);
        }
        if (limitItem && tempLimit != shownLimit) {
            shownLimit = tempLimit;
            labels::formatTempLimit(tempLimit, buf, sizeof(buf));
            limitItem->setValue(buf);
        }
    }

    void syncLabels() {
        syncStatusLines();
        syncItems();
    }

    // After any edit: drop the old "Saved" / "Failed" note and redraw.
    bool edited() {
        applyNote[0] = '\0';
        syncLabels();
        return true;
    }

    // Temperature limit and battery boost are global settings; only what was edited is changed.
    bool sendGlobal() {
        DockPerfGlobal global;
        if (!client_get_global(&client, &global)) return false;
        if (limitDirty) {
            global.soc_limit_c = tempLimit;
            global.soc_resume_c = tempLimit - 10;   // clocks resume 10 C under the limit
        }
        if (batteryDirty) {
            global.battery_floor_pct = batteryFloor;
        }
        return R_SUCCEEDED(client_set_global(&client, &global));
    }

    bool apply() {
        if (!dirty && !limitDirty && !batteryDirty) {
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
            if (limitDirty || batteryDirty) {
                if (sendGlobal()) {
                    limitDirty = false;
                    batteryDirty = false;
                } else {
                    ok = false;
                }
            }
            std::snprintf(applyNote, sizeof(applyNote), ok ? "Saved" : "Failed");
        }
        syncLabels();
        return true;
    }

    void drawStatus(tsl::gfx::Renderer* renderer, s32 x, s32 y) {
        renderer->drawString(lineApp, false, x + 10, y + 20, 16, renderer->a(tsl::style::color::ColorText));
        renderer->drawString(lineClocks, false, x + 10, y + 40, 15, renderer->a(tsl::style::color::ColorHighlight));
        renderer->drawString(lineSensors, false, x + 10, y + 60, 15, renderer->a(tsl::style::color::ColorText));
        renderer->drawString(lineStatus, false, x + 10, y + 80, 15, renderer->a(tsl::style::color::ColorDescription));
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

        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32, s32) {
            drawStatus(renderer, x, y);
        }), 94);

        profileHeader = new tsl::elm::CategoryHeader(profileTitle());
        list->addItem(profileHeader);

        modeItem = addButton(list, "Mode", "Docked", [this] {
            profile.mode = labels::nextMode(profile.mode);
            profile.set_mask |= DockPerfField_Mode;
            dirty = true;
            return edited();
        });

        for (ClockRow& row : clocks) {
            row.item = addButton(list, row.title, "System (Auto)", [this, &row] {
                profile.*row.hz = nextOfferedRate(&client, row.rate, profile.*row.hz);
                profile.set_mask |= row.mask;
                dirty = true;
                return edited();
            });
        }

        limitItem = addButton(list, "Temp Limit", "--", [this] {
            if (!tempLimit) return false;   // not read yet
            tempLimit = labels::lowerTempLimit(tempLimit);
            limitDirty = true;
            return edited();
        });

        batteryItem = addButton(list, "Battery Boost", "Off", [this] {
            batteryFloor = labels::nextBatteryFloor(batteryFloor);
            batteryDirty = true;
            return edited();
        });

        applyItem = addButton(list, "Apply & Save", "", [this] { return apply(); });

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
