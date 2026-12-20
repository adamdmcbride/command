# Command Engine Studio for Windows: release, updates and logs

Owner requests R-0691 to R-0694 (2026-12-19). Branch `claude/studio-win-dist`.

- Package the studio so other people can use it, Windows first.
- Give them updates.
- Give us logs on how it performs and what people do with it.

Decisions (R-0692):

- Updates and downloads come from **GitHub Releases**.
- Logs are sent only after the person says yes on first run. A switch turns them off, and **Send report** sends a bundle on request.
- Logs hold **performance**, **crashes and errors** and **feature use**. They never hold prompts, game text or files.
- R-0693: every package carries the newest upstreams and all of our commits.
- R-0694: R-0414 holds for now. Existing GDScript stays where it is fast enough. The new release pieces are written in Rust.

This replaces the earlier "private use only, no updater" line in `docs/SHARED_REPO_PLAN.md`, for the studio.

## What Command Engine Studio is, and where each part stands on Windows

| Part | Where | Windows today |
| --- | --- | --- |
| AI tools: MCP server and command line (`ces mcp`, `ces <tool>`) | `studio/src/tools` | **Builds and runs** as `ces.exe`. MCP initialize, tools/list and `new_game` passed on the PC. The file layer `own.rs` has a Windows version, `own/windows.rs`, which refuses symbolic links and junctions. |
| Physics (Box3D), modelling (manifold, bevels, smoothing), animation, land, paths and crowds, game AI, sound, talk (Ink) | `studio/src/*`, `box3d`, `manifold` | Builds, as part of `ces.exe` and the engine. |
| JavaScript game rules (QuickJS-ng) and web pages | `studio/script`, `studio/web` | Builds. |
| Command's battle simulation (`CommandBattle`) | `studio/battle` → `sim/core` | Built by `build.sh windows`. Earlier Dozen runs on the PC: 491/491 hashes, and 60,259 sim checks bit-identical to the Mac. |
| World and effects graphics, adaptive graph, binding classes | `studio/graphics`, `studio/binding` | Built by `build.sh windows`. Adaptive graph runs on Windows are still open in `TASK_OWNERSHIP.md`. |
| Our Godot engine without its editor | `tools/command-godot/GodotRevision` 13c17c4d7 | **Kit built** on the M3 with llvm-mingw 20261215 (`engine/kit.sh windows`). `godot_windows.cpp` now calls `command_tools()`, as the Mac does, so the engine program also answers tool commands. |
| Studio window | `studio/app` (`main.gd`, `release.gd`) | Runs from its project folder with `--path`. The installed edition adds the consent dialog, update button, log switch and Send report. |
| `play`, `check`, `state`, `model` (runs a game) | `studio/src/tools/game.rs` | Needs the Windows engine beside `ces.exe`. **Games are not sandboxed on Windows**: macOS uses `sandbox-exec` and Windows has no counterpart yet. Planned: AppContainer or a restricted job object. |
| `build` for Windows, Mac, Pi, web and phones | `studio/src/tools/build.rs`, `engine/host` | Mac-hosted today: lipo, codesign and the Apple SDKs. On Windows, only the Windows target can work. Not yet tried. |
| Local AI `make`: Hunyuan image-to-3D, TRELLIS, pictures and sounds | `studio/inference`, `src/tools/make.rs` | Apple Silicon and MLX/Metal only. **Needs a Windows route** (CUDA or DirectML). |
| World generation and Cesium tiles | `src/tools/world*.rs`, `sim/tiles_godot`, `tools/asset_studio` | Rust world code builds. Cesium is Mac-only (`COMMAND_STUDIO_CESIUM`). |
| Gameplay add-ons (BAR/Recoil adapter) | `studio/addons`, `src/tools/gameplay.rs` | Builds. Add-on runners are Unix programs; Windows runners are not done. |
| Mesa/Dozen graphics route (Vulkan on D3D12) | `studio/engine/WINDOWS_DOZEN.md` | Private trial, not in this package. The package uses the GPU's own Vulkan driver. |
| Sign-in to Claude / ChatGPT (`ces ask`) | `src/tools/ask.rs` | Unix only (`#[cfg(unix)]`). **Not on Windows yet.** |

## The package

`studio/release/launcher` is one Rust crate (sha2 and serde_json only) with three programs:

- **`command-studio.exe`** is installed as `Command Engine Studio.exe`. It is the installer, launcher, updater and log sender in one. It uses only tools that come with Windows 10 1803 or later: `curl.exe`, `tar.exe`, `reg.exe` and `powershell.exe`.
- **`studio-package`** (Mac) makes a release.
- **`studio-logs`** (Mac) fetches the logs and reports on them, for us.

An installed studio looks like this. It installs per user, with no administrator rights:

```
%LOCALAPPDATA%\Programs\Command Engine Studio\
  Command Engine Studio.exe   current.txt   release.json
  app-0.3.0\  ces-engine.exe (Godot + studio C++ + Rust)  ces.exe (console tools, MCP)  command-studio.exe
              window\ (the studio window)  version.json  release.json  LICENSE  THIRD_PARTY.md
%LOCALAPPDATA%\Command Engine Studio\
  settings.json (send_logs, asked)  install-id (random)  logs\events-YYYYMMDD.jsonl  logs\godot-*.log  staging\  pending.json
```

- **Install:** `CommandEngineStudio-Setup-<v>.exe` is the launcher with the app zip on its end. Opening it:
  - unpacks the app into `app-<v>`;
  - adds Start menu and desktop shortcuts;
  - adds an uninstall entry under HKCU;
  - starts the studio.
  `--setup --root DIR --no-shortcuts --quiet` installs without shortcuts or registry entries; the tests use it.
- **Update:**
  - The studio window starts `--download-update` in the background. It reads `https://github.com/<repo>/releases/latest/download/latest.json`.
  - If there is a newer version, it downloads the zip, checks its SHA-256, unpacks it into `app-<new>` and writes `pending.json`.
  - A **Restart for version X** button appears. On the next start the launcher switches `current.txt`, replaces its own program by renaming, and keeps only the new version and the one before.
  - A running studio is never written over.
- **Uninstall:** use Windows Settings → Apps, or run `--uninstall`. `--purge` also removes the logs and settings.

## Logs

Three writers add lines to `logs\events-<date>.jsonl`. Each line carries `v`, `t`, `kind`, `install`, `session`, `app` and `from`.

| From | Kinds |
| --- | --- |
| launcher | `session_start` (CPU, threads), `session_end` (exit code, seconds), `crash` (code and the last 60 lines of the Godot log), `installed`, `updated`, `update_ready`, `update_failed`, `consent`, `report` |
| studio window (`release.gd`) | `system` (OS, GPU, driver, renderer, RAM, screen), `perf` every 60 s (fps, worst frame, slow frames, memory, video memory), `action` (button names; a game's name is recorded as `open_game`) |
| `ces` (`src/tools/usage.rs`) | `tool`: name, `mcp` or `cli`, milliseconds, ok, and the first line of the error if it failed |

- Before writing, the user's folder paths and username are replaced (`%USERPROFILE%`, `user`).
- Logs stay on the PC for 14 days.
- With the person's yes, the launcher sends new lines at each start to the address in `release.json` `log_url`.
- With no `log_url`, nothing is sent, and Send report saves a zip the person can send by hand.
- The Mac studio writes these logs only when `COMMAND_STUDIO_DATA` is set. Its behaviour is otherwise unchanged.

**Receiver:** `studio/release/receiver` holds a Cloudflare Worker and an R2 bucket on the free tier.

- `POST /v1/events` and `POST /v1/report` receive.
- `GET /v1/list` and `GET /v1/get` read, and need the `READ_TOKEN`.
- Deploying it needs the owner's Cloudflare account (see `wrangler.toml`).

**Reading:**

```bash
studio-logs pull --url https://<worker> --token <READ_TOKEN>
studio-logs report
```

The report covers versions, machines, frame rate by graphics card, tools (calls, failures, median and slowest 5%), window actions, the commonest errors and crashes. `studio-logs report <folder>` reads any folder of events, such as the PC test logs.

## Making a release

```bash
# 1. engine kit (only when the Godot pin changes), from a checkout of the pin:
studio/engine/kit.sh windows -j10        # llvm-mingw on PATH; Python >= 3.10 with scons and zstandard
# 2. the engine program, console tools and launcher:
KIT=<godot>/bin/kit GODOT_CPP=<godot-cpp 7d69bf214> GODOT_API=<its extension_api-4-8.json> COMMAND_KITS=<private> studio/build.sh windows
cargo build --release --target x86_64-pc-windows-gnu --bin command-tools --features own-zlib
(cd studio/release/launcher && cargo build --release --target x86_64-pc-windows-gnu)
# 3. the release folder (refuses a checkout behind main or a kit not from the pin):
cd studio && cargo run --release --manifest-path release/launcher/Cargo.toml --bin studio-package -- --version 0.3.0 \
  --engine <kits>/windows/game.exe --tools target/x86_64-pc-windows-gnu/release/command-tools.exe \
  --launcher release/launcher/target/x86_64-pc-windows-gnu/release/command-studio.exe --out <fresh folder> --log-url https://<worker>
# 4. publish: a GitHub release tagged v0.3.0 with the four files (owner approves publishing)
```

Rust's `x86_64-pc-windows-gnu` target with llvm-mingw needs `libgcc.a` and `libgcc_eh.a`. They are an empty archive and llvm-mingw's `libunwind.a`, passed with `-L native=` (`CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUSTFLAGS`).

## Keeping it current (R-0693)

- `studio-package` refuses to package if the checkout lacks a commit of `main`, has uncommitted changes, or the kit was built from a different Godot revision than `GodotRevision`. Set `STUDIO_GODOT_REVISION` when building the kit.
- Still to do: merge the newest upstream Godot into our engine. Then check three.js, Blender and every other upstream the studio carries against its newest release before each package, and list them in `version.json`.

## Not done yet

- Publishing: the GitHub project (R-0604 "command") and the Cloudflare log receiver both need the owner's go-ahead.
- Code signing: without it, Windows SmartScreen warns on first open. A certificate costs money, which the private-use rule rules out for now.
- Not on Windows yet: `ask`/sign-in, local AI `make`, game sandboxing, and `build` for other platforms.

## PC test, 2026-12-19 (test builds 0.3.0 and 0.3.1, GTX 1070 Ti / Arc B580 / Radeon PC, `C:\Users\adamd\command-build\claude-studio-win\t1`)

These steps were run on the PC.

Passed:
- Install with `--setup --root --no-shortcuts --quiet`.
- `ces.exe help`.
- `ces-engine.exe help`, through the new `command_tools` hook.
- `ces.exe new_game` and MCP initialize/tools/list.
- The studio window started headless through the launcher. It exited 0 and logged `system`, `session_start` and `session_end`.
- Consent yes.
- Upload correctly refused with no receiver.
- `--check-update` found 0.3.1. `--download-update` downloaded it, checked its SHA-256 and unpacked it.
- The restart switched to 0.3.1 and kept 0.3.0. A second check found no further update.
- Send report saved a scrubbed zip.
- `tool` events were written.

Fixed during the test:
- On Windows, `ask`, `local` and `keep` fell through to the engine. The studio window then started itself again and again. They now answer empty.
- The uninstall command was quoted by Rust for `cmd`. It now uses `raw_arg`. This fix is not re-run.

Fixed in the second round. Re-run on the PC afterwards, and all of these pass: install, `new_game`, `play` headless, `check`, tool events,
the update download and apply, Send report, and uninstall.
- `play` read random bytes from `/dev/urandom`. It now uses `getrandom`, the system's own random source.
- File checksums ran `/usr/bin/shasum`. They now use the `sha2` code built into `ces`.
- Paths carried Windows' `\\?\` prefix, which Windows refuses as a program's starting folder. `own::Real` now drops the prefix.
- `res://` paths were written with backslashes. `game::res` now writes forward slashes.
- Errors from the Windows `own` layer and from engine starts now name their path.
- Uninstall: `cmd` now gets the line through `raw_arg`.

Not a fault: `ces.exe` "disappearing" was the first install failing on a folder left locked by a test that kept running. It was not Defender.
- The test harness passes JSON through stdin (`-`), because PowerShell 5.1 strips the quotes.

## 2026-12-19, later: v0.3.0 published, full source, drivers

- v0.3.0 was built from main `0bccbe784`, with the freshness check passed (`test_build: false`), and published at
  https://github.com/adamdmcbride/command/releases/tag/v0.3.0. The PC downloaded it from GitHub, its checksum matched, it
  installed, reported itself up to date, and uninstalled.
- The public repository holds the full source in the same layout as this one: `studio/`, `godot-engine/` (our engine at `13c17c4d7`), `sim/`,
  `dispatcher/`, `tools/command-godot/`, and the scripts and docs the build reads. A fresh clone builds `ces`.
- `drivers/` holds our graphics drivers and libraries, shared with Command OS. They are made by `scripts/export_command_drivers.py`, and
  `drivers/MANIFEST.json` records each source commit.
- Shortcuts and the Apps list entry, tested on the PC with a throwaway folder and a test registry key:
  - Install makes both shortcuts and the entry.
  - Uninstall removes exactly what `made.json` lists. Before this fix, any uninstall deleted a real install's shortcuts and entry by name.
  - An install from 0.3.0, in the usual place with no `made.json`, still loses its shortcuts and entry on uninstall.
- The world-export test no longer fails when run in parallel: 0 of 8 runs, down from about 1 in 4.
- Not on Windows yet: AI sign-in, local AI model making, a sandbox for games being checked, building other platforms from Windows,
  and a native Windows build of the studio (it is cross-built on a Mac). The Cloudflare log receiver is not deployed. The release is not code-signed.

## 2026-12-19: v0.3.1 published (R-0709)

- Built from main `d842f824c` with the freshness check passed (`test_build: false`), reusing the Windows kit, which is unchanged since 0.3.0. Launcher version 0.3.1.
  https://github.com/adamdmcbride/command/releases/tag/v0.3.1 is now GitHub's latest release.
- PC, fresh 0.3.1 install: install, launcher version, real release settings (GitHub, no test address), new game, headless play,
  check, tool events and uninstall all passed.
- PC, after publishing: a real 0.3.0 install downloaded from GitHub found 0.3.1, downloaded and verified it, switched on restart
  (the launcher too), reported no further update, played a game and uninstalled. The 0.3.1 Setup from GitHub matched `SHA256SUMS`.

## Packaging needs the engine kit's Godot revision

`studio-package` refuses to package an engine with no record of the Godot it was built from. It reads
`STUDIO_GODOT_REVISION`, or else a `godot_revision` file beside the engine (`--engine`), and that revision must match
`tools/command-godot/GodotRevision`. The Windows kit build writes the file. 0.3.0 and 0.3.1 were packaged before this check
existed: their `kit_godot` is empty. Their kit was built from `13c17c4d7`, the pin.
