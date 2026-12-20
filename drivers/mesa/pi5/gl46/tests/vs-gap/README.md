# Vertex-only transform feedback with skipped components

This checks whether the combined driver uses its existing single-stream
packer for a vertex shader with no geometry shader. Use a private Linux
guest without /dev/dri. The test refuses GL version and extension
overrides. It requests a 4.0 core context so the same shader works on
the software reference and the development driver.

```sh
c++ -std=c++17 -O2 -Wall vs-gap.cpp -lEGL -lGL -o vs-gap
./vs-gap reference
```

The reference must identify llvmpipe. Each trial draws two points and
appends four more using instancing. Dense captures bracket each sparse
capture. The second set pauses for a draw before appending. Each trial
checks the primitive count and all 86 words, including unmodified prefix,
suffix, gaps and unused capacity. The expected total is 516 words.

Two ARM64 software runs on the M5 matched exactly with llvmpipe,
LLVM 19.1.7 and Mesa 25.0.7. Each reported six written primitives
per trial and zero mismatches across all 516 words.

## Inspect the V3D route

Use the private b1220 combined-full patch `0c101fb8` on Mesa `5040b58efe`.
Run `./vs-gap trace` with the private EGL vendor, matching Gallium build,
shader cache disabled and the V3D no-device shim preloaded. Save stdout
and stderr separately. Apply `vs-route-observer.patch` in that source,
rebuild, repeat, reverse the observer and repeat again. Keep the
diagnostic patch out of driver packages. Require identical stdout on
all three runs and an identical restored Gallium hash.

On the M5 the original and restored driver were `667b405b`. The observer
build was `0274a33f`. Mesa reported V3D 7.1.10.2 core GL 4.6. All four
active sparse draws had a single target, nine-word stride, three packed
words, zero written primitives and successful state restoration. Each
copy was immediately followed by a successful packed route. Eight dense
draws and all three paused draws used the direct path.

The shader needs to write only words 1, 4 and 5 of each nine-word row.
Zero primitives in the shim means the compute scatter never runs.
The remaining check is the complete buffer and counters on the Pi with
a separately reviewed hardware client. Keep this offline probe unchanged.
