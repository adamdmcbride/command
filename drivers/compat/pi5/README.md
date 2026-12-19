# Command OS r26 compatibility helpers

These are optional Linux ARM64 programs. Keep the existing base image and
[recovery tools](../../../performance/compatibility) unchanged. Compile with
C++17 and -O2. Link command-fex-compat.cpp, run-x86.cpp and gl46.cpp
statically. Link draw.cpp to libGL and libX11.

| Source | Target |
| --- | --- |
| command-fex-compat.cpp | /usr/local/lib/command-os/command-fex-compat |
| run-x86.cpp | /usr/local/bin/command-os-run-x86 |
| gl46.cpp | /usr/local/bin/command-gl46 |
| draw.cpp | /opt/command-os/gl46/draw |

An unaligned atomic diagnostic caused a fatal kernel fault on r26. The
unprivileged guard opts out of that kernel feature for the launched process
tree. It checks the exact kernel and user, sets no-new-privileges and refuses
a failed setup. It cannot change already running FEX processes or a child
started independently by a different service. It does not repair the kernel.
The standalone entry checks for existing FEX processes and invokes the guard
before FEX. No global FEX registration changes are required.

The two C++ programs in [tests](../tests) are **PID 1 fixtures for disposable
diskless QEMU guests only**. They power off that guest. The r26 fixture tests
failure paths and inheritance across exec, threads and fork. The second
fixture expects a known x86 executable that exits with status 37. The same
expected exit was observed on r26 using Steam FEX. The existing public Proton
installer is kept separately at its original revision.

## Opt-in software OpenGL

`command-gl46 --check` needs the regular user's X11 or Xwayland display.
Require a 4.6 core context and DRAW460 with all 16 pixels correct and zero
errors. For an ARM64 program use `command-gl46 -- /absolute/path/to/program`.
Only the child gets the private software driver. Keep it out of global loader
paths, the display compositor and the ordinary Steam client.

The standalone command looks under /opt/command-os/gl46/private. The game
uses a separate private copy with the same [file digests](../planetary/private.sha).
The standalone directory must have real root ownership without group or world
write permission. A user namespace hiding the owner correctly refused the
first check. An unprivileged Xwayland session with visible ownership passed.

Obtain the [Mesa packages](mesa-packages.sha256.txt) from signed Debian
trixie-backports indexes for ARM64. Check package digests and stage regular
files from the following sources under the exact names in private.sha.

| Source | Private name |
| --- | --- |
| libglx-mesa0, libGLX_mesa.so.0.0.0 | libGLX_pa.so.0 |
| mesa-libgallium | libgallium-26.1.6-1~bpo13+1.so |
| libgl1-mesa-dri, DRI driver loader | swrast_dri.so |
| libgbm1 | libgbm.so.1 |
| libllvm19 1:19.1.7-3+b1 | libLLVM.so.19.1 |
| libedit2 3.1-20250104-1 | libedit.so.2 |
| libxml2 2.12.7+dfsg+really2.9.14-2.1+deb13u3 | libxml2.so.2 |
| libz3-4 4.13.3-1 | libz3.so.4 |

Preserve the package copyright files, license terms and corresponding source
references with any runtime distribution. [Mesa license](https://docs.mesa3d.org/license.html)
and [Debian source packages](https://sources.debian.org/) provide background.
This source tree includes no third-party libraries.

The software 4.6 route uses no GLX error handler. The separate
[V3D shortcut](../planetary/gpu/README.md) uses the game-specific handler
and request observer from [diagnostics](../diagnostics). Never load either
globally. The C++ Steam guard experiment is separate from the tested
[KDE launcher](../steam/launcher.cpp).
