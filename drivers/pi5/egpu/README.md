# Pi 5 external Vulkan rendering

This is an off-device test build. The desktop, Gamescope and default V3DV selection stay on the Pi. The combined kernel adds PCI graphics and display audio modules. The game chooses a Vulkan device once at startup. There is no background switching service.

## Automatic game selection

With the candidate installed, Command's existing Studio 4.8 launcher verifies its engine, game and V3DV fallback as usual. For play and match only, it delegates the final launch to the root-owned `/opt/command-os/mesa-egpu/bin/command-egpu --auto-x11`. Keep the existing session lock and launch Command normally. Benchmarks, sampling and headless modes retain their existing driver. Other Vulkan programs can use `command-egpu --auto -- PROGRAM` for a graphics queue check without an X display test.

The selector looks for exactly one supported, driver-bound PCI adapter. For the private Mesa providers it checks [the reviewed file digests](auto.sha256). A child gets ten seconds to confirm PCI identity and a graphics queue. X11 mode additionally requires presentation support on the current default visual and device creation with VK_KHR_swapchain. The parent rechecks PCI selection and gives the game a separate shader cache. With no candidate, multiple candidates, driver errors or failed presentation checks, it preserves the caller's original driver environment. Explicit PCI selection still stops on error. A crash after game startup does not trigger an automatic relaunch.

Connect the card before powering up for a separately authorized trial. PCI hotplug is disabled. Keep the Pi display connected for recovery. No monitor routing or fallback after physical removal is promised.

## Supported path in source

| PCI vendor | Kernel module | Vulkan provider | Scope |
| --- | --- | --- | --- |
| AMD 1002 | amdgpu | [RADV](https://docs.mesa3d.org/drivers/radv.html) | First target, based on Raspberry Pi's AMD tests |
| NVIDIA 10de | nouveau | [NVK](https://docs.mesa3d.org/drivers/nvk.html) | Experimental open driver, separate kernel profile |
| Intel 8086 | xe | Mesa ANV | Xe devices supported by the ARM64 kernel, no forced probing |
| NVIDIA 10de | nvidia | NVIDIA proprietary | Requires a separately installed compatible ARM64 driver and firmware |
| Other PCI display devices | Host-bound graphics driver | Explicit trusted ICD | Requires matching hardware, driver, firmware and an ARM64 Vulkan stack |

The [Anatase release](https://docs.anatase.org/updates/20261123.4) ships GPU drivers on ARM. Its [session](https://raw.githubusercontent.com/anatase-org/anatase/stable-20261123.4/cards/gaming/files/anatase-gamemode) distinguishes compositor and game rendering. Command's Broadcom environment pins the Vulkan manifest. The selector replaces both loader variables for the selected application and removes conflicting device filters. Specify a full PCI address. A preflight in a separate process verifies the driver, vendor, device and bus address with Vulkan 1.2 and VK_EXT_pci_bus_info and creates a logical device with a graphics queue. Missing, ambiguous and mismatched results fail before the app starts.

The override covers Vulkan only. It leaves GL, EGL, the compositor, system services and the V3D fallback unchanged. Applications that reset their loader variables or cannot see the driver in a container need separate integration. Do not run the Broadcom wrapper inside the override. The selector rejects multiple visible adapters in one provider. The proprietary NVIDIA driver needs a separate compatible installation.

Use [all.config](kernel/all.config) for the combined open-driver test build. It includes the legacy Radeon display module for older AMD cards. RADV requires amdgpu. The Intel i915 kernel driver is x86-only in this base, so only Xe is built on ARM64. The selector also understands i915 on other builds. Firmware is staged separately from the kernel. The NVIDIA proprietary stack is excluded.

## Build off the Pi

Use separate private outputs and a native ARM64 Linux builder. Never modify the recovery tree. The r26 release config SHA-256 is `1fd1dd6c5c653905e138da63a0c83fd467971e4946bfe3c14940f0d05dcbdc38`. Both released Pi 5 device trees already enable the external PCIe controller at Gen 2 ×1. Keep RP1, VC4, V3D and the existing clock, CMA and DMA settings.

1. Start from a disposable Linux 7.4-rc6 tree at `292ac9b693fa0ccb541abb54c60a8507507ce364` with the reviewed Command r26 source changes and toolchain. Verify the r26 config, copy it to private staging and create a new empty build output. Use only one kernel fragment. For the all and radeon profiles apply [the optional TTM patch](kernel/0001-pi5-ttm-dma.patch) before merging. It adapts the memory mapping portion of [Raspberry Pi PR 7113](https://github.com/raspberrypi/linux/pull/7113) for non-snooping PCIe. It affects every TTM client on that test kernel, can cost performance and is disabled by default. Skip it for the separate Nouveau experiment.
2. Set EGPU to this directory, OUT to a fresh private build directory and STAGE to a separate test root. With the kernel tree as working directory, use the commands below. Set PROFILE to all, radeon or nouveau. Use the r26 build environment and inspect every configuration delta, including the unique local version. Stop if the selected module or a required option is missing. Do not mix release modules or replace the packaged r26 kernel.

```sh
set -eu
: "${STAGE:?missing private staging root}" "${OUT:?missing private kernel output}"
test "$STAGE" != /
rustc --edition 2021 -Dwarnings "$EGPU/check-build.rs" -o "$OUT/check-build"
export ARCH=arm64 LLVM=-19 LOCALVERSION= KCFLAGS=-mtune=cortex-a76
scripts/kconfig/merge_config.sh -m -O "$OUT" "$BASE_CONFIG" "$EGPU/kernel/$PROFILE.config"
make O="$OUT" olddefconfig
scripts/diffconfig "$BASE_CONFIG" "$OUT/.config"
"$OUT/check-build" "$PROFILE" "$OUT"
# Full build on the package builder only
make O="$OUT" Image.gz modules dtbs
make O="$OUT" INSTALL_MOD_PATH="$STAGE" INSTALL_MOD_STRIP=1 modules_install
```

The Rust check uses GNU sha256sum to compare the complete resolved configuration with the reviewed r26 profile before and after compiling the selected driver entry points. It checks ARM64 ELF headers and the kernel release directory. Setting LOCALVERSION explicitly prevents Git suffixes. Revisit the pins after a source or compiler change. Xe selects shared DRM_GPUVM and DRM_GPUSVM helpers. CPU address mirroring through DRM_XE_GPUSVM stays off. These options do not qualify V3D VM_BIND, eviction, sparse resources or SVM.

3. Add the card-specific firmware from a verified linux-firmware distribution to the private root. Verify names, versions and license for the actual board. Check the complete module dependency closure and signing policy. Keep the initramfs and service defaults unchanged until the device and recovery plan are reviewed.
4. Use the [verified Valve Mesa 27 source](../../mesa/deckard-27/README.md) at `4e819fcaa252b5de6d726d714fe49602a6001f6a` in a dedicated build directory. Use libdrm and libdrm_amdgpu ≥ 2.4.133, D-Bus development headers, LLVM and Clang 19, libclc, LLVMSPIRVLib, Rust ≥ 1.85, bindgen ≥ 0.71.1, cbindgen ≥ 0.28, libelf and the upstream Mesa dependencies. Use the same native DRM loader patch as the Deckard build. The NVK patch links Valve's D-Bus display code into the shared library. The second patch lets each driver find libdisplay-info.so.2 beside it. The historical root has ABI 3 in the system directory. RADV uses ACO. LLVM remains available to build the shader tools. Apply these patches to a fresh disposable copy of the original source. Prepopulate the pinned Rust wraps for offline builds. The native file selects three Vulkan drivers. Keep the resulting libraries and manifests outside the existing Broadcom prefix.

```sh
set -eu
: "${STAGE:?missing private staging root}" "${OUT:?missing private kernel output}"
test "$STAGE" != /
export CARGO_TARGET_DIR="$OUT/cargo"
export MESA_GIT_SHA1_OVERRIDE=4e819fcaa252b5de6d726d714fe49602a6001f6a
(cd "$MESA_SRC" &&
    patch -p1 --fuzz=0 < "$EGPU/../../mesa/deckard-27/patches/0001-select-native-drm-driver.patch" &&
    patch -p1 --fuzz=0 < "$EGPU/0001-nvk-arm64-wsi-dbus.patch" &&
    patch -p1 --fuzz=0 < "$EGPU/0002-private-display-info.patch") || exit 1
meson setup --wrap-mode=nodownload --native-file "$EGPU/mesa.ini" "$MESA_BUILD" "$MESA_SRC"
"$OUT/check-build" mesa "$MESA_BUILD"
meson compile -C "$MESA_BUILD"
meson install --tags runtime -C "$MESA_BUILD" --destdir "$STAGE"
prefix="$STAGE/opt/command-os/mesa-egpu"
install -m644 /usr/lib/aarch64-linux-gnu/libdisplay-info.so.2 "$prefix/lib/"
install -Dm644 /usr/share/doc/libdisplay-info2/copyright "$prefix/share/licenses/libdisplay-info2-copyright"
(cd "$prefix" && sha256sum -c "$EGPU/auto.sha256")
cargo build --release --locked --manifest-path "$EGPU/Cargo.toml"
install -Dm755 "$OUT/cargo/release/command-egpu" "$prefix/bin/command-egpu"
```

5. Check the staged ARM64 loader dependencies and absolute library paths in the three manifests under `/opt/command-os/mesa-egpu/share/vulkan/icd.d`. Stage the release binary separately. Do not point the V3DV manifest at this directory. In a disposable ARM64 test root with the staging prefix visible at its intended location, check eager symbol resolution and real loader instance creation. Run each driver in a fresh process. These commands never install a driver.

```sh
c++ -std=c++17 -Wall -Wextra -Werror "$EGPU/check-loader.cpp" -lvulkan -ldl -o "$OUT/check-loader"
for driver in radeon intel nouveau; do
    LD_BIND_NOW=1 "$OUT/check-loader" "$driver" || exit 1
done
```

The instance check reports the exact device enumeration result separately. A successful instance without a physical adapter does not qualify a device.

## Private candidate checks

Keep the four parts together in a disposable root. The kernel directory contains a distinct release, kernel8.img, its own initrd, both r26 direct-DMA board files and modules.tar.zst rooted at the release name. The module archive belongs below lib/modules. The firmware and graphics archives are rooted at the filesystem root. The graphics archive includes the existing Studio dispatch file with its final call wired to the Rust selector. Review any installed launcher changes before merging. Preserve the stock boot choice, graphics stack, firmware and recovery media. Never unpack a candidate over the active installation.

Verify SHA256SUMS and the extracted file lists. A new Mesa build may produce different bytes. Review all seven paths in auto.sha256 against the new stage and retest before changing the pins. The [module checker](check-modules.rs) reads the public certificate exported from the kernel build. It compares the module dependency index, ARM64 headers, release and signer, checks each CMS signature against that certificate and records missing firmware names. Its final status is nonzero for any missing firmware. The marker for module verification alone cannot qualify a card.

```sh
release=$(cat "$OUT/include/config/kernel.release")
openssl x509 -inform DER -in "$OUT/certs/signing_key.x509" -out "$OUT/kernel-public.pem"
depmod -ae -F "$OUT/System.map" -b "$STAGE" "$release"
rustc --edition 2021 -Dwarnings "$EGPU/check-modules.rs" -o "$OUT/check-modules"
"$OUT/check-modules" "$STAGE/lib/modules/$release" "$OUT/kernel-public.pem" "$STAGE/usr/lib/firmware" "$OUT/review"
```

[check-boot.cpp](check-boot.cpp) is PID 1 for a diskless QEMU virt fixture only. Use a static ARM64 build with BusyBox, the signed modules tree, dev, proc and sys in a separate test initramfs. Boot that fixture with `module.sig_enforce=1`. Never substitute the fixture for the Pi initrd.

## Physical acceptance

After a separately authorized, recoverable boot with the intended card and powered adapter, check PCI enumeration, link width, BAR allocation, loaded module, firmware, render node access and kernel errors. Confirm the PCIe connection is available without removing storage needed for boot or recovery. Use the address printed by the first command below. The address shown is an example.

```sh
command-egpu --list
command-egpu --check 0001:03:00.0
command-egpu 0001:03:00.0 -- vulkaninfo --summary
```

For another vendor or manifest path, prepend `--icd /absolute/path/to/driver.json` before the address or `--check`. Use only an installed, trusted manifest. This explicitly lets the user select the provider in place of a built-in driver ID. The same PCI identity, single-adapter, non-CPU and queue checks still apply.

Verify unwrapped applications still use V3D before and after. A graphics queue alone does not establish Wayland presentation. Verify presentation and frame times under load, then repeat on the internal GPU with the same scene. Test an output on the card separately from copying frames back to Pi HDMI. Check error counters and return to stock independently. Keep the original kernel, modules and boot selection intact.

## Verification so far

Run `cargo test --release --locked` and `cargo clippy --release --locked --all-targets -- -D warnings`. Host tests cover PCI parsing, NVMe exclusion, missing and conflicting drivers, per-process overrides and Vulkan identity checks. An isolated r26 ARM64 guest tested five simulated provider paths, wrong PCI identity, ambiguity, failed device creation, absent PCI device and the historical SteamOS loader without a usable provider. The patch applied and reversed against the pinned Linux files. On native ARM64 Linux, the reviewed profiles compiled 12 kernel objects across the three builds. The combined build covered AMDGPU, Radeon, Nouveau, Xe and both modified TTM files. A changed Xe option and a swapped ICD path both failed verification. The three Mesa libraries linked and created Vulkan instances in an isolated root with the historical SteamOS loader and libraries. Each returned VK_ERROR_INITIALIZATION_FAILED at device enumeration with no GPU and the launcher blocked the child. Removing the private display library broke instance creation and restoring it recovered the check. The test used synthetic PCI entries and the historical libdrm 2.4.131 at runtime. This only checks the code paths reached without hardware.

The subsequent combined build includes PCI audio. Its release is 7.4.0-rc6-command-pi5-r26-egpu-test. The diskless ARM64 guest booted the signed-module build with enforcement enabled, loaded the four graphics drivers and four audio modules, reported zero kernel taint and powered off. All 149 module signatures verified and a changed module failed verification. The packaged DTBs match the two released r26 direct-DMA hashes. The virtual guest does not use the Pi board files or Pi initrd.

The private candidate uses Debian graphics firmware 20261019-1 plus 43 files and two documented aliases from [linux-firmware 47f82709](https://gitlab.com/kernel-firmware/linux-firmware/-/tree/47f82709fc3e093d9c6aacf86b78cfd94cd362d4). Of 1,562 distinct declared firmware names, 44 AMDGPU names remain absent. The candidate records them in receipts/missing. Requests vary by chip and may include optional paths. No file was renamed to impersonate an unavailable blob. An isolated proprietary NVIDIA 550.163.01 ARM64 probe returned VK_ERROR_INCOMPATIBLE_DRIVER without hardware. Nouveau and NVK are the NVIDIA route in this build.

No physical eGPU, actual scanout, sound output, gameplay or release qualification is implied. Retain the applicable source and notices before any distribution.
