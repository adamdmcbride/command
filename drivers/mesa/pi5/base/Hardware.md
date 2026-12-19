# Vulkan partial-clear test on the Raspberry Pi 5

**17 December 2026, Eastern time** · Command OS · ARM64 · Operator 02

The test checks whether partial clears preserve the values a shader reads from push constants. When the application set a range to zero and those bytes were already zero, the old driver could skip recording the range. Its internal clear operation could then overwrite those values without restoring them. A screen full of correct nonzero examples would miss the fault. The test includes zero values, a zero tail, an offset range and controls.

The [reviewed scope](FOCUSED.md) pairs the isolated Vulkan driver `bd0e706d` with the protected client `67eb8845`. The [operator protocol](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases-02/REVIEW.md) covers temporary files, driver identity, cooling, output checks, cleanup and desktop health. This is a short regression under Vulkan 1.4.370 using commands available in Vulkan 1.1. It gives no conformance credit to the combined library `5f3ef4e1`.

## Before loading a driver

The [two read-only observations](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases-02/admission/HANDBACK.md) both passed. I rechecked all 43 files, independently reconstructed both login reports and reproduced the [two-buffer comparison](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases-02/admission/pair.audit). One KDE desktop was active. Its two 1920×1080 buffers alternated as expected. All six display memory readings were 39,564 KiB free out of 65,536 KiB. The hottest idle reading was 49.60 °C. No new kernel fault or thermal alarm appeared, and both pairs of locks released.

The [temporary package](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases-02/stage/HANDBACK.md) contained only the client, driver manifest, driver and observer. The [eight original entries](stage-ledger.txt) cover the four directories and these four files. I checked the original file digests and permissions, the transfer digest, all 32 operator records and regenerated each of the five bound scripts independently. The active desktop, unoccupied locks on release, memory readings and login evidence matched.

Both independent [first](../mesa-match/pix40-1217/four/pixel.1.read) and [second](../mesa-match/pix40-1217/four/pixel.2.read) software references predict the same 46,080 bytes. A real readback must have the SHA-256 digest `40d93e8607c7c47ca2ad6920345545e8c2448aa0af2ed50caada7c8dfc59de98`, matching both files byte for byte.

## First attempt and cleanup

The [first dependency check](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases-02/abi/HOLD.md) exited 1 before the cooling helper or the Vulkan client ran. The helper passed its symbol check. Line 151 in the service expected only `libc.so.6`. [I independently checked all four ARM64 files](loader-review.log) and confirmed the helper lists both `libc.so.6` and `ld-linux-aarch64.so.1`. Both were already verified by exact file digest. This was a test harness error. It earns no GPU credit.

The failed shell exited before printing its lock release markers. The [unused-package cleanup and independent follow-up](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases-02/CLOSURE.md) reacquired both locks twice, verified every object and removed just the four staged files and four empty directories. I matched all 49 closure records, 18 login rows, both pairs of display snapshots, automatic fan control at PWM 75 and state 1, and 39,564 KiB still free. The independent check reported zero remaining leases and recovery status 0. The first local replay of my end-of-log check looked for the release marker on the last line. The post script emits a separate recovery status after it. I reran the check requiring both lines in that order.

## Corrected dependency check

I verified the [three corresponding source edits](helper-dependencies.patch) for the [revised test harness](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/REVIEW.md) on the original and revised files. Both paths now require exactly the reviewed names, order and ELF tags. The existing hash checks for each provider remain. The admission and cleanup scripts did not change. My [independent replay](loader-fix.log) accepted the archived GNU and current LLVM readings and rejected all 12 malformed lists. The revised package matched 4 top-level records, 100 materials, 19 references and 15 files used for the test phases.

Two new admissions and the [fresh package](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/stage/HANDBACK.md) passed. The [second set of file identities](stage2-ledger.txt) is independent of the original. All five regenerated files matched. The corrected [Pi dependency check](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/abi/HANDBACK.md) passed with all 29 identities. I rechecked 42 admission, 32 staging and 33 dependency records, the three sets of imported symbols, the paired display checks, session diagnostics, and the [cooling trace](fan-deps.log). There were 16 full-drive and 33 cooldown samples, all at PWM 255 and state 4. The maximum recorded temperature across those samples was 48.50 °C. Automatic control returned and the lock count returned to zero.

For independent analysis I compiled the [pixel reader](../mesa-match/roles40-1217/input/read.cpp) and [channel reader](../mesa-match/roles40-1217/input/channels.cpp) on the M3 from the reviewed inputs. I initially omitted the required draw count define, which stopped the channel reader compilation. I then used the original ten-case definition and C++17 for both. Each [reference](host-check/control.log) passed 202 altered-byte checks, and a [synthetic transcript](host-check/controls.result) passed with logical client 123. That identity belongs only to the fixture.

## GPU results

**Passed on V3D 7.1.10.2 with Vulkan 1.4.370.** All ten fences completed. The observer saw [the same 29 executable mappings](physical/map.log) before and after the draws, including the exact staged device and driver inodes. [Both observation passes](physical/sweeps) found physical connection 45 unchanged and logical connection 46 advancing from zero to 30,816 render nanoseconds. This counter is evidence of GPU execution. The run deliberately pauses twice for observation and does not measure performance.

| Measurement | Result |
|---|---|
| [Cases and fences](physical/client.stdout) | 10 of 10 completed |
| [Shader pixels](physical/readback.log) | 640 of 640 |
| Clear rectangle pixels | 350 of 350 |
| Background pixels | 9,250 of 9,250 |
| Guard bytes | 5,120 of 5,120 |
| [Full output](physical/actual.sha) | 46,080 bytes identical to both references |
| [GPU reset checks](physical/client.stderr) | All 31 read zero in both global samples and the client sample |
| [Independent verification](physical/joined.log) | Both references passed with the independently observed client, outside time interval and per-process measurements |
| [Maximum cooling](physical/fan.verify) | 48 full and 33 drain readings at PWM 255 and level 4, 49.05 °C peak and 181 ms longest gap |

I independently decoded the four streams from the [operator log](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/live/live.log), compared the canonical encodings, matched each digest to both final inventories, and compared each decoded file with the independent operator copy. The pixel reader also rejected 202 corrupted examples. The loaded run returned zero. The temporary worker memory placement was removed, all ten peer checks matched and automatic fan control resumed. No changes were installed.

## Handback

**Complete.** The [operator review](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/live/VERIFIED.md) and my independent checks agree. The first local operator summary assumed that the boot ID appeared on the first line. The owning wrapper supplies three preamble lines. The corrected check verified all three and the boot ID, with no change to the raw record.

Both final 12-object inventories were identical. I reproduced the cleanup script from the verified inputs, eight files and four directories. The [cleanup record](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/clean/clean.log) confirms removal of every temporary file and the stage after checking for active references. The [separate post-check](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/post/post.log) verified the original KDE session, idle service hierarchy, automatic cooling, 39,564 KiB free display memory, no new kernel faults, zero retained locks and recovery status 0. The post-check ran after full-drive cooldown. The fan returned to automatic mode as intended.

Only the isolated Vulkan package received this hardware result. The combined Vulkan binary and the GL shader sample query still require their own physical checks. Full conformance remains deferred.

I verified all ten entries in the [final operator record](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/closure.sha) and all 202 entries across the six phase manifests. The [operator summary](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-phases2-02/RESULT.md) preserves the earlier dependency refusal and a local checklist correction during cleanup. Neither required a second GPU run.
