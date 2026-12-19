# Full Vulkan CTS on the combined V3DV build (started 2026-12-18)

Claude continued Codex's Vulkan 1.4 conformance lane. The earlier full run (driver `bccb7893`,
groups 0–2 complete with zero failures, see [Standards.md][std]) stopped in group 3. Its last
stop (`f03m`) was the old harness's own rule that any stderr byte ends the group. The bytes were
the expected `Failed to allocate host memory for cache bo list` lines that the
`simulate_oom` cases provoke on purpose. The case it stopped in,
`dEQP-VK.wsi.xcb.swapchain.simulate_oom.image_usage`, passes on the combined driver.
The `bccb7893` library is not on the Pi, the M3 or the M5 any more, so group 3 can't be
finished in that result set. This run starts one fresh result set on the newest build.

## Inputs (hashes in `~/cts-combined/runs/inputs.sha` on the Pi)

| File | SHA-256 prefix | Source |
|---|---|---|
| V3DV driver | `5f3ef4e1` | Combined build of `port17/deliver2/Pi5.patch` on Mesa `5040b58efe` (0001–0008 plus the partial-clear, compiler and GL work) |
| Vulkan loader | `a77b2e6d` | Vulkan-Loader v1.4.370 |
| deqp-vk | `4295afff` | VK-GL-CTS 1.4.7.2 Default target (headless, Wayland, XCB, Xlib) |
| Case lists | `39052956` | `vk-default` hierarchy, 198 lists |
| Gallium for the private compositor | `c965dfd5` | Stock gallium rebuilt against the Pi's Expat |

GPU V3D 7.1.10.2, kernel 7.4.0-rc6-command-pi5-r26, Command OS on the Pi 5. The installed
driver, loader and session are not changed.

## How it runs

[run-fractions.sh](run-fractions.sh) runs one fraction at a time (`--deqp-fraction=N,16` with the
mandatory list, enumerated first, then run from that exact list). Each part runs inside a private
`kwin_wayland --virtual` with its own Xwayland, under bwrap, which binds the rebuilt gallium over the
installed one for that process tree only. The installed `libgallium` imports
`XML_GetCurrentByteIndex64`, which the Pi's Expat 2.7.x lacks. GBM in the compositor and Xwayland
then fell back to software, so XCB, Xlib and Wayland presentation all reported unsupported or
surface-lost. With the bind, an 11-case smoke test passed 11/11 across headless, Wayland, XCB and
Xlib.

When deqp-vk dies, the case it was running is recorded as a crash in `crashes.txt`. The run
then continues with the next case. Execution order was checked to equal list order. A kill test
recorded 4,125 + 1 crash + 875 = 5,001 cases. Three crashes in a row with no case finished between
them stop the whole run. Stderr is kept and never stops a run. The fan is held at cooling state 4
(PWM 255) under the `user_space` thermal policy. `step_wise` is restored at the end. The runner
waits while the SoC is at 80 °C or above.

Order: fractions 3–15 first (never covered before), then 0–2, so all 16 come from one driver.

```sh
# on the Pi, as steamos
systemctl --user status cts-combined
bash ~/cts-combined/summarize-fractions.sh ~/cts-combined/runs | column -t
```

[summarize-fractions.sh](summarize-fractions.sh) prints per-fraction Pass, NotSupported, Fail,
warnings, other statuses, crashes and missing cases. It writes every non-pass to `runs/failures.tsv`.

## Results

**Stopped 2026-12-18 14:20 UTC by the owner's decision:** full conformance waits until the driver
work is done. Fraction 3 reached 201,277 of 205,123 cases: 32,859 Pass, 168,418 NotSupported,
0 Fail, 0 crashes. That partial set is kept in `~/cts-combined/runs/f03` on the Pi. Restart later
on the final driver from a fresh `runs/` directory. The fan was returned to `step_wise`.

Progress and results are appended below as fractions finish. A finished fraction with zero
missing cases counts as covered. This is a private development run, not a Khronos submission.

[std]: ../../../../../../command-build/coord-635e-1212-1026/fleet/monitor/os-recovery-061-062-20261214/graphics-1215/port17/Standards.md
