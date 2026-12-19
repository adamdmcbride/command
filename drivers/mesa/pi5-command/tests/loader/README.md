# Pi loader regression

This test preserves the failed load of the historical `7c988390` Command driver
on a system with Expat 2.7.4. A successful test means the **failure** was
reproduced. Keep the separate [provider list](../../providers.tsv) and normal
deployment checks in place. The test creates no Vulkan device.

Run in a disposable directory. Build `verify.rs` with Rust 2021 and pass the
provider list followed by one or more complete serial logs. The historical
first capture (`loader1.log`) predates the XML test. Use another filename for
new captures, which must contain the XML result.

```sh
rustc --edition 2021 -Dwarnings verify.rs -o "$OUT/verify"
"$OUT/verify" ../../providers.tsv "$OUT/runtime.log"
```

The verifier checks 26 providers with the loader cache disabled, the stable
and Command drivers under lazy and eager binding, and six corruptions per log.
The stable driver loads. The Command driver lacks providers for the 64-bit
byte, column and line accessors. A separate parser reports a mismatched tag at
line 2, column 2, byte 6.

## Rebuilding the fixture

Use a **diskless AArch64 QEMU guest only** with the r26 kernel, no network,
no host mounts and a transient initramfs. The probe is guest PID 1 and powers
off the guest. Build both sources with Clang targeting aarch64-linux-gnu,
C++17, freestanding, no exceptions, RTTI or stack protector. Link with
LLD using AArch64 glibc and the following layout.

* `/init` comes from `probe.cpp` with `/usr/lib/ld-linux-aarch64.so.1` as
  interpreter. Keep the matching system providers in `/usr/lib` and
  `/lib -> usr/lib`.
* `/xml.so` comes from position-independent `xml.cpp` with the same libc
  and libexpat, linked with `-shared -z defs -z now`. Supply the real 2.7.4
  headers. The freestanding stdlib.h only needs to include stddef.h.
* Both `/control/lib` and `/opt/command-os/mesa-command/lib` contain their
  respective libvulkan_broadcom.so and the same libdisplay-info.so.2.
  Preserve the source archive's hashes separately from the loader transcript.

[branch.inc](branch.inc) preserves the Expat compatibility branch from
[Mesa v3d_decoder.c, lines 62–67](https://gitlab.freedesktop.org/mesa/mesa/-/blob/2054aebe68aaef8082a7126543acfffe1a2b1234/src/broadcom/cle/v3d_decoder.c#L62-67).
The fixture confirms how these headers resolve the symbols. The original
build's header selection remains unverified.
