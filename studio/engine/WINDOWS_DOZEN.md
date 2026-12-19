# Private Windows Mesa trial

Use a private x86-64 Windows engine checkout with the combined One renderer. The two vendor-independent files are experimental. Acquire them through the local build owner. Do not redistribute them or register an ICD. No payload is in this repository.

Set `COMMAND_WINDOWS_DZN_DIR` to an absolute directory containing only the approved `dzn_icd.json` and `vulkan_dzn.dll`. The manifest resolves its DLL relative to itself. Keep this environment variable set during kit creation and packaging. Use isolated `KIT`, `COMMAND_KITS` and output directories.

1. Run Studio's `engine/kit.sh windows` from the private engine checkout, then point `KIT-windows` at its resulting engine kit. The optional define in the copied registration source enables both activation hooks only on Windows.
2. From Studio run `./build.sh windows` or the Windows lane of `./build.sh all --output <private-folder>`. For an existing compatible single player, use `python3 -B engine/windows_dozen.py <folder-containing-game.exe>` instead. Staging checks the compiled marker and pins, verifies both files and refuses to overwrite an existing payload. Build All checks each installed profile. Source provenance and the normal CPU profile digest checks remain necessary.
3. Set `COMMAND_KITS` to the private parent of `windows/`. Use Studio's `build` tool with `kind=windows`. The Mac tools verify the pair again and include it next to the executable in both the folder and ZIP. A legacy kit remains usable without the opt-in. A missing payload for an opted-in player fails.
4. In a limited Windows session, run the staged game against its project, then the relocated exported EXE and PCK. Use no Vulkan environment settings or renderer overrides. If the preview template lacks path overrides, run inside an isolated copy with the project beside the executable. The Studio tools themselves are macOS-only. This checks the shared Windows player entry, not a Windows port of those tools.

The core hook holds the two pinned files open, clears inherited ICD selectors and sets process-local `VK_DRIVER_FILES` before Vulkan initialization. It requires full One and disables renderer fallback. The scene hook checks the mapped DLL, current Vulkan physical device, Mesa Dozen driver ID and a hardware DXGI LUID before game scripts. A startup present may precede that check. A headless run still checks the payload and cannot provide graphics evidence. This uses the system Vulkan loader. No desktop pass eligibility changes.

## Gates

The Windows build checks static imports in the unsigned x64 player before staging.
The AI helper is built separately. From `studio/engine`, set `OUT` to a private build
folder and compile the same host checker with
`rustc --edition=2021 check_windows_imports.rs -o "$OUT/check-imports.exe"`.
Run it on each freshly linked executable before signing. It checks the DLL names and
unbound lookup tables and rejects compiler runtime DLLs, delay imports and bound imports.
Prebuilt profiles, the selector and the AI helper need separate checks.
Startup, dynamic library loading and the AI handshake still require Windows tests.

Run `python3 -B -m unittest test_windows_dozen test_pi_build test_target_receipt` and
`cargo test --offline --locked --manifest-path host/Cargo.toml --target-dir ../target/host`
from this directory. On a Mac with a built Studio checkout, also run the existing `graphics_check.rs` harness.
Use a disposable output and confirm an altered driver, changed manifest, absent pair and incompatible player each stop the Windows export.

For the 142-frame One sweep use `GODOT_ONE_TRACE=1`, `DISTANCE=4`, fixed 60 Hz, 1920×1080 and a separate user folder per run. Record the player PID, actual mapped DLL path and SHA-256, loader output and Windows per-PID GPU Engine 3D counters. Use a complete matching project or pack in each negative control. Change one copy of the driver and remove the manifest from a different copy. Both must refuse before device creation.

`python3 -B check_windows_dozen.py PREVIEW EXPORT BAD_DRIVER MISSING_MANIFEST` reads the four capture folders. Each contains the harness status in `done`, per-adapter `g0`, `g1`, `g2` folders with `stdout` and `stderr`, and a `report` with lines `GPU N PID P MAPPED PATH SHA256` and positive GPU counter samples `GPU N pid_P_luid_0xHHHHHHHH_0xLLLLLLLL_phys_0_eng_E_engtype_3d VALUE`. The verifier pairs by observed LUID and requires eight sampled images per GPU, 142 matched graph and present IDs, the expected screen/depth transitions and no renderer error. These receipts cannot establish physical scanout or timing.

## Repackaging prebuilt content

For a project whose source textures are unavailable, preserve the complete Studio-cooked pack, including its raw atlas, icon, import sidecars and cache. Copy it to `.command/windows.pck` in a fresh private project with the same `project.godot`. Pass its independently recorded lowercase SHA-256 as `windows_pack_sha256` to `build` with `kind=windows`. The tool checks the private copy before creating the ZIP. The normal kit and driver checks still run. Omitting the option uses the source importer. Other targets reject the option.

This action packages an existing PCK. It does not validate the source project, run the game, supply external GDExtension DLLs or include loose content. Verify the input pack's file manifest separately and use a fresh destination without existing executable sidecars. Use `python3 -B engine/check_windows_pack.py /path/to/command-tools /path/to/verified.pck` with the same kit environment for rejection and ZIP checks. Run `python3 -B engine/check_export_icon.py /path/to/command-tools /path/to/icon.png` to exercise normal source export.

## Supervised GPU selection

Ordinary Windows builds leave `COMMAND_DOZEN_SUPERVISED` undefined. Defining it as
zero also leaves selection unchanged. A value of 1 requires the Dozen player and
an independent `dozen_supervisor_provider.h` at compile time. No such provider
or transport ships with the kit. Keep supervision disabled until the provider,
IPC, launch, termination and recovery paths have separately passed review.

A trusted build must supply these functions in `DozenIdentity` through that header.

```cpp
bool receive_child_grant(Grant &out, Boot &current);
bool consume_child_grant(const Grant &seen, Boot &current);
```

The first call obtains an authenticated grant for this child from a trusted
supervisor. The second spends that exact grant before the final device check.
Both obtain fresh boot identity independently of the message. Refuse missing
data, replay, a changed child, expiry or uncertain delivery. Never derive
authority from the command line, environment or a player-generated receipt.

Before launch the supervisor must enumerate hardware afresh, reject ambiguous
PCI and LUID matches, and retain the unfiltered Vulkan slot including software
entries. The supervised Windows command line requires one exact `--gpu-index`
followed by a single digit from 0 to 3 before either `--` or `++`. The core
hook retokenizes the full Windows command line using the same API as the
platform entry. It rejects padded, repeated, malformed and user-only selectors
and compares against the parsed engine value. At scene initialization the
actual Vulkan device, raw slot and hardware DXGI identity must agree with the
grant. Headless runs cannot pass. A startup present may precede this check.

The supervisor-side `dozen_broker.h` is independent of the player. One authority
must own the ledger across child processes, with one launch outstanding. Issue
a fresh unpredictable nonce and a short absolute deadline in GetTickCount64
milliseconds. Keep the original process handle and independently authenticate
the connected peer. Provide both live handles with limited query and synchronize
rights. The Windows observer checks PID and the full creation FILETIME. The peer
handle cannot come from a PID asserted in a request. Serialize provider access,
keep the handles valid, and cancel on timeout or transport loss. The in-memory
ledger ends with the supervisor. Recovery needs verified prior-child termination
and a fresh trust epoch or a durable independent replay ledger.

Run these local tests from `studio/engine` with a fresh private output path.

```sh
c++ -std=c++17 -pthread -Wall -Wextra -Werror -pedantic tests/dozen_identity.cpp tests/dozen_broker.cpp -o "$OUT/dozen-checks"
"$OUT/dozen-checks"
x86_64-w64-mingw32-clang++ -std=c++17 -Wall -Wextra -Werror -pedantic -fsyntax-only tests/dozen_identity.cpp tests/dozen_broker.cpp
```

These checks use synthetic observations. Real boot identity, GPU activity,
presentation, graphics ownership and runtime qualification require independent evidence.
