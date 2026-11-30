# Testing

There is no conformance harness yet (ROADMAP). The checks are headless runs,
on a private desktop that is never shown, muted, so they work over RDP and
never touch a screen.

1. **The bind.** `build\tribes2.exe` with no `--run`: expected
   `[bind] 0x00400000: ... 0 unresolved` (298 imports).
2. **The license screen.**
   `build\tribes2.exe --headless --run --watchdog 120 --shot 60 eula.bmp -- -nologin`
   writes `[shot] 800x600 -> eula.bmp`; the picture is the license text.
3. **Training 1.** Clicks through the license, warrior setup and the training
   menu (`--click X,Y@S`), then posted W presses (`--key 87@S`), with
   `--record t1.mp4 --watchdog 300`. Passes when the recording shows the drop
   and the HUD tutorial. `docs/screenshots/training1-contact.png` is one such
   run, a frame every 10 s.

`--watchdog S` ends a run and prints where the game was, so a hang reads as a
location rather than a timeout. `--conlog` in a `-DT2_TRACE=ON` build prints
the engine console, which is the first place to look when a script fails.

## On the farm (netlab)

The test VMs carry no game data in the recipe; the runs here copied the 25034
`GameData` to the GPU test VM (`C:\netlab\t2\game`) and ran there **over SSH**
(session 0), the only place its RX 6700's OpenGL driver is reachable (the
desktop session's display is the VirtIO GPU, whose OpenGL is GDI's 1.1, which
the engine refuses as unaccelerated). Build with `netlab build tribes2-recomp
--slot tribes2` (`-- -DT2_TRACE=ON` for `--conlog`).

4. **Training 1 to its end.** `--evalfile` with
   `CreateServer("Training1", "SinglePlayer"); localConnect(...)` at 45 s, then
   (after the HUD tutorial) `spiel2();` and
   `$player.player.setTransform(...)` within 70 m of `nameToId(MPB)`: the
   Victory box, then the training menu (`docs/screenshots/training1-victory.png`).
   With no input, `$player.hurryUp` is set 40 s after the tutorial's last line
   and the connection is gone 48 s later: the mission's own abort.
5. **Sizes.** `--res 1280x720`, `--res 2560x1080`; `--key 0x7A@S` (F11). A
   `--conlog` probe of `Canvas.getExtent()` gives the window's size.
6. **The pad's path.** `--padlook 4000,0@S+1500` turns the player (its
   transform's angle changes), `--padbutton 1@S` fires (`$mvTriggerCount0`).
