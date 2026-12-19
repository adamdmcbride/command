# Offline game compatibility

[plays.cpp](plays.cpp) exercises a real game window on an isolated ARM64 Linux system. It checks executable mappings for both the game and its translator in a single process. Each case requires visible changes in response to input, a normal close, disappearance of the mapped client and a successful launcher exit. It cannot certify 3D acceleration, Steam integration or an entire catalog.

## December 15 ARM64 lab results

Two full runs in a Debian 13 ARM64 VM passed. After a correction to the user namespace check, the final source passed all four routes again.

| Game | Executable and translation | Checks |
| --- | --- | --- |
| Xdemineur 2.1.1-23 | AMD64 ELF with FEX 2612 | Mark, change and restore one tile without changing its neighbor, reveal a tile, close |
| XGalaga 2.1.1.0-7 | AMD64 ELF with FEX 2612 | Start, move right, hold position during pause, resume and move left, quit |
| WineMine | i386 PE with Proton 11 and libwow64fex | Mark, restore, reveal and close |
| WineMine | AMD64 PE with Proton 11 and libarm64ecfex | Same sequence, also passed on a fresh prefix |

XGalaga exited 139 in its default fullscreen mode on Xvfb, where the XFree86 VidMode extension was absent. The supported windowed option worked. The pause graphic moves by design, so the test compares the player's position during pause. It measures the densest nonblack area in the bottom 21 rows. It makes no claim about a final score. The virtual display lacked some game fonts and the fresh profile had no high scores file.

Proton logged an Intel DLL copy warning and failed to retrieve optional FSR4 metadata in the offline network namespace. These GDI cases completed with the network still isolated. The test rejects a changed executable digest, unknown case, missing or incorrectly sized display, incorrect profile and wrong kernel for the Pi build.

## December 15 physical Pi 5 result

One isolated run of the AMD64 Windows executable from the pinned Proton 11 distribution passed on the 4 KiB r26 kernel. The guard applied before the whole tree and its inherited check passed. The Pi used its own Xvfb and a new prefix with no desktop or Steam library access. The 154×201 WineMine window and its libarm64ecfex.so process passed the same checks as the VM. Marking changed 66 pixels. The next click changed 106. Restoring the starting tile and checking its neighbor gave zero differences. Revealing the tile changed 241 pixels. Both the client check and the isolated launcher exited zero.

Two qualifications remain. Xalia failed to initialize its display. The test environment set PROTON_DISABLE_XALIA, but the pinned script reads PROTON_USE_XALIA. Do not infer controller support or disable helpers globally. The first post check also refused a process-name match. It did not capture a PID for that check. Later checks found no matching client or leftover stage. Preserve the initial refusal separately from the board result.

Temporary staging reached 2,664,427,520 bytes with the archive still present. The operator removed the archive before launching. Free CMA rose from 25,308 KiB to 31,220 KiB during staging. The initial equality check refused this change. Independent preflight, run and cleanup checks established a new idle level of 31,220 KiB before and after this separate workload, with zero allocation failures. No cause for the change was established. Both locks released, and KDE and the installed game files remained intact. No persistent Proton installation was created. The local operator manifest `board550.sha` covers 28 entries and has SHA-256 `02351d39821ed532e3ab564a094ecd0794c0fba7c5c13822b91a1d84f9f65cb8`.

## Reproduce on an ARM64 Linux test VM

Use a throwaway, unprivileged working directory on a Linux filesystem with at least 4 GB free. One trial on a host-shared volume hit archive permission errors. Keep your real Steam profile out of the test. Use a private PID, IPC, user and network namespace with just loopback, a private proc filesystem, and an authenticated Xvfb server with TCP disabled. A private Bubblewrap session with read-only sysfs, a writable test directory and a read-only Proton tree also passed both Windows cases. Use the VM's native ARM64 packages for Xvfb, Xauth, D-Bus, OpenSSL 3, Xlib and Xtst. Build with GCC 14.2 or equivalent.

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Werror plays.cpp -o play -lX11 -lXtst -lcrypto
```

Prepare the following local inputs. Keep the original licenses with all external files. No third-party binaries belong in this checkout.

* Extract fex-emu-armv8.0 2612-1~n for ARM64 into a private directory. The .deb SHA-256 is `16bb7671509c67f0a92896f9fac53788f7cf9b702bcd16cf6cc4c553e16a7cfa`. Put its usr/bin on the test PATH for FEXServer, and set FEX_BIN to the absolute FEX path.
* Set FEX_ROOTFS to a private Debian trixie AMD64 tree containing the two game packages above, libc6, libx11-6, libxpm4, libxcb1, libxau6, libxdmcp6, libbsd0, libmd0, libxxf86vm1 and libxext6. Include the normal lib and lib64 links to usr/lib and usr/lib64.
* Use the archive pinned by the [public Proton installer](../../../../performance/compatibility/command-os-install-public-proton) in an empty disposable home. Set PROTON_DIR to the absolute path of the extracted proton-cachyos-11.0-20261015-slr-arm64 directory. Copy its files/lib/wine/i386-windows/winemine.exe to board32.exe and files/lib/wine/x86_64-windows/winemine.exe to board64.exe. Distinct filenames keep the two cases separate from Wine's built-in ARM64 executable. Both cases verify the mapped image and corresponding FEX module.
* Set HOME, XDG_RUNTIME_DIR and STEAM_COMPAT_DATA_PATH to absolute paths for the fresh home, run and prefix directories directly under the working directory. Set STEAM_COMPAT_CLIENT_INSTALL_PATH to the empty test home's .local/share/Steam. Use mode 0700 on the private directories. The lab used SteamAppId and SteamGameId 0, UMU_ID command-fixture, PROTONFIXES_DISABLE 1 and PROTON_DISABLE_XALIA 1.

Run each case separately inside that isolated environment. Stop and keep the first error if a check fails. The namespace owner must supervise and reap all processes on error or timeout. A successful process exit alone cannot replace the pixel checks.

```sh
timeout -k 4 145 xvfb-run -a -s "-screen 0 800x640x24 -nolisten tcp" dbus-run-session -- ./play xdemineur
```

The other case names are `xgalaga`, `board32` and `board64`. Retain standard output, diagnostics and exit status for each case. A successful case ends with `CLIENT_GONE launcher_exit=0`.

## Device boundary

The normal VM binary refuses Command Pi kernels. The separate `-DCOMMAND_R26_BOARD64` build only allows the 64-bit WineMine case under the approved r26 kernel with UID 1000 and the [compatibility guard](../command-fex-compat.cpp) already applied to the entire process tree. It additionally verifies the installed guard digest and inherited protection. Its isolated working directory is /test. It requires a private Xvfb instance with the same constraints as above and no real desktop connection. Keep the driver, user profile, library, public compatibility tool settings and boot configuration unchanged. No automatic device launch, install or persistent service is provided.
