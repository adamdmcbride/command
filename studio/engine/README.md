# The engine

Our Godot, with the studio's code in it. It is made in two steps, so that Godot is built only when Godot changes:

1. `kit.sh all`, in a Godot checkout made for it, builds Godot for every platform: `bin/kit` (the Mac) and `bin/kit-PLATFORM`.
   `kit.sh ios windows pi` builds only those.
2. `../build.sh ios ios-simulator tvos tvos-simulator windows pi` links the studio's own code to them (a minute or two each) and puts the
   results where `ces build` looks: `~/Library/Application Support/Command Engine/kits/PLATFORM`. They are not in `ces`, which stays small.
   KIT-ios and so on are the kits' folders, beside KIT, the Mac's.

A game is then its kit's program and its own files, so `ces build` takes seconds and needs no compiler.

| Platform | Made by | What `ces build` gives |
|---|---|---|
| `ios`, `tvos` | Xcode, with Godot's iOS and `apple.patch` | an Xcode project (choose your team, press Run) and an app for the Simulator |
| `windows` | mingw-w64 with LLVM: an llvm-mingw, or what `mingw.sh` makes | a folder with the .exe, zipped |
| `pi` | Zig's clang (`pi-wrappers.sh` makes the wrappers; `pip install ziglang`) | a folder with the program, pack, `override.cfg` and `play.sh`, as a .tar.gz |

Rust needs its sources for these (`rust-src`, of the same version), as it builds its own library for each; nothing else is installed.

Build Windows locally with LLVM-MinGW and `COMMAND_PC` and `SEND_ONLY` unset. See [Windows Dozen](WINDOWS_DOZEN.md) for the graphics kit.
The old SSH relay could overwrite a PC workspace and returned only `game.exe`. Until it can reserve a fresh workspace and return a
verified player and both Dozen files together, `pc.sh` exits 78. `kit.sh` refuses a relay request for Windows, including mixed targets
and `all`, before preparing any target. Local builds for other platforms still accept an inherited `COMMAND_PC`.

### Windows inputs and offline handoff

Both local Windows steps use Cargo with the locked, offline dependencies of `engine/host`.
Use an exclusive fresh fork with no existing Windows objects, `bin/kit-windows` or `SCONSFLAGS`.
The first step checks the verbose LLVM-MinGW dry link against `host/src/windows/plan.txt`,
then asks SCons for the named object, resource and archive targets. The intermediate Godot
EXE cannot link without Studio. Both SCons commands must succeed. The printed
`bin/.windows-*` directory contains their logs. Keep failed builds for review and start in
a fresh fork. Job counts and SCons assignments still work if they preserve the reviewed plan.
`module_astcenc_enabled=yes` requires its additional archive.

The builder checks ordered archive members including expanded thin references. The final
link in `../build.sh windows` uses a fixed archive roster and checks the binding definition,
link status and executable imports before staging. Direct developer builds retain their
existing destination behavior. For an independently checked handoff, use the following
macOS cross-build route in private storage. It has no remote transport.

Build a trusted `studio-host` from this revision outside the workspace. Use a physical,
absolute, whitespace-free workspace owned by one builder. It must contain exactly these entries.

* `godot`, `godot_voxel` and `godot-cpp` are clean full local checkouts at
  `13c17c4d7`, `44ef4bf1e` and `7d69bf214` respectively.
* `src` is an Engine checkout containing exactly the tracked `studio`, `sim` and
  `dispatcher` trees. Each checkout needs its own local `.git` directory, original LF
  bytes and executable bits. Omit extra files and directories, including ignored files.
* `dzn` contains only the pinned `dzn_icd.json` and `vulkan_dzn.dll`.
* `setup.json` is a reviewed JSON object with exactly four strings, `PATH`, `HOME`,
  `CARGO_HOME` and `RUSTUP_HOME`. Use absolute directories, colon-separated for
  `PATH`. Prepare private offline caches, the Windows Rust target, Python, SCons,
  CMake and LLVM-MinGW including its target nm. Verify tool and cache contents
  independently. A setup hash only binds the configuration.

Run with the full Engine commit and independently supplied lowercase SHA-256 pins.

```
studio-host windows build ROOT ENGINE_COMMIT SETUP_SHA256
studio-host windows accept RETURN KITS RECEIPT_SHA256 PLAYER_SHA256
```

The first command reserves `ROOT/job`, checks inputs against Git, builds with ASTC
and Dozen and checks the tracked sources again. Review the successful job, source
inventories, toolchain and player independently. The receipt records hashes of
`git ls-tree -rz COMMIT` with the three paths above for Engine. Transfer
`ROOT/job/return` intact to a separate trusted location if needed. The second
command requires an independently approved receipt digest **and** player digest.
Never grant approval from the sender's output alone. Use a dedicated existing
physical `KITS` directory without a `windows` entry. The receiver rechecks all
three files and uses an exclusive rename into `KITS/windows`. A failed stage
remains private. Keep both sides free of other writers throughout.

This produces the single-player Windows layout for `COMMAND_KITS`. The exporter's
own player approval, signing, loader, graphics and runtime checks remain separate.
The retired SSH route stays disabled. Test with `cargo test --locked --offline
--manifest-path host/Cargo.toml` from this directory. The optional archived tests
also need `WINDOWS_ARCHIVED_BIN` and `WINDOWS_ARCHIVED_KIT` from the original
65-input diagnostic build and use a synthetic transfer receipt.


`apple.patch` is against our Godot. It is there for two things: Apple's Simulator has a much older GPU than any device, so shaders that
take many textures did not load (16 lightmaps are 2 there); and Godot has no Apple TV, which is its iOS built with another SDK.
`apple.mm` is what Godot leaves for an app to have.

An Apple TV has no touch and no mouse. Windows games draw with Vulkan, which any PC's graphics driver since about 2016 has. Nothing is signed: that is the
game's maker's to do, and until then Windows (Smart App Control, SmartScreen) may refuse to start the .exe on players' PCs.

## Raspberry Pi 5 (`pi`)

The Linux arm64 launcher requires Mesa V3DV Vulkan. Cross-build from a Mac with Zig's clang.
`PI_CLANG=DIR kit.sh pi` in a Godot checkout (DIR from `pi-wrappers.sh DIR PYTHON`; on the M5 that is `command-build/studio-pi/w`), then `PI_CLANG=DIR ../build.sh pi`
(Rust's standard library for `aarch64-unknown-linux-gnu`: `rustup target add`, or unpack Rust's `rust-std` tarball into the sysroot). `kit.sh pi`
leaves a 1.6 GB `engine.a`: it is the one archive of Godot's objects and libraries.

Run `ces build '{"kind":"pi"}'` to export a folder and tar. The default profile uses the one renderer at native scale. An explicit export scale remains a static project setting. For a world that must adapt to the output size, leave it native and use the game slot.
Studio reduces textures over 7680 pixels per side inside the pack and checks shader varyings. It writes `override.cfg`
beside the program. `graphics: "keep"` keeps the game's quality settings but still requires Vulkan and one.
The engine pipeline cache stays off because V3DV has crashed when reopening it.

Install `vulkan-tools` on the Pi. Start the extracted game with `./play.sh` and put game arguments after `--`.
The launcher checks that `vulkaninfo --summary` reports a single Broadcom V3D 7.1 device using V3DV Mesa.
If multiple devices appear, select the Broadcom ICD with `VK_DRIVER_FILES` first. A failed probe stops launch.
Mesa's cache uses a separate directory per renderer and driver identity under the supplied cache root.

`ces pi_check` copies the game over SSH and invokes the same launcher under the game lock. It checks the engine's
Vulkan device report before collecting frame times, shader sizes and the cache for the next build.
For developer comparisons use the binary directly or request `gles: true` in `pi_check`. That comparison skips cache baking.
Run `cargo test --release --lib tools::kits::pi` for local tests with simulated driver output.

### Rust target receipts

From the Studio directory, run a probe before a build and save its JSON alongside
the build log. Python 3.9+ and the intended Rust toolchain must be on PATH.

    python3 engine/target_receipt.py mac
    python3 engine/target_receipt.py mac --mode host
    python3 engine/target_receipt.py pi --mode pi5

The portable probe uses Cargo's target baseline. The host mode is for a local
tools build on the same Rust host triple only. Pi 5 uses Cortex-A76 with DPB
disabled. Apply the printed target_env to the matching Cargo step only. Use a
fresh target directory for each tuned trial. Keep portable binaries available
and separate. Avoid global RUSTFLAGS and CARGO_ENCODED_RUSTFLAGS overrides.

    python3 engine/target_receipt.py mac --artifact target/release/command-tools
    python3 engine/target_receipt.py pi --mode pi5 --artifact target/aarch64-unknown-linux-gnu/release/libcommand.a
    python3 -B engine/test_target_receipt.py

An observed receipt requires an exact byte match to a unique hashed Cargo output
in the original release directory. For command-tools the Command library's
fingerprint must agree as well. A stale, ambiguous or mismatched build fails.
Cargo fingerprint layout is internal and can change. Recheck after toolchain
updates. The probe describes the current source and compiler. It cannot recover
an older build's inputs. Archive build logs and receipts together. The Rust
check leaves engine, C/C++, shader, signed kit and on-device verification separate.

### Pi 5 release defaults

The Pi kit selects production, speed, full LTO, Vulkan and ASTC decoding.
Explicit SCons choices still win. Generate wrappers in a fresh folder with
`pi-wrappers.sh` to select Cortex-A76 without CCPP. Reuse that folder for
both steps in a clean build tree. Preexisting wrappers remain caller-owned.
Keep the generated `pi-kit.sha256` beside `engine.a`, flags and both zlib headers.
The Pi link step checks their digests, the overlay recipe and the compiler wrapper
CPU settings. Rebuild older kits with `kit.sh pi` from clean, dedicated fork inputs
per profile. Use generic wrappers for KIT-portable-pi and cortex_a76-ccpp for KIT-pi.
This local freshness check assumes trusted, idle inputs. Verify compiler versions,
SCons options and imported prebuilt players separately.
The Rust step applies the Pi 5 flags only to target crates. Global or
target-specific Rust flags retain precedence. `PI_RUST_PROFILE=portable`
keeps the Rust target baseline. Use the artifact receipt above to verify it.
The Pi launcher selects the pi5 shader tier after the V3DV identity check.
Device-specific experimental uploads and private ICD paths remain outside
the general exporter. Run `python3 -B engine/test_pi_build.py` for argument
and launcher tests. These checks do not build the release or measure FPS.

### Native world size and Pi pacing

The native governor starts at native size. Its own reductions and CommandDrawing's
upscale choices preserve both 1280×720 minima at the current aspect ratio. Smaller
outputs stay native. A resize rechecks the size. Calibration skips unsupported
scales and discards interrupted trials. A changed scale or scaling mode belongs
to the game. The HUD remains on the output canvas.

For a matched Pi Vulkan run set COMMAND_SHADER_TIER=pi5, COMMAND_HDR=0 and
PI_FIXED_SCALE=1 or 0.6666666666666666 before starting, including the menu.
The game slot applies the fixed size. Studio yields the root size and keeps
the existing Engine.max_fps value. COMMAND_PI_TARGET_FPS=60 also reserves rate
control without pinning size. These gates require Vulkan and a pi, pi4 or pi5
shader tier (GODOT_COMMAND_QUALITY if the tier is empty). Neither selects a
renderer. A user cap, including 30, remains in force. Without either request
the normal governor can pace a late 60 Hz game at 30. The startup message
reports the cap, never achieved performance. Check presented frames separately.

Run from studio with a C++20 compiler:

```sh
for t in steady world_resolution; do
  c++ -std=c++20 -O2 tests/$t.cpp -o "/tmp/$t" && "/tmp/$t" || exit 1
done
```

For a live regression use a private windowed 1920×1080 Vulkan project with the
Studio binding, command/steady/gpu_time=false, and the flags above. Run
tests/steady_live.gd as --script with CASE=pin and CASE=manual, then unset
PI_FIXED_SCALE and run CASE=target with COMMAND_PI_TARGET_FPS=60. Require
PROBE_END with zero violations and check the COMMAND_STEADY log. These tests
intentionally delay frames to exercise pacing. With the fixed pin enabled,
tests/drawing_resize.gd checks the root calibration guard, independent
SubViewport calibration, resize restoration and game ownership.

### Studio 4.8 stable Pi kit

Use a dedicated fork at `13c17c4d7f4fdf66e2e5888fff2754c79e7f0b2e` with no concurrent builds.
From its root, run `python3 -B /absolute/path/to/studio/engine/test_pi_overlay.py -v` before `kit.sh pi`.
The Pi step checks ten source files and seven patches, applies overwrite, guard, rows, marker, transparency, audio shutdown and the uniform allocator,
then restores their prior contents on normal exit or build failure. Start mixed platform builds from clean inputs.
An exact prepatched Pi source set is accepted for private Pi-only rebuilds. Partial or unknown edits fail closed.
After a hard interruption use `pi_overlay.py verify` via Python to check state. Preserve partial edits for review.

The Pi allocator skips a contiguous prefix of occupied shader uniform slots. Freeing a global
or instance rewinds that cursor so subsequent allocations can reuse the earliest hole.
When the buffer fills, a failed allocation leaves the instance ID available for a later retry.
Only successful reservations and releases change the allocation version.
On fork `13c17c4d7` each rewind follows the matching slot clear inside the nonnegative index guard.
Keep the old slot write in the patch hunk so a line shift cannot insert the rewind before its index exists.
Run the host compiler test as well as the overlay round trip when changing the fork. A matching hash alone can preserve a misplaced write.
Both generic and Cortex-A76 kits must be rebuilt because the receipt covers allocator.patch.
From the fork root run `python3 -B /absolute/path/to/studio/engine/test_pi_allocator.py`
with a host C++17 compiler to check capacity and reuse independently of the renderer.

One keeps its packed color buffer for opaque views. Transparent 3D views such as tree
atlas bakes need an RGBA intermediate to retain transparent pixels through tonemapping.
Changing background transparency reconfigures the view. Setting the same value twice
leaves the buffers alone. To verify on the Pi, check all 20 color and 20 normal sheets
for retained alpha, the packed main view, both transitions and repeated settings.
The global lean flag alone cannot tell which intermediate a particular view used.

The Pi kit includes an optional full-screen scaled color overwrite. It defaults off.
Set `COMMAND_PI_OVERWRITE=1` before launching the player to test the adaptive
1280×720 world blit into the 1920×1080 target. Only a full, single-view copy
without a secondary input may ignore the previous target color. The native HUD
and final presentation stay unchanged. Look for one `ONE_OVERWRITE` line.
Unset the variable and restart for the original load. Use a fresh pinned source
if an earlier four-patch Pi overlay was left applied. Do not mix prepatched
Pi checkouts with another platform. Run the overlay test from the fork root.

The guard limits texture dimensions to the smaller of 7680 and the device framebuffer limit.
`COMMAND_PI_WHOLE_ROWS=1` enables eligible single-mip uploads. `COMMAND_VK_MARK=1` or `full` is diagnostic only.
Leave markers unset for timing. The audio patch releases active playbacks after driver shutdown and before bus teardown.

Run `python3 -B studio/engine/check_audio_shutdown.py /path/to/Studio` with both the reference and candidate script-capable executables. The probe uses the dummy audio driver and exits immediately with 32 active players. The reference leak depends on shutdown timing, so repeat with separate processes. Check a real packaged battle with verbose logging too. Reject leaked playback or stream instances even if the battle itself reports success.

### Completed resource loads

All kit targets at `13c17c4d7` apply `same-worker.patch` during the inner engine
step together with the PSO patch. A queued task that finds its scene already
loaded or failed on the same worker follows the existing completion path.
In-progress recursive loads and cancellation retain the engine's handling.
Mac builds also apply both hunks of `transparent.patch` in this step to retain
alpha in transparent Lean 3D views. Pi applies them in the outer Pi step only.
All targets also apply `streaming-prepass.patch` so the streamed texture
shader uses the renderer's effective depth prepass decision. Without this,
discarded fragments can hide sky behind cutouts in Lean. On Pi this runs
after the outer overwrite patch and restores that exact input before kit stamping.
Each target applies `texture-placeholder.patch` from d3785fc548 to the pinned
`texture_rd.cpp`. Before upload, arrays, cubemaps, cubemap arrays and volumes
need placeholders matching the shader uniform. The ordinary 2D path stays
unchanged. Rebuild the kit and use `check_texture_placeholders.gd` in a
separate Studio Vulkan test project to check both initialization cycles.
The fork already contains the MultiMesh fix from `011470e852`. When
motion vectors replace the instance buffer, both 2D and 3D uniform sets
must be reacquired. Before release, draw one shared MultiMesh in both
views on Studio Vulkan, activate motion, replace the buffer and redraw.
Verify that 2D rebinds and matches the control pixels, 3D keeps drawing,
and validation is clean through shutdown.
The inner overlay checks all 22 source files together on each target
and restores the exact input on exit. Rebuild Pi kits after a change to
`pipeline_overlay.py`, which participates in the Pi recipe digest. Start with
the unmodified loader and avoid concurrent builds in that checkout.

Set `COMMAND_FORK_SOURCE` to the clean fork and run
`python3 -IB studio/engine/test_pipeline_overlay.py -v` from the Studio source
root to verify every target and restoration on success and failure.
