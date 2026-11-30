# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[SemVer](https://semver.org/).

## [Unreleased]

### Fixed
- "Training 1 ends early": not a bug. The mission aborts itself 85 s after the
  HUD tutorial unless the player reaches the health patches; the test run
  posted W, which is *next weapon* in Tribes 2's ESDF layout. Training 1 now
  runs to its Victory box and debrief (docs/bringup.md). The 6 `aam` the lift
  reports are dead code (one mid-instruction site, `0x00682E74`).

### Added
- The remaster (`--classic` for the original): pcrecomp's shared presenter on
  the game's own OpenGL window (`present_attach`): any window size, followed
  by the engine through its own `setScreenMode`; F11/Alt+Enter borderless
  fullscreen, the F10 menu, `tribes2.ini`; `--res WxH`.
- Hor+ FOV (`[display] fov`, `--fov`): 106 at 16:9, 121 at 21:9 (the armor's
  camera holds 120). Menus and HUD checked at 16:9 and 21:9.
- An Xbox controller through the presenter's mapper (`controller.ini`): ESDF on
  the left stick, look on the right, fire and jet on the triggers.
- `--eval`/`--evalfile` (TorqueScript at a time), `--padlook`/`--padbutton`,
  held keys (`--key VK@S+MS`), `--fps`, `--gltrace`.

### Changed
- Re-lifted on pcrecomp main (ba8099d): 26,077 functions, 0 errors.
- The engine's `CreateProcessA` (its restart, Sierra's updater) is refused.
- `--headless` windows are never shown or maximized (session 0's OpenGL
  refuses `wglMakeCurrent` on a maximized window).
- installer.yml runs by hand only while the repository is private.

## [0.1.0] - 2026-11-20

### Changed
- Builds against pcrecomp main; the `pcrecomp-tribes2` branch is merged.

### Added
- `Setup.cmd` / `tools/setup.ps1`: tools, pcrecomp on `pcrecomp-tribes2`, the
  25034 `GameData` (checked by PE timestamp), catalog, lift, build and a
  `Tribes 2 (recomp).cmd` shortcut; tested from a fresh clone. `setup.sh`
  says there is no Linux or macOS build yet. `launcher/launcher.json` and a
  hand-run installer workflow.
- `NOTICE.md` (was `NOTICE`), `CONTRIBUTING.md`, `CONTRIBUTORS.md`,
  `docs/building.md`, `docs/testing.md`; the README in the house order.
- First boot of Tribes 2 (US retail CD, March 2001) on pcrecomp `native32`:
  `Tribes2.exe` lifted whole, 0 lift errors, no IDA. CodeWarrior build: the
  catalog seeds its virtual methods from relocated code pointers
  (`tools/catalog.py`).
- The engine runs in recompiled code: volumes, TorqueScript compile and
  execution, prefs, card profiles, the OpenGL device on the real driver,
  the license screen and the full GUI load after it.
- `--headless`, `--shot S FILE.bmp` and `--record FILE.mp4` from the GL back
  buffer (`wglSwapBuffers` redirected), `--click X,Y@S` / `--key VK@S`,
  `--conlog` (the engine console, in a `-DT2_TRACE=ON` build), `--fullscreen`,
  and `-- ARGS` for the game's own command line.
- The front end answers posted clicks: license, CD check (a mounted image),
  warrior setup, the training menu; Training 1 loads and the client enters
  it, until the CD build's SecuROM check quits the game 10 seconds later.
- Lifted build is now 25034 (Sierra's free release, unpacked from its Wise
  installer): no disc check. Training 1 runs in game: the drop, the HUD
  tutorial, movement from posted keys. Host: the console hook follows the
  new `Con::_printf` (0x00425D30); a refused mode change keeps the game in
  an 800x600 window.
