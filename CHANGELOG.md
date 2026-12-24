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
