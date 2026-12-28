# Changelog - `bokalmaga/kaiDockPerf`

## v1.0.15-oc — Live In-Game Focus Detection
* **Smarter Background & Home Menu Detection:** Hooked games now report their live focus state directly through the mailbox (`nn::oe::GetCurrentFocusState()`), so pressing the Home button or suspending a game immediately drops clocks back to stock.
* **Frozen-Game Safety Check:** Verifies that the in-game hook's call counter is actively advancing before trusting its focus flag, preventing a paused or frozen game from holding boosted clocks.
* **Automatic Unhooked Fallback:** Smoothly falls back to system play-event tracking whenever a game does not use the hook module.

## v1.0.14-oc — Instant Launch Focus Recognition
* **Faster Boost on Game Launch:** Snapshots system play events at the exact moment a game starts so older Home Menu events never delay or block your game from boosting right away.
* **Cleaner Overlay Transitions:** Keeps your game's boost active until an explicit exit or overlay focus transition occurs after launch.

## v1.0.13-oc — Switch 1 Game Detection & Plugin Coexistence
* **Switch 1 Backward-Compatible Title Support (`0100...`):** Added automatic play-event fallback detection so Switch 1 games running on Switch 2 are recognized, listed in `dockperf-ui.nro`, and boosted properly.
* **Better Multi-Plugin Stability:** Opens `ro:dmnt`, `ldr:dmnt`, and `pm:dmnt` sessions only when needed and closes them immediately afterward, avoiding session exhaustion when running alongside other KaiHEN plugins.
* **Mid-Game Clock Protection:** Ignores temporary system query hiccups so your boosted clocks never dip unexpectedly mid-session, and caps failed Build ID retries to reduce background overhead.

## v1.0.12-oc — Play Boosted on Battery Power
* **Battery Boost Mode (`Off`, `Down to 50%`, `40%`, `30%`, `20%`):** Previously, boosted handheld clocks only worked while plugged into a charger. You can now set a custom battery safety floor so your game stays boosted on battery power and automatically drops back to safe stock speeds once your battery reaches your chosen percentage.
* **Quick Battery Boost Toggle in the Overlay:** Cycle or disable your Battery Boost limit directly inside `dockperf.ovl` without closing your game.
* **Clearer Power & Hold Status Lines:** Improved on-screen power indicators (`Power: Battery boost`, `Plug in the charger`) and standardized `RAM` clock labels for easier reading.

## v1.0.11-oc — Modular Architecture & Cleanhouse Audit
* **Smaller, Cleaner Binaries:** Enabled dead-code removal across the background plugin, in-game hook, overlay, and Homebrew configuration app for smaller files and faster loading.
* **Long-Term Reliability:** Split the codebase into clean, modular components and expanded automated safety tests so future updates are faster to build and less prone to regressions.

## v1.0.8-oc — Lower Background Overhead & Lag-Free Saves
* **~75% Less Idle CPU Traffic:** Reduced how often the background service checks system clocks while sitting on the Home Menu or when no profile is active, saving battery and leaving more CPU headroom for games.
* **Lag-Free Settings Saves:** Moved microSD `config.ini` writes off the main clock loop so saving per-game profiles or global settings never pauses the overlay or delays clock updates.
* **Safe Clock Stepping:** Preserved strict hardware ramp-up (`Memory -> GPU -> CPU`) and ramp-down (`CPU -> GPU -> Memory`) ordering alongside atomic config saves.

## v1.0.7-oc — Snappier Overlay & Standard Controls
* **Faster, Lighter Overlay Rendering:** Cached overlay text labels so UI strings only redraw when clocks, temperatures, or settings actually change.
* **Standard Switch 2 Overlay Controls:** Removed redundant exit buttons so pressing `B` or using `ZL + ZR + D-Pad Down` works just like every other Ultrahand overlay.

## v1.0.6-oc — Smooth Overlay Exit Fix
* **Seamless Return to Gameplay:** Fixed a navigation issue where closing `dockperf.ovl` could leave you stuck in `ovlmenu`—pressing `B` now exits cleanly straight back into your game.

## v1.0.5-oc — Complete In-Game Overlay Controls
* **Live Clock & Thermal Tuning in the Overlay:** Added live CPU, GPU, and RAM clock selectors, temperature limit controls, an instant **Apply** button, and real-time hardware telemetry directly inside `dockperf.ovl`.
* **Stability Fixes:** Resolved an overlay crash when adjusting clock settings on the fly.

## v1.0.3-oc & v1.0.4-oc — Ultrahand Overlay Launch for Switch 2
* **Introduced `dockperf.ovl`:** Added the dedicated Switch 2 Ultrahand/Tesla overlay (`sdmc:/switch/.overlays/dockperf.ovl`) alongside `dockperf.nso` and `dockperf-ui.nro` so you can monitor temperatures and tune per-game performance without leaving your game.

## v1.0.2-oc — Initial Switch 2 Overclock Release
* **Per-Game & Global Performance Profiles:** Launched the initial Switch 2 build with background clock enforcement (`dockperf.nso`), automatic docked/handheld profile switching, thermal safety limits, and the Homebrew configuration app (`dockperf-ui.nro`).
