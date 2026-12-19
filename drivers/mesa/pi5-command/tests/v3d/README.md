# Pi 5 V3D regression suite

The December 15, 2026 runs used **desktop GL 3.1 and ES 3.1** on V3D 7.1.10.2.
These inputs reproduce individual rendering and compiler checks. The OS driver
build does not select them. Keep the system driver and display session intact.

## Build inputs

Use a fresh copy of Command Mesa `5040b58efe5f8b3894ef58aafa6b9ea67698f25f`.
The tested OS source was `84e16e6b14099374d03cd2e8080affc792ec0c8f`.
Apply each numbered [patch](series) in order through the chosen row. Stop on
any failure. Rebuild every consumer of the common compiler key after 0003.
Keep compiler objects and shader caches private to each build. Reverting
each variant independently must recover the same 0005 tree.

| Last patch | Additional patch | Purpose | Tested Gallium SHA-256 prefix |
|---|---|---|---|
| None | None | Expat-compatible stock control | c965dfd5 |
| 0004 | None | Face-local filtering, depth, gradients, stages and gather | 0d457244 |
| 0005 | None | Fixed workgroup lowering, normal public limits, build control | e44c8464 |
| 0005 | [control-64](variants/control-64.patch) | Schedule 256 logical invocations in groups of up to 64 | eb42a986 |
| 0005 | [lab-1024](variants/lab-1024.patch) | Private fixed X/Y and total of 1,024, physical width 256 | a071a511 |

**Choose one row. Never apply both variants.** They edit different files
and Git can accept that untested combination. The last row leaves Z and
variable-size limits at 256. No new extension or GL version was qualified.

### Expat and loader checks

The first build linked three XML imports absent from the target. The corrected
build used matching Expat 2.7.4 development headers and runtime, with Mesa's
existing pre-2.9 branch. Verify these SHA-256 values before rebuilding.

| Input | SHA-256 |
|---|---|
| expat.h | d20997001462356b5ce3810ebf5256c8205f58462c64f21eb9bf80f8d1822b08 |
| expat_external.h | f60c50a9d2bc5303526bc4a2f9f67fff6ae74626f1185cefc450d66e19523f06 |
| libexpat.so.1.11.2 | adb60e8a9114b83c48605ed54d522daa13ad082aa5abf7198f524bd4493d2e22 |

Build [inspect.cpp](../loader/inspect.cpp) separately from [xml.cpp](../loader/xml.cpp)
on ARM64 Linux. Link the executable with libdl and build the XML fixture as
/pair/xml.so against the pinned Expat. Use an isolated root with matching
providers. It expects /inspect, drivers under /pair and system libraries under
/usr/lib. Supply the driver path and gl or vk. Require eager resolution,
the expected provider identities and both driver checks. The GL test results
below do not qualify Vulkan.

## Reproduce the reference rows without a GPU

From this directory, set OUT to a fresh directory and MESA to the pinned
source. The requirements input is src/mesa/main/version.c, SHA-256
`66ae10e2796f04faeea7b8db6d6ab405e919bfaf755d1545c4ca07be567be73b`.

```sh
rustc --edition 2021 -D warnings reference/expected.rs -o "$OUT/expected"
rustc --edition 2021 -D warnings reference/geometry.rs -o "$OUT/geometry"
rustc --edition 2021 -D warnings reference/requirements.rs -o "$OUT/requirements"
"$OUT/expected" small
"$OUT/expected" large
"$OUT/geometry"
"$OUT/requirements" "$MESA/src/mesa/main/version.c"
```

Compare every row with the client output. Small and large end in
`ed802932680f8ba5` and `6f8ced6f75913025`. The version check found
77 desktop flags, 16 numeric conditions and 19 ES flags above 3.1, with
eight flags in common. These are requirements, including ones already met.
[Six historical observations](reference/compatibility.txt) describe one
compatibility context. They cannot establish the current core profile.

## Isolated hardware results

The [GLX clients](clients) use Linux C++20 with libGL and libX11. Require
direct V3D, an identified driver mapping, an independent display, per-run
scratch and a verified return to the original desktop. Never set GL version
or extension overrides. Reference builds are for offline controls only.

* [Cube](../cube.cpp), depth, stages, toggle and gather take the argument
  `v3d`. Through 0003, 216 depth and 5,472 vertex and fragment reads
  matched. The seamless toggle remained unavailable. Through 0004, 900
  gather reads matched, including 576 edges. The separate quad client
  passed 11 cases on the Expat-compatible stock control.
* Build fixed.cpp both normally and with `-DTRIAL_LARGE`. Run without
  arguments. Baseline 0004 and control-64 matched all 670,464 values over
  24 dispatches each. Lab-1024 matched 4,025,856 values over 48 direct and
  indirect dispatches. Invalid sizes 1025×1×1, 1×1×257, 513×2×1 and 0×1×1
  failed compilation as expected. All 140 ES extension names stayed unchanged.
* Quadstream uses the 0004 row and Mesa Poly headers with the matched
  generated include paths and C++17 `-Wno-narrowing`. Eight cases covered
  32 quad patches, eight culls, 164,346 indices and 32,768 pixels. The test
  allows one RGB level and requires exact alpha. It exercises a specific
  compute and indirect draw implementation. General tessellation remains open.

## Offline compiler fixtures

Build [compiler](compiler) against the same Mesa internal headers, generated
files and NIR, Broadcom and QPU objects. Use the matching driver sources for
cube and fixed compute. The workgroup and grid checks cover 22 compilations
and 396 tessellator reference cases. Keep the two compiler-only patches out
of the device series. The standalone NIR change handles shader cleanup.
The FP64 rounding change reduced out-of-tolerance results from 100 to zero
over 888 folded values. Three square roots differed by one representable step.
Pass context.vert to fp7. The image prototype matched 15 compiler comparisons
over 12 formats. Neither experiment establishes execution on hardware.

See [Mesa licensing](../../../notices/Mesa-license.rst),
[Broadcom source notices](../../../notices/Broadcom-source-notices.txt)
and [compiler option credits](compiler/screen_opts.LICENSE). The Poly layout
retains its Mesa copyright and SPDX identifier. This suite contains no
prebuilt libraries, system images or player data.
