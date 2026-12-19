# Windows CommandSim discovery

This check belongs to the Windows Dozen renderer. The Game menu calls the native
`CommandSimPackage.ready` method before a match. Loose checkouts still use their
descriptor's bin path. Other games and players do not acquire a CommandSim grant.

**No Windows application is approved.** The renderer rejects a named packaged
Command application with its simulation descriptor before loading extensions.
The Game exporter's independent `scripts/windows_export.py` gate remains required.
Do not use the local app, an environment variable or a receipt from the player
to supply `approved` in `command_sim_policy.h`. A future release needs all of the
following.

* Review the actual application inventory including resource-edited executables,
  renderer role, launcher pins, architecture, separate Command.pck, simulation
  DLL, descriptor, extension list and Dozen files. Keep the installation
  immutable during launch. Require the exporter and source pins to agree.
* Launch from the physical application directory with no bin directory. Use
  local DOS paths within ordinary Windows path limits. The standalone is
  Command.exe. The launcher starts Command.exe.portable.exe or Command.exe.avx2.exe
  with the explicit absolute sibling pack first. The narrow argument check
  accepts the default standalone, an explicit pack, windowed or fullscreen,
  a GPU index and user arguments after either delimiter. The supervised GPU
  contract applies separately.
* Verify the actual package and process on Windows before approval. Test changed
  working directory before and after startup, bin shadows, preloads, missing
  models, absent registration, duplicate modules, changed inputs and explicit
  missing-library overrides. Confirm the physical renderer PID, module mapping,
  file digest, registration and a playable match. The exporter currently targets
  x86_64 only. The arm64 descriptor is a separate case.

Godot sets up the project before core module initialization. At that point the
renderer checks the mounted descriptor and pins both files by reading their
handles with writes and deletion denied. This cannot authenticate the executable
itself or prove which bytes Godot read earlier. That requires independent launch
custody starting before process creation. The menu rechecks the directory,
the pinned paths, the unique loaded image in this PID, the initialization
symbol owner, open extension and available native class. It permits only
the simulation extension and the built-in Command binding. The hash covers the
locked file on disk, not relocated memory. Remaining asset checks stay in Game.

Run the portable checks from `studio/engine` in a private build directory.

```
c++ -std=c++17 -Wall -Wextra -Werror -pedantic tests/command_sim_policy.cpp -o "$OUT/check-simulation"
"$OUT/check-simulation"
```

These tests use a fake platform adapter. Recheck the compiled renderer against
the pinned fork and run the Windows cases separately before release.
