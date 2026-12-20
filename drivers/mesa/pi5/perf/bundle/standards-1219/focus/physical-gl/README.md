# Private stencil export check

Review only. This packet carries no hardware authorization. Build only
inside the ordinary private ARM64 Linux SDK on the M5. Keep the client
away from software renderers and the DRM shim. Only the controls and
the receipt tests run offline.

## Build and offline checks

The SDK needs g++, glcorearb.h, EGL headers, libdrm headers (drm.h),
libGL, libEGL and pthreads. Use the matched private SDK overlay. If the
libraries are in a separate prefix, pass the existing -L and -rpath-link
arguments at link time. The source packet contains the r26 V3D UAPI
header. Never replace it with the distribution v3d_drm.h.

```sh
sha256sum -c sources.sha
g++ -std=c++17 -O2 -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off \
    -DDEVICE -DVOTE_STAMPS=121 -I/usr/include/libdrm \
    client.cpp probe.cpp -pthread -lGL -lEGL -o stencil-device
g++ -std=c++17 -O2 -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off \
    -DVOTE_STAMPS=121 -I/usr/include/libdrm controls.cpp -pthread -o controls
./controls
```

Keep assertions enabled and /dev/dri absent for controls. Expect
364 phases and 3,640 synthetic refusals. Repeat the protected build,
compare hashes, inspect ELF dependencies and check all symbols
against the reviewed runtime. Run the offline reader on a Rust host.

```sh
rustc --edition 2021 -O --test receipt.rs -o check-reader
./check-reader --nocapture
rustc --edition 2021 -O receipt.rs -o read-stencil
```

Expect 3,896 synthetic transcript refusals. The reader takes six
arguments in order, stdout file, stderr file, status file containing
a zero and newline, observed DRM client ID, and external monotonic
start and end in microseconds. Capture the streams separately and
unaltered. Only the reader and synthetic controls have offline modes.

## Scope for operator review

The client takes no arguments. It requires an unprivileged process,
one matching EGL device on renderD128, V3D 7.1.10.2, GL 4.6 core,
Mesa 27.0.0-devel git-5040b58efe, GLSL 4.60 and shader stencil export.
It has no screen, software, override or recording path. The EGL device
helper is the exact c1721a99 header from gsxfb46-1217/loop4.in.
The reset monitor comes from snapshot46-1216/arm/input/stable.
Only its compile-time draw assertion changes to 121. Its worker needs
unshare(CLONE_FILES), /proc/thread-self/fd and fdinfo. Missing reset
samples, multiple DRM identities and nonzero counters stop the run.

Only expressions 15 through 17 from ../gl/client.cpp --boolean run,
plus the ordinary API reference restoration. Both windings each run
eight pairs through stencil and depth failure. Each also uses the
same pass state for x values 123, 7, 0, 123 from uniform, flat varying,
primitive ID and uniform. Expect all 30,976 pixels across 121 draws
to match in stencil and RGBA. Per draw, the monitor checks before
clear, after glFinish and after both reads. A final finish brings the
count to 364. The two 2-second observation intervals follow the first
and last checks. There are 123 expected stdout lines.

The coordinator must independently bind the actual private driver
and client identities, process and DRM ID, live render activity and
provider mappings, and review kernel events and recovery separately.
The GL version string does not distinguish private builds. No hardware
result, deployment or conformance qualification follows from this packet.
