# Recovery Mesa 26.2.8 uniform comparison

Private standalone comparator for the Command Pi 5 r28 recovery provider.
Build in a disposable copy of the parent readback directory. Leave the
dual-client build and the selected ICD unchanged. Never select a policy
at runtime based on the observed FD count.

## Why the probes differ

The stock run with 80486c99 printed its device properties then refused
bind_logical before CLEAR_READY. It submitted no work. In upstream
[26.2.8 v3dv_device.c](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.2.8/src/broadcom/vulkan/v3dv_device.c#L2022)
the logical device receives physical_device->render_fd. Queue sync objects
also use that file (line 1922). The measured source SHA-256 is
`0fa4819abe4023376fe8c7eae4a9e20874751bd0f04071716d108bf8a2b1d706`.
This explains the conflict with the newer probe's distinct-client rule.
The old failure line alone cannot establish the FD history.

That source also calls try_device on the primary path before the render
path (lines 1725–1726). This is consistent with the single blank-path
open diagnostic on a render-only mount. Keep the primary node hidden.
The parent must classify that exact diagnostic independently and stop
on unexpected output. A log message cannot substitute for observing
the actual DRM client.

## Required identities

The parent must verify these exact hashes before staging and independently
confirm read-only mappings, ABI, loader and provider identity during the
run. Use the current operator health, cooling, timing and restoration
checks. No Pi admission is implied.

| Input | SHA-256 |
| --- | --- |
| Recovery libvulkan_broadcom.so, 12,400,560 bytes | `4ec9c05329b69d10cef277c14914d24344a90f93beb98a5376c59491254f1d36` |
| Stock-only in-namespace icd.json | `ad42bfd43146ced0de14d499bd04fc1e4c8a597a0c3964035ac7d38bb1b8b0ea` |
| Original dual-client control | `80486c993bc0e0a332e6456d3543d49bf1a6786796601f32859a35966c9b0212` |

Reuse the parent build flags and shader generation. Reproduce the original
control first. Apply the following only inside the disposable copy, outside
any checkout.

```sh
set -eu
git apply --check stock/device.patch
git apply stock/device.patch
c++ $flags -I/usr/include/libdrm stock/test.cpp -pthread -o singletest
./singletest
c++ $flags -I/usr/include/libdrm device.cpp stock/probe.cpp -pthread -l:libvulkan.so.1 -o device
printf '%s\n' '{"file_format_version":"1.0.0","ICD":{"library_path":"/run/command-clear40/driver.so","api_version":"1.3.354"}}' > icd.json
```

Stock requires V3D 7.1.10.2, Vulkan 1.3.354, driver 109060104, one
renderD128 client before vkCreateDevice and the identical FD set and
client ID across all 33 observations. A second DRM identity fails.
Check all three reset values at each observation. CSD time must be
unchanged through the first pre-submit observation, never decrease and
finish higher. The parent must directly verify the same unique ID and
CSD increase. Preserve the original stdout handshake, 31 reset records
on stderr, ten fences, guard words and 11,520-byte Rust oracle. The
corrected driver still requires the original dual-client protocol.

## Offline M5 result

The protected stock executable reproduced twice, 83,144 bytes,
`b5779ebfe776b4db265a36e9352747a5d75a334c2cd948bd9aace041fa52720e`.
It refused absent hardware with exit 64. The single-client replay checked
33 observations and 564 refusal cases. The dual-client control reproduced
byte for byte and passed its 357 refusal and 28 metadata cases. Both
Lavapipe reference runs matched the parent Rust expected.bin, including
2,560 results and 320 guards each. Reader and shader matched the original.
The M5 stockubo.3YtoeRpX/observed.sha record is
`634f629148d356f6664517b43255c88d382668cd16922593a7319a090fd483bd`.
Physical readback, reset observations and timing remain separate.

## First operator comparison on r28

The operator ran one recovery process and one corrected process on
V3D 7.1.10.2 on December 20. Both finished ten cases, each with 16
dispatches. Both readbacks matched the original expected.bin SHA-256,
`b8ebf3987ec0edbe5b150c62f43bccc277504e6941ae07627566e9947b5f5158`.
Both reported 31 clean reset triples, automatic fan restoration and
three released leases. The stock process retained the known blank-path
open diagnostic. The initial rejected stock attempt remains a separate
pre-dispatch failure.

| Measured quantity | Recovery 4ec9c053 / b5779ebf | Corrected d668a21d / 80486c99 |
| --- | ---: | ---: |
| Vulkan API | 1.3.354 | 1.4.370 |
| Observed submitting client ID | 28 | 43 |
| First recording (ns) | 234080 | 215260 |
| Median recording over cases 1–9 (ns) | 118910 | 24630 |
| Total recording over all ten (ns) | 1318403 | 460335 |
| Total submit to fence over all ten (ns) | 5614234 | 5520333 |
| Compute engine delta (ns) | 324575 | 311105 |

For reproduction, extract record_ns and submit_wait_ns from CASE lines.
Exclude CASE 0 only for the warm median and take the fifth sorted value.
The recording interval ends before the observer and submit. Each verified
receipt contains separate timing and reset streams. The recovery receipt
SHA-256 is `b35ee598d9aece123e2a2d118dfe80dad68e4d91e18824ec7e58872f038c2a2b`
and the corrected receipt is
`2cd7e89aabafc1c2e843375c702c10494c337990d3d47cca29aff41788bf40af`.

The processes ran sequentially with different Mesa revisions and the
required distinct observer policies. Isolating a patch's effect requires
a matched revision and repeated balanced ordering. These results cover
one static binding workload only. Keep dynamic cases, general graphics
performance and conformance separate.
