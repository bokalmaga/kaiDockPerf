kaiDockPerf

A kaiHEN plugin that gives Switch 2 games docked performance
and quality in handheld play while the console is plugged in: it holds the docked clocks and tells
the game it is docked. Unplug, and the game is told handheld again and the clocks go back.

In plain language

DockPerf is an optional tool for a modified Switch 2. When the console is plugged in and held in
your hands, it can let a game behave more like it does in the dock. The on-console app shows what
is happening and lets you choose settings; you do not normally need to edit configuration files.
The game must be closed while the app is open. Most settings take effect the next time you start a
game; permission-list changes need a reboot and another Kaihen start.
This is experimental software, not an official Nintendo or kaiHEN product. Faster settings can
make the console hotter or unstable, and the software has only been tried on a limited number of
consoles and games. Read the safety information below before installing. If you are not comfortable
with those risks, do not install it.

Overview

For players: the app has pages for live status, games, settings, the game-loading module and its
permission list, and the log. Long names and messages wrap to the screen. Game titles are shown
when available; otherwise the app says “Unknown game.” Long identifiers are shortened for easier
reading. Important warnings appear before the controls they apply to.
For developers: kaiDockPerf is a kaiHEN plugin, an in-game attach module, and a text-console NRO
frontend. The frontend edits dockperf.ini through plugin IPC when the backend is available,
falls back to editing the file when it is offline, and makes kaihen.ini whitelist changes
transactionally. See docs/DESIGN.md for architecture and docs/TESTING.md
for test procedures.
Unofficial. Not part of kaiHEN or made by its authors, and not affiliated with or endorsed by
the console's maker or any game's publisher.
Overclock-Unlocked & Hardened Fork (bokalmaga/kaiDockPerf)
Built on the original kaiDockPerf by skyerday, this fork unlocks the Nintendo Switch 2's native clkrst hardware clock limits (compared against Nintendo's retail docked clocks of 998 MHz CPU / 1007.25 MHz GPU / 3200 MHz Memory) and adds stability, efficiency, and usability improvements:
• CPU: 1523.2 MHz (DockPerf preset) / 1702.4 MHz (max; retail docked is 998 MHz) or system (automatic)
• GPU: 1007.25 MHz (retail docked) / 1389.75 MHz (hardware ceiling)
• Memory: 3200 MHz (retail docked) / 3750 MHz (native LPDDR5X-7500 max)
What's New in This Fork:
• Handheld+ Mode (mode = handheld+): Keeps games rendering at their normal handheld screen resolution (Handheld, Boosted) while still unlocking boosted performance targets and locking your chosen clocks on AC power—useful for games where high TV resolutions in Docked mode lower frame rates.
• All-Session GPU Clock Locking: Resets the GPU lock retry counter as soon as clocks stabilize (now_hz == want_hz), preventing brief loading-screen resets from turning off boost mid-session while still stopping after 5 consecutive failed lock attempts (gpu_lock_max_retries = 0 allows unlimited retries).
• Safer Clock Transitions & Power Handoff: Raises Memory (EMC) speed first before GPU/CPU when boosting, lowers GPU/CPU first when returning to normal, re-asserts APM Boost if reset mid-game, and cleanly restores APM Normal mode when unplugging or exiting a game.
• Reliable Boost Startup (<= 561 MHz): Engages clock locking whenever handheld GPU clocks settle at or below 561 MHz after the 3-second launch window, catching games with lighter title screens or opening videos (306–460 MHz).
• Less microSD Card Activity: Uses stat() file timestamps so dockperf.ini is only read when modified on disk or updated via IPC instead of polling every second, and skips redundant rate-table queries when logging is off.
• Clearer Menus & Easy Build Cleanup: Features an aligned 76-column layout with plain-English status labels (Whitelist only (per-game), Clock boost: ON), automatic replacement of older Switch 2 (04...) patch entries in dockperf-seen.ini, and an X delete button in Game builds to clean up old build history.
Clock limits are not recommendations. These rates are experimental, can increase heat and power use, and may be unstable. Do not assume a rate is safe for extended play because it is exposed by the UI or accepted by the system.
Use a suitable USB-C PD power supply. On battery, raised GPU or memory clocks may reduce the CPU's effective speed. The default soc_limit_c = 75 is a software backoff threshold, not a hardware safety guarantee; temperature is sampled periodically and can overshoot between samples.

Disclaimer

Read this before installing. You use kaiDockPerf entirely at your own risk.
kaiDockPerf runs inside kaiHEN, an unofficial homebrew environment for the Switch 2, as a kaiHEN
plugin and as a module loaded into games. Neither is supported by the console's maker, and kaiHEN
itself is still unstable.
• Crashes. kaiHEN, the plugin or the module can crash a game, kaiHEN or the console. A game
that crashes may lose unsaved progress, and a crash while it writes a save can corrupt it. Back
up your saves.
• Bricking. kaiDockPerf writes only files on the SD card and clock rates the console itself
uses when docked, so it is not expected to damage the system. But it depends on kaiHEN, whose
risks it cannot remove: a mistake in kaiHEN's setup, or in kaihen.ini (for example loading the
module into the game that starts Kaihen), can leave the console unable to start Kaihen or a game,
and running unofficial software always carries some risk of a console that no longer works.
• Heat and hardware. It holds docked clocks while the console is handheld, which makes it
hotter than handheld play normally is. The backend gives the clocks back above soc_limit_c
(75 °C by default), but long play has not been tested extensively. Play plugged in, keep the vents
clear, and stop if the console gets hot.
• Online use and bans. Using homebrew or modified games online may break the console maker's terms and
lead to a ban of the console or account. kaiDockPerf does nothing to prevent that.
• Experimental. Originally tested on one console with Stellar Blade through KaiVesper, and
verified in this fork with Final Fantasy VII Rebirth.
The software is provided "as is", without warranty of any kind (see LICENSE). The
authors are not liable for any damage to your console, games, saves or account. If you are not
prepared to accept these risks, do not install it.

Part	Built file	Installed as
Backend plugin
	backend/build/dockperf.nso	sdmc:/kaihen/plugins/dockperf.nso
In-game module
	hook/build/subsdk	sdmc:/kaihen/bin/attach/subsdk (replaces kaiHEN's attach module; the frontend installs it)
Frontend
	ui/build/dockperf-ui.nro	sdmc:/switch/dockperf-ui.nro

The module does the attach module's work first (it gives RO the game's process handle), so
cheat engines and other plugins that use ro:dmnt keep working in the games that load it.
LayeredFS adds the module only to the games that kaihen.ini lets attach. DockPerf keeps
[modules] attach = 0 and lists each game it handles in its own [game.<program ID>] section.
Never list the game that starts Kaihen (Civilization VII for CivSwitchFS): with the module in
it, Civilization crashed when Kaihen started.
The design is in docs/DESIGN.md (繁體中文); the on-console test steps are in
docs/TESTING.md.

Requirements

kaiDockPerf is not standalone: it adds to a working kaiHEN setup. Before installing it you need:
• kaiHEN 20261201.1 on the SD card (sdmc:/kaihen/), set up as kaiHEN's own instructions say.
Later versions may work but are not tested.
• A way to start Kaihen, such as CivSwitchFS, that you have already run successfully.
• hbmenu once Kaihen runs, to open the frontend.
• A Switch 2 game to use it with: only games whose program ID starts with 04 load the module.
Games run through KaiVesper work too (see Install).
If you cannot yet start Kaihen and reach hbmenu, set that up first: this project does not cover it.

Build

Needs Docker and the ounce-devkit image, built from
ouncebrew/ounce-devkit and tagged
ounce-devkit:latest. The kaiHEN headers come from the third_party/kaihen submodule, pinned to
kaiHEN 20261201.1, because the devkit's libkaihen predates ro:dmnt's application memory commands.
Tested with ounce-devkit at commit 707bcc9, its image built on 2026-11-28, and kaiHEN 20261201.1.
The image's install.sh fetches the newest libounce, ouncevk and libkaihen packages when the image
is built, so a newer image may get newer libraries; if the build fails, that is the first thing to
check.
sh
git clone --recursive https://github.com/bokalmaga/kaiDockPerf.git   # or: git submodule update --init
cd kaiDockPerf
for d in backend hook ui; do    # ui carries hook/build/subsdk: build hook first
  docker run --rm --user $(id -u):$(id -g) -v "$PWD":/work -w /work ounce-devkit:latest \
    make -C $d DEVKITPRO=/opt/devkitpro
done
sh tests/run.sh    # host checks (needs a host C compiler): backend logic, frontend file handling
Use code with caution.
sh tools/release.sh [version] does the same from a clean build and packs
dist/kaiDockPerf-<version>.zip, laid out as the SD card is. Pushing a tag v* has GitHub
Actions (.github/workflows/release.yml) build or restore the cached devkit image at commit
