Because the previous message split mid-way outside the copy box, copying the rendered text stripped out all the Markdown formatting (#, -, |, and blank lines), collapsing everything into one giant wall of text.
Here is the entire README.md inside one single copy-paste box with proper Markdown headers, bullet lists, tables, and spacing so GitHub renders it cleanly.
README.md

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
707bcc9, run it and publish the zip as a release.

Install

Needs the kaiHEN setup in Requirements.
1. Copy the contents of the release zip's sd/ folder to the root of the SD card. That puts
dockperf.nso in sdmc:/kaihen/plugins/ and dockperf-ui.nro in sdmc:/switch/.
2. Reboot and run Kaihen, for the backend to start.
3. Set DockPerf up with the frontend, as the next section says.

Set up with the frontend

dockperf-ui.nro, started from hbmenu while no game runs, is the way to set DockPerf up: it
installs the in-game module, edits the whitelist in kaihen.ini and each game's settings. Use it rather than editing the files by hand.

First use

1. Start the game once, so DockPerf sees it, then close it.
2. Open DockPerf from hbmenu. Game support: choose Install / update DockPerf hook (kaiHEN's
own module is kept as subsdk.kaihen) and confirm Default spoof mode shows
Whitelist only (per-game); the page warns you if global attachment is on. Then allow the game in
the list with A. Never allow the game that starts Kaihen.
3. Games: open the game, set Mode to docked (or handheld+ to keep native handheld resolution
with boosted performance) and choose Save. Its Game module row shows whether the game is
allowed to load the module; this is the same permission list as step 2, so changing it in either
place is enough. To set every game at once, use Default settings instead.
4. Reboot and run Kaihen, for kaihen.ini to apply.
5. Start the game plugged in: it runs in your chosen mode. Unplug, and it goes back to handheld;
plug in again, and it boosts again. Status and Log show whether the clocks are held.

Controls

Also shown at the bottom of each page.

Button	Does
Up / Down	Move between rows; scroll on the Game support and Log pages.
A	Open a page or game; on a settings row, the next value; on Save or Remove, do it; on the whitelist, tick or untick a game.
Left / Right	On a settings row, the previous or next value.
B	Back. In a settings page, changes not saved are dropped.
X	On Game builds, delete an old build entry; on Log, read the log again.
+	Exit, from any page.


Pages


Page	What it does
Status	What the backend sees now: power, focus, clocks, temperature, whether clocks are being held, and whether the game module is connected. Identifiers are shortened. While the app runs, the program shown is the one hbmenu runs in.
Games	The games in dockperf-seen.ini, newest first. Names come from KaiVesper's folders by exefs/main's build ID and vesper.info's title=: a game staged for kaiHEN is found through sdmc:/vesper/kaihen_lfs_<host ID>.cfg and sdmc:/kaihen/contents/<host ID>/exefs/main, others under sdmc:/ns2jb-modloader/contents/*/games/*/; other names come from system titles when safe to use. If no game title is available, the app says “Unknown game.”
A game	Its own settings, saved as [build.<build ID>]: mode (system, docked, handheld, handheld+), whether to send notifications, and each clock, or "default" to use [default]'s. Clocks offer only supported presets exposed by the frontend (CPU 1523.2 / 1702.4 MHz, GPU 1007.25 / 1389.75 MHz, memory 3200 / 3750 MHz) or system; high presets are experimental, not safety-tested recommendations. The game module setting controls whether the game can load the module (reboot and Kaihen run to apply).
Default settings	[default].
Game support	Installs the module the app carries (kaiHEN's file is kept as subsdk.kaihen the first time) or restores kaiHEN's, and edits the game permission list: games already listed, games DockPerf has seen, then installed games and KaiVesper hosts not played yet. Use A to allow or disallow an entry.
Log	The end of dockperf.log. Long lines wrap; Up/Down scroll through the visible lines.

With the backend running, every change goes through its IPC and the backend writes
dockperf.ini. Without it, the app edits dockperf.ini itself. If the backend speaks another
protocol, the app only reads.

Set up by hand

The frontend writes all of this. Edit the files yourself only when you cannot use it, or for what
it does not offer: [global] and [test] in dockperf.ini.

The module and kaihen.ini

Rename sdmc:/kaihen/bin/attach/subsdk to subsdk.kaihen, copy subsdk (the release zip's
module/ folder, or hook/build/) in its place, and add the games to
sdmc:/kaihen/config/kaihen.ini:
ini
[modules]
attach = 0              ; no game loads the module unless listed below

[game.<program ID>]     ; a game DockPerf handles, 16 hex digits
attach = 1
Use code with caution.
• Only games whose program ID starts with 04 (Switch 2 games) load the module.
• Under KaiVesper the program ID is the host's: listing a host loads the module in every game it
runs.
• HEN keeps up to 64 game sections.

dockperf.ini

sdmc:/kaihen/config/dockperf.ini: the frontend's Games and Default settings pages write it. Rates
are in Hz; 0 leaves the clock to the system.
ini
[global]
enabled = 1          ; 0: the backend gives every clock back and tells games nothing
log = 1
diag = 0             ; 1: a log line every sample instead of on events and a heartbeat
interval_ms = 1000
soc_limit_c = 75     ; above this the clocks go back and the game is told handheld
soc_resume_c = 65

[default]            ; every game
mode = system        ; system: DockPerf changes nothing; docked; handheld; handheld+
notify = 1           ; send OperationModeChanged / PerformanceModeChanged when the report changes
cpu_hz = 0
gpu_hz = 1007250000
mem_hz = 3200000000

[build.A1B2C3D4E5F60718293A4B5C6D7E8F90]   ; one game, by main's build ID (any host)
mode = docked

[game.0400ABCD12340000]                    ; by program ID: under KaiVesper, every game this host runs
mode = docked
Use code with caution.
A profile applies [default], then the matching [game.*], then the matching [build.*].
An exception sets only the keys it lists. A section with a bad line is ignored whole, and the log
says which line. sdmc:/kaihen/config/dockperf-seen.ini lists the build IDs of the games
launched; the frontend's Games page edits their [build.*] sections.

[test]: every alternative, without replacing the backend

Leave it out in normal use. Each key changes what the next launch does.
ini
[test]
hook = spoof          ; none: no hooks (the module only attaches); log: hooks only count calls
                      ; and record the real values; spoof: report what the policy says
hook_method = auto    ; auto: write the jump slot directly if its page is writable, else
                      ; through kaihenWriteCode; slot: always directly; code: always kaihenWriteCode
spoof_op = 1          ; 0: GetOperationMode always reports the real value
spoof_perf = 1        ; 0: GetPerformanceMode (nn::oe and nn::apm) always reports the real value
inject = 1            ; 0: never add messages 30/31
mailbox = dmnt        ; dmnt: the backend writes the module's mailbox through ro:dmnt
                      ; poll: the module asks the backend over IPC, at most once a second
identify = ldr        ; ldr: build ID from ldr:dmnt; module: from the module's read of main's note
force_mode = none     ; docked / handheld: report that mode whatever the power and profile.
                      ; The clocks still follow the profile and the power.
Use code with caution.

When changes apply


Change	Needs
dockperf.ini	Nothing for [global] and the profiles (read when modified on disk or saved via IPC). [test] and a profile's mode reach the module at the next game launch.
The module (bin/attach/subsdk)	Closing and starting the game again.
The backend (dockperf.nso)	A reboot and a Kaihen run.
kaihen.ini (adding or removing a game)	A reboot and a Kaihen run: HEN reads it when it starts.


Uninstall and troubleshooting

To go back: in the frontend's Game support choose Restore (or put subsdk.kaihen back as
subsdk), and remove dockperf.nso.
If a game does not start or crashes at start with the module in place, add [test] with
hook = none to dockperf.ini and start it again: the module then only attaches. If it still
fails, restore kaiHEN's module. If the game that starts Kaihen crashes when Kaihen starts,
kaihen.ini lets it load the module: check [modules] attach = 0 and that the game has no
section with attach = 1.

Log

sdmc:/kaihen/logs/dockperf.log, emptied at each boot and restarted past 16 MiB. Lines to look for:

Line has	Means
config=loaded ... test_hook=...	The settings read, at start and on every change.
launch pid=... ldr_rc=... m0=...@... m1=... build_id=...	A game started; m1 is main.
module_event=registered ... module_build_id=... build_id_match=1	The module reached the backend (S1, S2); both build IDs agree (S5).
module_event=hooks modules=N found=0x.. done=0x.. failed=0x.. via_code=0x.. slots=N last_rc=...	Hooks installed (S3). Bits: 0 GetOperationMode, 1 GetPerformanceMode, 2 TryPop, 3 Pop, 4 apm, 5/6 the notification switches.
mailbox_write_rc=0x00000000 mailbox_seq=N	The backend changed what the game is told (S4).
game_real_op=.. game_real_perf=.. game_seq=.. game_injected=.. game_calls=a,b,c,...	What the module saw: the real values, the last seq delivered, the messages added, calls per hook (S4, S6).
hold_event=start, gpu_apply_observed_hz=1007250000	Clocks raised.
hold_event=release_<reason>	Clocks given back: ineligible (unplugged, HOME), docked, hot, exit, disabled, config_changed.
report_op=1 report_perf=1	The game is told docked (report_op=0 report_perf=1 in handheld+); 255 means the real value.


Credits

• skyerday/kaiDockPerf (GPL-2.0): the original kaiDockPerf implementation, architecture, and documentation upon which this fork is built.
• kaiHEN (GPL-2.0): the plugin runtime, ro:dmnt and the
attach module whose work the module repeats.
• ounce-devkit and libounce (ISC): toolchain and
system library.
• SaltyNX's ReverseNX code and
ReverseNX-RT: the module follows their approach
on Switch 1, answering GetOperationMode / GetPerformanceMode with the chosen mode and adding
the mode-change notifications so the game reads it again. No code is taken from them.
• KaiKart: its console measurements and clock code showed
that a kaiHEN program can set the clocks through clkrst, that the system puts them back after
HOME and sleep, and that on battery a raised GPU or memory clock halves the CPU's real speed
while clkrst still reads the rate set (why DockPerf holds the clocks only on power). No code
is taken from it.
• KaiVesper (GPL-2.0): the frontend reads the folders and
kaiHEN staging files it writes, to name the games it runs; its console_titles.c showed that
nsListApplicationTitle2 names Switch 2 titles. No code is taken from it.

License

GPL-2.0, as kaiHEN, whose plugin library the backend links. See LICENSE.
(Use the Copy icon at the top right of the box above so every #, -, |, and blank line copies intact!)
Once you paste this into README.md using the box's Copy button and check the GitHub preview, let me know how it looks!
