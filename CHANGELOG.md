# Changelog - `bokalmaga/kaiDockPerf`

## v1.0.15-oc - In-Game Focus Telemetry via Hook Mailbox

### Direct In-Game Focus Reporting (`hook/source/hook.c`, `common/dockperf/protocol.h`, `backend/source/mailbox.c`)
* Added `uint32_t focus` to `DockPerfMailbox` and bumped the hook module to `MODULE_VERSION 2` to query `nn::oe::GetCurrentFocusState()` (throttled to at most 4 checks per second) directly from inside hooked games.
* Validates in `mailbox_exchange()` that hook call counters advance before trusting `box.focus`, ensuring suspended or frozen games never hold boosted clocks when backgrounded.
* Expanded `tests/test.c` host unit tests to verify mailbox focus priority and stale-mailbox fallback behavior.

## v1.0.14-oc - Launch Focus Tracking & Play-Event Epoch Fix

### Launch-Scoped Focus Tracking (`backend/source/policy.c`, `backend/source/policy.h`, `backend/source/sensors.c`, `backend/source/main.c`)
* Snapshots the `pdm:qry` play-event index (`focus_since`) whenever a new game PID launches so stale HOME Menu or prior-title events never mark a newly launched game out of focus.
* Introduces `FocusTrack` and `policy_focus_event()` to treat a newly launched game as in-focus even when `pdm:qry` lags behind `pm:dmnt`, only clearing focus on an explicit game leave event or an overlay focus event occurring after the game's own `InFocus` event.
* Added host-side unit tests in `tests/test.c` covering delayed `InFocus` events, HOME Menu pre-launch events, and overlay focus transitions.

## v1.0.13-oc - Transient Service Sessions & Launch Detection Hardening

### Transient `ro:dmnt`, `ldr:dmnt` & `pm:dmnt` Sessions (`backend/source/mailbox.c`, `backend/source/ipc.c`)
* Opens `ro:dmnt` transiently inside `mailbox_sync()` via `mailbox_exchange()` so `serviceClose(&ro)` always runs on every exit path, avoiding exhausting `ro:dmnt`'s limited session slots alongside other KaiHEN plugins.
* Opens `ldr:dmnt` and `pm:dmnt` transiently inside mutex-serialized `query_modules()` and `handle_register()` so the overlay and backend never contend for scarce debug service sessions.

### Launch Detection & Build ID Retry Guard (`backend/source/main.c`)
* Preserves active `program_id` when `pmdmntGetApplicationProcessId()` returns a transient busy error other than `NO_APPLICATION_RESULT`, preventing mid-game clock drops.
* Caps failed Build ID lookups at 5 retries per launch (`identify_tries < 5`) instead of polling `ldr:dmnt` indefinitely on titles without a readable Build ID.

## v1.0.12-oc - Battery Boost Policy & Overlay Controls

### Configurable Battery Boost Floor (`common/dockperf/protocol.h`, `backend/source/config.c`, `backend/source/policy.c`)
* Added `battery_floor_pct` (`0` = charger-only, or `50%`, `40%`, `30%`, `20%` battery floor) to `DockPerfGlobal` and persisted it in `config.ini`.
* Added dedicated `policy.c` / `policy.h` battery-hold eligibility checks and expanded `tests/test.c` host unit coverage.

### Overlay Battery Toggle & Status Readouts (`overlay/source/labels.hpp`, `overlay/source/main.cpp`)
* Added an interactive battery boost floor cycle item (`Off`, `Down to 50%`, `Down to 40%`, `Down to 30%`, `Down to 20%`) directly in the overlay.
* Updated power and hold-reason lines (`Power: Battery boost`, `Plug in the charger`) and standardized `RAM` clock labeling.

## v1.0.11-oc - Modular Architecture & Cleanhouse Audit

### Modular Backend & Frontend Split (`backend/source/`, `ui/source/`, `overlay/source/`)
* Split monolithic `backend/source/main.c` into single-responsibility modules (`services.c`, `clocks.c`, `sensors.c`, `ipc.c`, `mailbox.c`, `backend.h`).
* Split `ui/source/main.c` into an MVC structure (`app.h`, `model.c`, `actions.c`, `screens.c`, `text.c`, `ui_strings.c`) and extracted overlay formatters into `overlay/source/labels.hpp`.

### Link-Time Optimization & Buffer Hardening (`Makefile`, `overlay/source/main.cpp`)
* Enabled `-ffunction-sections -fdata-sections`, `-Wl,--gc-sections`, and automatic `.d` header dependency tracking (`-MMD -MP`) across `backend`, `hook`, `overlay`, and `ui` Makefiles.
* Consolidated duplicate UI formatting helpers, pruned dead prototypes/includes, and widened `lineClocks` to `128` bytes to eliminate `-Wformat-truncation`.
# Changelog — `bokalmaga/kaiDockPerf`

## `v1.0.8-oc` — Backend Efficiency & Concurrency

### Idle `clkrst` IPC Polling Throttle (`backend/source/main.c`)
* Added a `2000 ms` polling gate around `clkrstGetClockRate` when no game process is running (`pid == 0`) and no clocks are actively held (`!hold_active(&hold)`), caching the last observed rates in `idle_now[ClockCount]`.
* Cuts background IPC traffic by ~75% while idle on the HOME Menu without delaying active game detection or clock-hold enforcement.

### Non-Blocking MicroSD Config Saves (`backend/source/main.c`)
* Moved `Config next` off the IPC service thread stack into a `save_lock`-guarded `static Config next` buffer and moved `config_save(CONFIG_PATH, &next)` outside `shared.lock`.
* Prevents slow microSD file I/O (`fopen` -> `fwrite` -> `fclose` -> `remove` -> `rename`) from stalling the main clock-hold loop (`run()`) when saving settings from the overlay or NRO UI.

### Preserved Hardware & Persistence Safety Invariants
* Retained strict ramp-up ordering (Memory -> GPU -> CPU) and ramp-down ordering (CPU & GPU -> Memory) in `backend/source/hold.c`.
* Retained atomic temp-file replacement for `config.ini` (`backend/source/config.c`) and LRU-bounded eviction (`SEEN_MAX`) for `seen.ini` (`backend/source/seen.c`).

---

## `v1.0.7-oc` — Overlay Efficiency, Dead-Code Cleanup & Private Releases

### Cached UI Label Formatting (`overlay/source/main.cpp`)
* Added state caching (`lastCpuHz`, `lastGpuHz`, `lastMemHz`, `lastTempLimit`, `lastApplyText`) in `DockPerfGui::syncLabels()` so `snprintf` and `ListItem::setValue()` only execute when displayed values actually change.

### Link-Time Dead-Code Stripping (`overlay/Makefile`)
* Added `-ffunction-sections -fdata-sections` to `COMMON_FLAGS` to pair with `-Wl,--gc-sections`, shrinking the packaged release archive from `796 KB` to `778 KB`.

### UX & Dead-Code Cleanup (`overlay/source/main.cpp`, `ui/source/`)
* Removed the redundant custom `Exit` menu item from `DockPerfGui` so closing (`B`) or hiding (`ZL + ZR + D-Pad Down`) follows standard Switch 2 `libultrahand` behavior.
* Removed unused preprocessor macros `#define N` and `#define R` from `ui/source/client.c` and `#define UI_VERSION` from `ui/source/main.c`.

### Release Workflow & Documentation (`.github/workflows/release.yml`, `tools/release.sh`, `README.md`)
* Added `--draft` to `gh release create` so tagged builds stay private drafts while iterating.
* Documented `sdmc:/switch/.overlays/dockperf.ovl` in `INSTALL.txt` (`tools/release.sh`) and the component table in `README.md`.
