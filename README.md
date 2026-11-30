# Tribes 2: Static Recompilation

Static recompilation of **Tribes 2** (Dynamix / Sierra, 2001) from its
shipping Windows executable, `Tribes2.exe` 25034 (the last patch, and the 2004
free release built on it), to native C. No emulator and no wrapper DLLs: the
Torque engine, its TorqueScript VM and its OpenGL renderer run as lifted C,
calling the real `opengl32.dll`.

Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain,
branch `main`.
The host follows the [Sim Theme Park recomp](https://github.com/sp00nznet/simthemepark-recomp)'s.

![Training 1, in the mission: the recompiled game drawing through OpenGL](docs/screenshots/training1-ingame.png)

## Getting Started

You need **your own copy**: the `GameData` folder of an install of Sierra's
free release of Tribes 2 (`tribes2gsi.exe`, 539 MB, version 25034). The 2001
CD's `GameData` lifts too, but its SecuROM helper quits every mission after
10 seconds, so Setup refuses it. Nothing from the game is in this repository
or downloaded for you; everything is built on your machine from your copy.
Windows only for now.

1. Download this repository (the green **Code** button, then **Download ZIP**)
   and unzip it somewhere with 3 GB free.
2. Double-click **`Setup.cmd`**. It asks before installing anything (Python,
   pefile and capstone, CMake, Ninja, the Visual Studio 2022 Build Tools),
   fetches pcrecomp (`main`) beside this folder, asks for
   your `GameData` folder, then catalogs, lifts and builds (20 to 40 minutes,
   once). A rerun skips finished steps; the details go to `setup.log`.
3. Play with **`Tribes 2 (recomp).cmd`** in that folder. It runs offline
   (`-nologin`): the WON servers are gone. The first run shows the license and
   asks for a warrior name.

`setup.sh` only says that there is no Linux or macOS build yet. Building by
hand, the command line and the headless flags are in
**[docs/building.md](docs/building.md)**.

## Status

**v0.2.0-dev: in game, in a window of any size.** Training 1 runs to its
end: the bomber drop, the HUD tutorial and, past the tutorial, the Victory box
and the debrief. (The early return to the menu seen before was the mission's
own "abort" timer: the test run posted W, which in Tribes 2's ESDF layout is
*next weapon*, so the player never reached the health patches.
[bringup.md](docs/bringup.md) has the details.)

| Stage | State |
|---|---|
| Lift | 1 module, 26,042 functions, 0 errors, 6 `aam` unimplemented; pcrecomp `disasm32.py` + `drive32`, seeds from relocated code pointers, no IDA |
| Host (`build\tribes2.exe`, 32-bit, `native32`) | 298 imports bound, 0 unresolved; Miles (`mss32`), Immersion (`IFC22`) and `opengl32` load natively |
| Start-up: volumes (`.vl2`), scripts, prefs, card profiles | works |
| Renderer | the game's OpenGL device on the real driver, at the window's size (Hor+) |
| License screen, main menu, warrior setup, training menu | work |
| Training 1 | runs to its end (Victory, debrief); the middle is not yet played by hand |
| Sound | Miles is the real one; `--headless` runs are muted |
| Online | not possible: the WON/Sierra servers are gone |
| Headless (`--headless --shot / --record`) | works: a private desktop, frames read back from the GL back buffer |
| Setup.cmd | works from a fresh clone |
| Linux, macOS | no build yet |
| Conformance harness | none yet; the checks are headless runs ([docs/testing.md](docs/testing.md)) |

[bringup.md](docs/bringup.md) is the log of each wall and its fix, and
[ROADMAP.md](ROADMAP.md) what comes next.

## What the remaster adds

Run it as before; `--classic` gives the original 800x600 window and nothing below.

- **The window** is pcrecomp's shared presenter's (`present_attach`: the game
  keeps drawing its own OpenGL into it): drag it to any size and the game
  follows (the canvas, every menu and HUD, the GL viewport); **F11** or
  **Alt+Enter** for borderless fullscreen, **F10** for the settings menu; the
  place and the settings are kept in `tribes2.ini` beside the program.
- **Any resolution and widescreen**: the window's size is the game's
  (`--res 1920x1080` for the first window). The menus and the HUD lay out at
  16:9 and 21:9.
- **Hor+ field of view**: the base FOV (`[display] fov=90`, `--fov`) is the
  4:3 one, widened with the window (106 at 16:9, 121 at 21:9, which the
  armor's camera holds to 120).
- **An Xbox controller** through the presenter's mapper (`controller.ini`):
  left stick moves (ESDF), right stick looks, right trigger fires, left
  trigger jets, A jumps.
- **Offline-safe**: the game's own restart and Sierra's updater are never
  started.

| | |
|---|---|
| ![21:9, the HUD tutorial](docs/screenshots/hud-21x9.png) | ![16:9, the training menu](docs/screenshots/training-16x9.png) |
| ![Training 1's Victory](docs/screenshots/training1-victory.png) | ![The pad's trigger: a disc at the player's feet](docs/screenshots/pad-fire.png) |

## Speed

Measured with `--fps` (frames presented per 5 s) on the GPU test VM (RX 6700,
OpenGL in session 0), the generated C at `/Od`: menus 265-335 fps; in
Training 1, 33-51 fps at 800x600 and 41-64 fps at 1920x1080, so the lifted
code, not the GPU, sets the pace. No WARP figure: Windows' software OpenGL
(GDI Generic) is refused by the engine as unaccelerated.

## Screenshots

Recorded headlessly by the recompiled game.

| | |
|---|---|
| ![HUD tutorial](docs/screenshots/training1-hud.png) | ![Training menu](docs/screenshots/training.png) |
| ![Main menu](docs/screenshots/main-menu.png) | ![Loading Training 1](docs/screenshots/loading-training1.png) |

A run at a glance, one frame every 10 s (menu, loading, the drop, the tutorial, back to the menu):

![Contact sheet of a Training 1 run](docs/screenshots/training1-contact.png)

## Documentation

- [docs/building.md](docs/building.md): building by hand, the command line, the headless flags
- [docs/testing.md](docs/testing.md): the headless checks
- [docs/bringup.md](docs/bringup.md): every wall so far and its fix
- [ROADMAP.md](ROADMAP.md), [CHANGELOG.md](CHANGELOG.md), [CONTRIBUTING.md](CONTRIBUTING.md)

## Contributors

See **[CONTRIBUTORS.md](CONTRIBUTORS.md)** for who did what.

## License

MIT for this repository's own code ([LICENSE](LICENSE)). Tribes 2 is ©
Dynamix / Sierra; none of its files, and nothing generated from them, is in
this repository ([NOTICE.md](NOTICE.md)).
