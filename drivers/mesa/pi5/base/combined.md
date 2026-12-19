### One combined source build

The [private source patch](deliver2/Pi5.patch) applies to Command Mesa `5040b58efe`. It combines 129 file changes. I [rebuilt and reversed it](deliver2.log) on the M5. Both ARM64 libraries reproduced the first combined build byte for byte. The combined Vulkan library is `5f3ef4e1`, distinct from the isolated `bd0e706d` fix and the earlier Pi test build. The [combined library](joint2/pairvk.out) passed all 24,960 command recording checks. The GL library still reports [4.0 core and ES 3.2](joint2/pairgl.caps).

The [independent GL reader](verify/result.log) matched 288 recorded resource bindings, including 96 sample count, 96 texture width and 96 image width observations. It rejected 2,970 corrupted inputs. [Build notes and exact driver hashes](BUILD.md) separate these results from the hardware review.
