# Pi 5 combined driver (Dec 18)

`Pi5-combined.patch` is one patch that adds the newest finished fixes from Codex's lanes to the driver tested on the Pi (`../base/Pi5.patch`). Like `Pi5.patch`, it applies to a clean **Command Mesa `5040b58efe`**. Use it in place of `Pi5.patch`, not on top of it. It changes 133 files.

Built on the M5 in Codex's isolated guest setup, which has no GPU device. It has not run on the Pi yet.

## What it contains, in order (`applied`)

1. **`Pi5.patch`**: Codex's combined driver from Dec 17. It rebuilt byte for byte as GL `d1e0c0b1` and Vulkan `5f3ef4e1` (`pi5.sha`).
2. **The forward GL 4.x chain after `gsvertex`**: 30 patches in the order of Codex's `join46` build. The files come from Codex's last build, `patchio46/ss1`, collected the same way (`fwd.sha`).
   - They fix tessellation arrays, packed varyings, transform-feedback replay, geometry output, interpolation and array widths.
   - Codex tested them on the M5 only, on its separate forward branch. Before this, they had never been combined with the Pi-tested driver.
3. **`rsqrt`** (`verify-port17/math8`): double-precision inverse square root for very small inputs.
4. **`narrow`** (`narrow46/fp2`): the double-to-single rounding shift in `float64.glsl` is now bounded. Codex measured no change in output.
5. **`carry`** (`carry46`, rechecked in `native18` today): V3DV barriers for self-contained secondary command buffers.

All 33 patches applied cleanly on top of `Pi5.patch`. The result builds GL `846d27eb` and Vulkan `ef92b30f` (`combined.sha`). It still reports **GL 4.0 core and ES 3.2** (`combined.caps`). No version numbers, limits or feature flags were changed.

## Checks (`tests`)

These re-run Codex's own offline checks against the combined build, under the V3D no-device shim. They are not Pi results.

| Check | Result |
|---|---|
| T1 Vulkan command recording (port17 `ranges`) | Pass, output identical to port17 |
| T2 Vulkan secondary-buffer barriers (`carry`) | Pass, 72 cases with 0 mismatches, identical to native18 |
| T3a GL link trace (block46) | Pass, 576 tests with 0 unexpected, identical to the forward build |
| T3b GL four-stage tessellation program (`patchio46/cp1`) | Pass, 252 draws, 0 wrong |
| T3c GL separately linked stages (`patchio46/ss1`) | Known crash, identical to Codex's forward build (rc 139). Codex's open item, not caused by this combination |
| T4 Derivative compiler fixture (`native18`) | Pass, 63 cases, 228 derivatives |

`Pi5-combined.patch` passed the same strict check Codex used for `Pi5.patch`: on a clean `5040b58efe` with `--whitespace=error-all` (run `c6`). It rebuilt the same two libraries byte for byte, regenerated an identical patch, and passed all six checks again.

The build log has one more compiler warning than `Pi5.patch`'s: a narrowing conversion in `v3d_compiler.h:347`, from the forward chain.

## Left out on purpose

- **GL/ES speed branch** (`*40` lanes, lead `c4b9cf15`). Codex keeps the port and the speed work separate. In a trial build (`speed-trial.txt`), 33 of its 39 patches applied on top of this driver and 1 was already in. Five clash where both branches edited the same files:
  - `gsvertex`: the stable copy of a fix this driver already has.
  - `compact`: `nir_lower_io_indirect_loads.c`.
  - `select`: `dispatch.cpp`.
  - `shortids` and `lit`: `binary32_nir.hpp`.
  
  `lit` is the speed branch's lead change. A partial stack would be an untested mix, so the speed branch needs a proper merge and its own timing tests.
- **Unfinished work from Dec 17–18**:
  - `patchio46` `clip`, `mask` and `debug`: clip-distance addressing; two of the three are diagnostic patches.
  - `native18` `ingest`: turns on the `gl_spirv` capability, with no test yet.
  - `native18` `lod`: a point-sampling rule.
- **16K texture work** (`*16k`, `cube*`): it targets the GL 4.1 texture limits and follows its own chain. Not combined yet.
- **`../pending/`**: everything else there is earlier copies of patches already included, Pi test kits, or experiments Codex rejected.

## Rebuilding

Run `scripts/run-m5.sh` on the M5. It takes a build slot (`gl27-claude`) and runs `scripts/combine.sh` in the guest, which uses Codex's SDK and Expat pins from `gl27-1216`. Results go to `work/claude-combine18/<run>`.

- With no settings, it stacks the patches as above.
- `FROMPATCH=1` applies `Pi5-combined.patch` strictly to the clean base instead.
- `SPEED=1` adds the speed-branch trial.

`scripts/tests.sh` holds the checks.

## Next

1. Run a short test on the Pi with private libraries, without installing them. This must run on Command OS. On Dec 18 the Pi was in Pi OS and another session was using it.
2. Merge the speed branch properly and port its 5 clashes.
3. Combine the 16K texture chain, then the GL 4.1 work: GLSL 4.10, precision, 16,384 limits.
4. Run full conformance on the finished driver, as the owner asked (R-0642).
