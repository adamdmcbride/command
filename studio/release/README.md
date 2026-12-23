# Studio 0.5.2 desktop release

Download the package for your computer from [GitHub Releases](https://github.com/adamdmcbride/command/releases).
Compare the file's SHA-256 with the release checksums before installing. Use trusted projects only.
The Windows and Linux editions run game code with your account's permissions.

| Computer | Install | Run |
| --- | --- | --- |
| Windows x64 | Run the Setup executable. The separate ZIP is the updater payload. | Start Command Engine Studio. The CLI is ces.exe in the version folder. |
| Apple Silicon, macOS 27.2+ | Open the disk image and drag the app to Applications. | Open Command Engine Studio. Its executable in Contents/MacOS doubles as the CLI. |
| Debian x86-64, Haswell or newer | Run `sudo apt install ./command-engine-studio_0.5.2_amd64.deb` | Open the desktop entry or run `ces`. |
| Debian 13 ARM64, Cortex-A76 including Pi 5 | Run `sudo apt install ./command-engine-studio_0.5.2_arm64.deb` | Open the desktop entry or run `ces`. |

The Windows package is unsigned. The Mac package is ad hoc signed and lacks Apple notarization.
Managed computers or operating system policy may prevent launching either package.
Windows checks the stable GitHub feed. Install previews manually. On macOS replace the app,
and on Debian install the newer package with apt. Remove the Debian package with
`sudo apt remove command-engine-studio`. The release has no log upload endpoint.

Use `ces help` to see the tools, `ces mcp` for agent access and `ces build` in a project
to export for this computer. JavaScript projects can also export a browser page with
`ces build '{"kind":"page"}'`. Other targets require separate kits. The ARM64 package
uses the One renderer for ARM64 exports unless a project explicitly selects a renderer. Pi-specific cooking and V3DV verification use the
separate pi kit. The Pi window needs X11 or Xwayland and a working Vulkan driver. Windows uses the computer's Vulkan driver. Mac exports preserve the
app-local Mesa kit.

On a Pi 5, start an exported ARM64 game with `./Game`. The default 3D starter uses
One lean. Since 0.5.1, `./Game --rendering-driver vulkan` also keeps the project's
One renderer. Re-export games made with an earlier version to update the player.
On a standard Debian installation, an explicit `--rendering-method` still takes precedence.
A managed Command OS graphics configuration may require One and Vulkan.

On Linux x86-64 with an Intel Iris 5100 and a
working HasVK Vulkan driver, the default renderer automatically uses lean lighting.
When Command OS selects its Joint V HasVK manifest and explicitly requests
the Command driver, both Studio and exported games also use the managed
Mesa frame timing path. Other x86-64 driver selections are unchanged.
Re-export games to include the new player. The package does not install a custom driver.

## Set up AI

Run `ces ask` to list installed Claude Code and Codex agents. Put their executables
on PATH or in `~/.local/bin` and reopen Studio. Windows uses native `codex.exe` and
`claude.exe` and also checks the WinGet links directory. A batch file alone will
not be detected. Use the sign-in button or run `codex login` or `claude auth login`
in a terminal. Sign in separately on each computer. Other agents can use `ces mcp`.

Native worlds work offline. For AI landmarks, install the CPU build of llama.cpp
with `llama-completion` on PATH. Use **Get AI landmarks** or `ces local get world`
to download Qwen3-0.6B-Q8_0 (640 MB) from Hugging Face. Studio verifies the
checksum before saving. Run `ces local` to see missing files. In a project, try
`ces make '{"what":"world","name":"bay","words":"a red pagoda on an island","models":1}'`.

### Optional media host

Apple Silicon Macs with enough memory can install the local picture, sound and
model tools with **Get AI media**. The native image-to-3D profiles additionally
need their own workers and weights. To use these tools from another desktop,
install this same Studio version in `/Applications` on your Mac. Check that the
desired model runs locally first. Set up a trusted OpenSSH host alias with
noninteractive login and verify its host key independently. From the client,
check `ssh -oBatchMode=yes -oStrictHostKeyChecking=yes studio-mac true`.

Set `COMMAND_STUDIO_AI_HOST=studio-mac` in the environment that starts Studio
(PowerShell uses `$env:COMMAND_STUDIO_AI_HOST = "studio-mac"`). This explicitly
routes all media requests, including agent requests, to that Mac. The service
receives the prompt, media options and any selected model input PNG (32 MiB
maximum). It returns one generated asset (128 MiB maximum). World generation
stays on the client. Only use your own trusted host and projects. An unset
variable disables this feature. The status line shows the configured host,
without testing the connection or model availability.

## Mac media helpers

The Apple Silicon app includes the existing Vision cutout helper, Hunyuan3D
worker, MLX Metal library and uv. The app keeps them in `Contents/Resources/makers`.
It installs model weights separately into the user's CommandAssetStudio directory.
AI models and worker binaries stay out of exported games. See
[third-party notices](../THIRD_PARTY.md) for the upstream software and model terms.

To rebuild the optional helpers, run these commands from the repository root on
an Apple Silicon Mac with Xcode. Use an empty build directory outside the checkout.

```sh
src="$PWD"
: "${BUILD:?Set BUILD to your build directory}"
mkdir -p "$BUILD/makers"
swiftc -O -parse-as-library tools/asset_studio/apple/command_apple_ai.swift -o "$BUILD/makers/command-apple-ai"
git clone https://github.com/ZimengXiong/Hunyuan3D-Swift "$BUILD/shape"
cd "$BUILD/shape"
git checkout --detach 292331f4d26ddb80b9dcea6bcb5629ff82f12b82
git apply "$src/tools/asset_studio/hy3d/serve.patch"
swift package resolve --force-resolved-versions
swift build -c release --build-system native --product hy3d --disable-automatic-resolution
cp .build/release/hy3d "$BUILD/makers/"
```

Use the matching MLX 0.31 series Metal library and a native Apple Silicon uv.
The package includes third-party notices alongside these helpers. The separate
C++ profiles use [studio/inference](../inference) and the checkpoint list there.

## Mac graphics

This release uses the Vulkan SDK 1.4.363.1 loader and the Apple Silicon build of
[Mesa KosmicKrisp](../../drivers/mesa/mac-windows-forks/README.md) at 2a27efacd09.
The driver's minimum OS sets the minimum for the disk image. Use the
[Mac kit instructions](../engine/MAC_MESA.md) with the matching graph, development
ICD and distribution notices. Preserve the signed graphics libraries when exporting
the Studio window. The release uses a single arm64 executable. It does not change
the local development selector or its CPU profile requirements.

## Build the Linux packages

Start in studio with the [engine kits](../engine/README.md), godot-cpp, cargo dependencies,
Rust host and target libraries, Bun, LLVM with wasm32 support and the target compiler
wrappers installed. Set KIT to the common kit prefix. Use a fresh COMMAND_KITS folder.
Run the following in Bash, once with target=linux and once with target=pi. Set WEB_CLANG
to the LLVM clang executable. Keep the player produced by build.sh separate from the
authoring executable. Only the latter dispatches CLI and MCP commands.

```bash
set -eu
target=linux
CLANG="$WEB_CLANG" ./web/build.sh
./build.sh "$target"
(
  case "$target" in
    linux)
      w=$LINUX_CLANG
      triple=x86_64-unknown-linux-gnu
      export CC_x86_64_unknown_linux_gnu="$w/clang" AR_x86_64_unknown_linux_gnu="$w/ar"
      export CARGO_TARGET_X86_64_UNKNOWN_LINUX_GNU_RUSTFLAGS="-C target-cpu=haswell" ;;
    pi)
      w=$PI_CLANG
      triple=aarch64-unknown-linux-gnu
      export CC_aarch64_unknown_linux_gnu="$w/clang" AR_aarch64_unknown_linux_gnu="$w/ar"
      export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS="$(python3 -B engine/target_receipt.py pi --mode pi5 --flags-only)" ;;
  esac
  export PATH="$w:$PATH" CLANG="$w/clang" AR="$w/ar" BOX3D_FLAGS=""
  out="target/$target"
  cargo rustc --locked --offline --release --features linux-studio --lib --crate-type staticlib --target "$triple"
  "$w/clang++" -O3 -Wl,--wrap=main release/linux_main.cpp \
    -Wl,--whole-archive "$KIT-$target/engine.a" -Wl,--no-whole-archive \
    "$out/engine/libcommand_binding.a" "target/$triple/release/libcommand.a" \
    "$out/engine/libgodot-cpp.a" $(find "$out/battle" -name '*.a') \
    $(cat "$KIT-$target/flags") -lm -ldl -lpthread -Wl,--gc-sections -s -o "$out/ces"
)
cargo run --locked --offline --release --manifest-path release/launcher/Cargo.toml \
  --bin studio-linux -- "$target" "target/$target/ces" "$COMMAND_KITS/$target/game" "stage-$target"
```

On Debian, preserve the symlink and modes when transferring the stage directory and run
`dpkg-deb --root-owner-group --build stage-linux .` or substitute stage-pi. Verify the
package after extraction as an ordinary user, including the window, project check,
native export, exported game and browser page.

## Build the Windows package

Build web assets first, then run `./build.sh windows` with the system Vulkan configuration.
Use the [Windows packaging guide](../../docs/STUDIO_WINDOWS_RELEASE.md) for the launcher
and toolchain. For the public build set the following variable **only for the command-tools
build** and pass `--kits "$COMMAND_KITS"` to studio-package with only windows/game.exe
in that folder. The digest binds the tools to the exact player. Never include private Dozen binaries.

```bash
export COMMAND_WINDOWS_SYSTEM_VULKAN_SHA256="$(shasum -a256 "$COMMAND_KITS/windows/game.exe" | cut -d' ' -f1)"
cargo build --release --offline --locked --target x86_64-pc-windows-gnu --bin command-tools --features own-zlib
```

Use a clean source checkout containing main, the matching engine kit and a new absolute
output location. Verify the kit receipt against GodotRevision before packaging.
The following commands assume a native host packager and cross-built launcher.

```bash
set -eu
export STUDIO_GODOT_REVISION="$(cut -d' ' -f1 "$KIT-windows/engine.pin")"
test "$STUDIO_GODOT_REVISION" = "$(cat ../tools/command-godot/GodotRevision)"
release/launcher/target/release/studio-package \
  --engine "$COMMAND_KITS/windows/game.exe" \
  --tools "$PWD/target/x86_64-pc-windows-gnu/release/command-tools.exe" \
  --launcher "$PWD/release/launcher/target/x86_64-pc-windows-gnu/release/command-studio.exe" \
  --out "$PWD/dist/0.5.2" --version 0.5.2 --kits "$COMMAND_KITS"
```
