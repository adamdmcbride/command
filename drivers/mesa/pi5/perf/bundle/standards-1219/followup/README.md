# Pi 5 Mesa follow-up

Private source only. The three fixes apply together to the coordinator's
release3 source. The observers are separate test inputs. The OS package,
boot setup, driver selector and advertised versions stay unchanged.

## Reproducing the candidate

Build ../assemble.rs with Rust 2021 from this checkout. Its positional
arguments are a Mesa repository containing commit
5040b58efe5f8b3894ef58aafa6b9ea67698f25f, the coordinator's private
release3/Pi5-GL46-VK14.patch, the components/mesa/pi5 directory and a
new output directory. The input digest selects the matching series.
The b1220 input still selects the original parent series. The two
plans must remain separate. Neither diagnostic patch belongs in a plan.

| Check | Expected identity |
| --- | --- |
| release3 input SHA-256 | `0a51120b097cd656d5f2e92d6d56785ec2dad50fec987e5104e7ab81f479cdae` |
| Before the three changes | `8a841925552212aa83e080b89f4aae5d8c81be63` |
| After all three | `2f11e2aa0a1cdd722032d8972a3132bc3f67400f` |
| Exported patch SHA-256 | `bdf3de10bd1847a3e144836084ce0498528a5bf6add087ad035de2b7faf7d7cf` |
| Restored clean Mesa tree | `966a7e2b2749fb526dcb15ecf857e0d697ad181e` |

Use [the manifest](series.sha256) in order. See the individual controls
for [shader stencil references](glnext/README.md), [partially bound
storage arrays](vknext/README.md) and [queue completion](clnext/README.md).
The unmodified release3 input retains a blank-line warning. All new
patches require strict whitespace checks.
The Rust assembler reproduced both plans and restored the original
tree after each. It rejected an already patched input and a modified
queue patch in separate negative controls.

## ARM64 development results

The M5 ran isolated Linux builds without a DRM device. The values
below identify the integrated builds in that environment. The GL,
Vulkan and OpenCL versions come from driver queries under the shim.

| Driver | SHA-256 |
| --- | --- |
| Gallium GL 4.6 core | `40f468fc5e80d946539b8c3c121c5fcade5c8351e2b843586dbf8e9b373f2dd6` |
| Broadcom Vulkan 1.4.370 | `7564af9a1404ded1e160b9fad7f4aaf0249a72b401e5f29cc1f0128c66c861da` |
| Rusticl OpenCL 3.1 | `8118b93b98e6bfc1253bee62b704ee5830d25bc35a7b4cb88cc74c4c487dbd94` |

* GL selected 108 fixed stencil references, up from zero on this test.
  Twelve varying cases and one ordinary draw stayed on the expected
  paths. The reader rejected 2,900 mutations and the previous 519 rows
  matched. A separate llvmpipe 4.5 reference verified 30,976 stencil
  and color samples twice. The V3D trace did no pixel readback.
* Vulkan generated different QPU programs for exactly eight partially
  bound cases. Each matched its update-after-bind control. All 24
  remaining programs and the earlier 16 runtime-array programs were
  unchanged. The four startup records occurred before the test marker.
  The first comparison that counted them as workload entries is retained.
* Rusticl reproduced five false successes after fence export failed.
  The fix returned CL_OUT_OF_RESOURCES five times on the affected queues.
  Two empty-queue checks still succeeded. The earlier three event errors
  and nine command-packet checks also matched. The SDK selected upstream
  libclc 0.2.0 and warned that mesa-libclc was unavailable. The V3D shim
  still reports unknown parameter 4096 and failed exports.

## Integration checks

Both GL and Vulkan reproduced their isolated library hashes in the
combined build. The four Vulkan pipeline round trips passed, as did
12 simulated import failures with the binary-tess fault observer.
The initial attempt mistakenly used the ordinary driver for that
negative control. It stopped when the import succeeded. Rebuilding
without the diagnostic after the corrected run restored the ordinary
binary and round-trip results.

Rusticl also links the V3D stencil compiler. Removing only offsets.patch
reproduced the isolated Rusticl binary 58e4e266. Reapplying it restored
8118b93b. The error logs matched byte for byte. The integrated packet
recorder matched the six barrier and three ordinary cases, then its
removal restored 8118b93b again.

## Remaining validation

Keep the earlier DeviceLost and the incomplete recovery check open.
An application-visible version under the shim establishes no physical
conformance. With separate authorization and verified recovery, start
with a small positive OpenCL kernel, successful event and clFinish,
and exact readback. Then check stencil and color on V3D and exercise
partially populated Vulkan descriptor arrays using only valid dynamic
indices. Verify cleanup and reset counters for each independent run.
Keep full conformance deferred until the assembled port is stable.
