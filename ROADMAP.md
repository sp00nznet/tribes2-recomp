# Roadmap

## Next
- **A real pad, by hand.** The mapper's path into the game (the right stick
  as `$mvYaw`/`$mvPitch`, the triggers as `mouseFire`/`mouseJet`) is checked
  with posted messages (`--padlook`, `--padbutton`); no XInput pad has been
  plugged into a test machine.
- **Play Training 1 through by hand.** The end of the mission is checked by
  script (`spiel2();` and a move to the extraction team, docs/testing.md);
  the fights and the hover bike in between have not been played with real
  input yet. The HUD tutorial holds the player still until its last line.
- **Mouse look on a real desktop.** Torque reads the mouse through
  DirectInput when its window is in front; check it with the presenter's
  window (captured mouse, Alt+Tab).
- **The other four training missions** and a bot match (LAN with local bots).
- **Speed.** The generated C is built at `/Od` (`PCRECOMP_GEN_OPT=OFF`);
  try `/O2`.
- **No OpenGL on WARP.** The engine refuses Windows' software OpenGL ("GDI
  Generic", 1.1) as unaccelerated, and the test VMs without a GPU have no
  other; a WARP figure needs Mesa or Microsoft's OpenGL-on-D3D12 layer.
- **`--classic` on a desktop with an AMD card**: the original's card
  profiling then picks the Direct3D wrapper (`OpenGL2D3D.dll`); checked only
  on the NVIDIA workstation before the remaster.
- **A conformance harness** (REPO_RULES section 9): dry-run bind count, the
  license screen from `--shot`.
- **Linux**: a Wine path for the Windows build, or the host on pcrecomp's win32hle.

## Later
- Online play: the WON servers are gone; community master servers speak a
  different protocol (TribesNext), out of scope.
