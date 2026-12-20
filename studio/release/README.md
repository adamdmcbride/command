# Studio 0.4.0 desktop preview

Download the package for your computer from [GitHub Releases](https://github.com/adamdmcbride/command/releases).
Compare the file's SHA-256 with the release checksums before installing. Use trusted projects only.
The Windows and Linux editions run game code with your account's permissions.

| Computer | Install | Run |
| --- | --- | --- |
| Windows x64 | Run the Setup executable. The separate ZIP is the updater payload. | Start Command Engine Studio. The CLI is ces.exe in the version folder. |
| Apple Silicon, macOS 27.2+ | Open the disk image and drag the app to Applications. | Open Command Engine Studio. Its executable in Contents/MacOS doubles as the CLI. |
| Debian x86-64, Haswell or newer | Run `sudo apt install ./command-engine-studio_0.4.0_amd64.deb` | Open the desktop entry or run `ces`. |
| Debian 13 ARM64, Cortex-A76 including Pi 5 | Run `sudo apt install ./command-engine-studio_0.4.0_arm64.deb` | Open the desktop entry or run `ces`. |

The Windows preview is unsigned. The Mac preview is ad hoc signed and lacks Apple notarization.
Managed computers or operating system policy may prevent launching either preview.
Windows checks the stable GitHub feed. Install previews manually. On macOS replace the app,
and on Debian install the newer package with apt. Remove the Debian package with
`sudo apt remove command-engine-studio`. The preview has no log upload endpoint.

Use `ces help` to see the tools, `ces mcp` for agent access and `ces build` in a project
to export for this computer. JavaScript projects can also export a browser page with
`ces build '{"kind":"page"}'`. Other targets require separate kits. The ARM64 package
builds ordinary Linux ARM64 games. Pi-specific cooking and V3DV verification use the
separate pi kit. Windows uses the computer's Vulkan driver. Mac exports preserve the
app-local Mesa kit. Local Apple AI is unavailable on Linux and Windows. Windows also
lacks the built-in AI sign-in flow. External agents can use MCP.

## Mac graphics

This preview uses the Vulkan SDK 1.4.363.1 loader and the Apple Silicon build of
[Mesa KosmicKrisp](../../drivers/mesa/mac-windows-forks/README.md) at 2a27efacd09.
The driver's minimum OS sets the minimum for the disk image. Use the
[Mac kit instructions](../engine/MAC_MESA.md) with the matching graph, development
ICD and distribution notices. Preserve the signed graphics libraries when exporting
the Studio window. The preview uses a single arm64 executable. It does not change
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
  --out "$PWD/dist/preview-0.4.0" --version 0.4.0 --kits "$COMMAND_KITS"
```
