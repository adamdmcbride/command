# Native game extensions

Use clean build directories and a clean godot-cpp Git checkout at
`7d69bf214ce5f4bd2a75ce9047f606bdd536e679`. Set `GODOT_CPP_DIR` to that
checkout. Configure `sim/godot` for barsim, commandnet and commandrtc,
and `sim/planet_godot` for barplanet. Both select the verified 4.8 stable
API directly from godot-cpp. Remove overrides for older API files.

Linux ARM64 builds check each linked library for C++ unload support.
When Zig omits CRT finalization, configure both builds with
`-DCOMMAND_ZIG_NO_CRT=ON` and a matching target C compiler. This supplies
the same per-library finalizer as scripts/linux-build/compose-sysroot.sh.
Leave the option off with a normal CRT or an existing atexit.o.

Run `python3 -B sim/cmake/test_check_dso.py` on the host. For a linked
file run `python3 -B sim/cmake/check_dso.py path/to/library.so ON`
(use OFF for normal CRT). The ELF check detects missing hooks and guards
the single-shim layout. It cannot prove shutdown or destructor correctness.
Verify the four loaded hashes, replay results and clean process exit on target.
