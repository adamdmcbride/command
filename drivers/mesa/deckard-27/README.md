# Valve Mesa 27 for Command OS on Pi 5

The Command image selects Mesa 27.0.0-devel for ordinary SteamOS graphics processes, Steam and games, and Omarchy's compositor and applications. The installed prefix contains the Broadcom V3DV Vulkan driver, V3D and VC4 Gallium drivers, KMSRO, EGL, GLX, GBM and GLES2. The image retains the Pi donor's Mesa 26.2.8 as a recovery choice.

Valve's SteamOS Deckard package is `deckard-mesa-linux-aarch64-27.0.0_devel+git4e819fca-2`. Its source archive contains commit `4e819fcaa252b5de6d726d714fe49602a6001f6a` and tree `d9c3bdd2347f44a74805cfab19c6afda6eb29154`. The M3's build tree matched every tracked file in Valve's repository. Command changes the driver selection at build time to target Broadcom. Command applies one loader patch. Valve's default chooses Zink when the application leaves its driver unset. The Pi build uses DRM's native detection so V3D handles rendering and VC4 drives display output. [Broadcom loader change](patches/0001-select-native-drm-driver.patch) The private package includes Mesa's SPDX license texts, the Valve package notices, Broadcom notices and the redistribution notice for its extra libdisplay-info 0.2 runtime. [Valve source archive](https://holo-packages.steamos.cloud/archlinux-deckard-hotfixes/source/deckard-mesa-linux-aarch64-27.0.0_devel%2Bgit4e819fca-2.src.tar.gz) · [Source and toolchain identity](source.json) · [Valve source declaration](receipts/Valve.SRCINFO) · [Driver archive SHA-256](receipts/archive.sha256)

## Build

Use a disposable native Debian 13 AArch64 builder with the Mesa build dependencies, including `libdbus-1-dev`, GCC/G++ 14.2, Meson 1.10.2 and Wayland protocols 1.50. Make those protocol definitions visible through pkg-config before setup. [Build toolchain](receipts/build-dependencies.tsv) · [Compiler identities](receipts/compilers.json) · [Full native build](receipts/native-build.log)

```sh
bash verify-source.sh "$valve_source_archive" "$work/official"
mkdir "$work/source"
git --git-dir="$work/official/deckard-mesa-linux-aarch64/mesa" archive 4e819fcaa252b5de6d726d714fe49602a6001f6a | tar -xf - -C "$work/source"
bash build.sh "$work/source" "$work/build" "$work/stage" 4
bash package.sh "$work/stage" "$work/source" "$out"
```

## Install and select

From the Command OS checkout, mount a target SteamOS root with the Omarchy data and the Pi client library closure. Apply gaming and Omarchy integration before installing the driver. The installer verifies the archive digest and installs the default loader profiles in both environments. Repeat installation selects the product default. On a prebuilt image the installer also accepts `--installed` in place of the archive and checks the embedded payload's origin.

```sh
pkg=command-mesa-27.0.0-deckard-4e819fca-aarch64.tar.zst
sudo bash components/mesa/deckard-27/install-default.sh "$mounted_root" "artifacts/mesa/$pkg"
```

Use `command-os-graphics --show` to see the current prefix. Run `command-os-graphics --driver 26.2.8 -- program` for one process tree, or `sudo command-os-set-graphics 26.2.8` to change the persistent default for new processes. To return, use `sudo command-os-set-graphics 27`. Relaunch the compositor session to switch a running desktop.

## Verify

The M3 checks install into disposable copies of the real SteamOS 0.5.11 root and Omarchy 4.6.1 filesystem. They load the selected Vulkan, EGL, GLX, GBM and Gallium libraries and exercise switching to recovery and back. A repeat install also upgraded the original Valve-default build atomically, retaining its managed prefix. The private package carries `libdisplay-info.so.2`, which both distro filesystems need for this build. [Two-root loader coverage](receipts/native-loader-closure.log) · [Installed default and recovery checks](receipts/installed-roots.log) · [Test entry](test-installed-roots.sh)

On the Command Pi, run the following with a new output directory and the optional extracted physical test payload. The verifier reads live Vulkan driver properties and process mappings, checks an EGL/GLES framebuffer against 1,024 reference pixels and, when supplied the payload, checks both Vulkan render paths against independent CPU output. The `default` mode reads the normal system selection. Use `26.2.8` to qualify the fallback independently.

```sh
bash components/mesa/deckard-27/verify-gpu.sh "$HOME/results-27" default "$payload"
bash components/mesa/deckard-27/verify-gpu.sh "$HOME/results-recovery" 26.2.8 "$payload"
```

The corrected package passed on the physical Pi in a private prefix. Native V3D rendered all 1,024 GLES reference pixels after direct DRM selection, and both Vulkan paths matched the independent 16,384-byte reference. [Physical results](../../performance/receipts/graphics/README.md)
