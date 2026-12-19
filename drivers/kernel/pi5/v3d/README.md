# v3d kernel backports for the Pi 5 (for r28; perf lane, R-0674/R-0677)

Base: r26 = Linux 292ac9b693fa (v7.4-rc6) + command-r26.patch (sha256 b168b137…41f0). r26 does not change
drivers/gpu/drm/v3d. Compared on 2026-12-19 with:

- torvalds/master 01501348095 (7.4-rc8 merges): no v3d commits after rc6.
- drm-misc-next 078561e859fc: 5 v3d commits after rc6 (4 taken; "Remove V3D 3.3 and 4.1 support" left out: no
  Pi 5 effect, only churn).
- drm-misc-fixes: nothing new for v3d.
- raspberrypi/linux rpi-7.4.y aec4d09ebd6: no change to drivers/gpu/drm/v3d against rc6.
- dri-devel patchwork (series from 2026-05-30 to 2026-12-19 with "v3d" in the name). Series already in rc6 were
  dropped, and so were series whose bug the rc6 refactor of v3d_submit.c already fixed (174304, 174359, 169983,
  169985, 167592). 172283 also applies, but to the pre-refactor cleanup path, and it would double-free on rc6.

Apply all ten in `patches/series` order (git am). The coordinator took 0009 and 0010 into r28 as well (2026-12-19).

| # | Patch | What it fixes or adds | Upstream | UAPI |
|---|---|---|---|---|
| 0001 | Validate the v71 fields of the TFU submit ioctl | Rejects nonzero pad and v71-only fields on older GPUs; prerequisite for 0003 | drm-misc-next 631673a0c24f | no (stricter checks only) |
| 0002 | Only program TFU coefficients when used on V3D 7.x | On V3D 7.x, skips the YUV-coefficient MMIO writes (COEF0-3) of every TFU job unless the job uses them: less submit cost per TFU job | drm-misc-next 14e47054d77a | no |
| 0003 | Add TFU constant colour support for V3D 7.x | The TFU can fill a buffer with a constant colour (CCOL0-3), so Mesa can move clears/fills off the 3D/compute queues | drm-misc-next 731ba0986752 | **yes, additive**: `ccol[4]` inserted before `pad` in the v71 part, so drm_v3d_submit_tfu grows by 16 bytes. DRM's ioctl size handling zero-fills the field for old userspace. Also adds DRM_V3D_PARAM_SUPPORTS_TFU_CCOL |
| 0004 | Count released supergroup IDs as CSD progress on V3D 7.x | **Hang recovery.** A compute dispatch whose last batches outlive one timeout period was reset although it was still finishing supergroups. Directly relevant to the supergroup packing (perf 0002) and to long CSD jobs | drm-misc-next d0734ce1015e | no |
| 0005 | Throttle clients with too many pending jobs per queue | **Stability.** rc6 contains 226666556a9b ("Use drm_timeout_rel_to_jiffies()"), after which a zero-timeout WAIT_BO no longer sleeps. Mesa's BO cache polling then lets an offscreen client queue thousands of jobs until the shared GPU address space runs out (-ENOSPC), which crashes the application and the compositor. The fix waits at 256 pending jobs per queue until 128 remain. Normal games never reach that | patchwork 181904, `<20261217004553.3028638-1-mcanal@igalia.com>` (Igalia, reviewed) | no |
| 0006 | Initialize the core count before the IRQs are armed | A shared IRQ arriving during probe ran the handler on unpowered hardware with cores=0 (NULL active_job) | patchwork 181234 v2, `<20261211122527.1170941-1-yuanfuxie@stu.pku.edu.cn>` (tested out of tree on rc6) | no |
| 0007 | Release out-syncs when extension parsing fails | Syncobj array and reference leak on a failed MULTI_SYNC submit | patchwork 180846 v2, `<20261219063644.44294-1-yigejiang86@gmail.com>` | no |
| 0008 | Don't free the core's sg_table when PRIME import fails | **Crash fix.** A PRIME import that hits -ENOSPC double-freed the exporter's sg_table and oopsed. Seen on Pi 5 with vc4 buffers imported into v3d (raspberrypi/linux#7504). Relevant to the udmabuf/dma-buf imports Command uses | patchwork 179232, `<20261120115840.417741-1-rongh7426@gmail.com>` (tested on Pi 5, 6.18). The alternative v2 fix 178648 reworks the import path; the smaller one is taken | no |
| 0009 | Propagate a failed job's error to dependent jobs | After a GPU reset, jobs that depend on the hung job report failure instead of false success (VK_ERROR_DEVICE_LOST becomes possible). Costs one small allocation and a syncobj fence lookup per in-sync at submit. Upstream it was compile-tested only, and the author's hardware test was on a 6.12 backport | patchwork 179321, `<20261121035551.8048-1-tarelerulz@gmail.com>` | no (behaviour: errors reach dependent fences) |
| 0010 | Let a submission choose its GPU scheduling priority | Each file gets one scheduler entity per queue and priority (LOW/NORMAL/HIGH); two submit flag bits (DRM_V3D_SUBMIT_PRIORITY_LOW/HIGH, bits 30-31) on the CL, TFU, CSD and CPU ioctls pick the entity. HIGH needs CAP_SYS_NICE (checked at open) or DRM master, like amdgpu. Lets kwin schedule its composite ahead of a game's queued jobs. Running jobs are not preempted | not upstream (perf lane) | **yes**: two submit flag bits taken from the top (upstream adds flags from the bottom) and a get_param value DRM_V3D_PARAM_PRIORITY_MASK (0x1000) outside the enum, where bit N means "may submit at priority N". Mesa side: perf patch 0006 (below) |

Later, not in this series: the "write-back cacheable BOs" RFC (patchwork 177290, 12 patches; it changes drm_prime and
shmem core and adds DRM_IOCTL_V3D_SYNC_BO). That is the upstream way to get the CPU-cached GPU memory that the perf
lane now gets through udmabuf. Take it once it leaves RFC.

## Mesa side of 0010

`components/mesa/pi5/perf/patches/0006-v3d-v3dv-per-submission-GPU-scheduling-priority.patch`.
New logic is in `src/broadcom/common/v3d_priority.cpp`; the UAPI copy matches the kernel.
- **v3d:** EGL_IMG_context_priority. Its context_priority_mask comes from the param; on a kernel without it,
  there is no extension. A context created with PIPE_CONTEXT_HIGH/LOW_PRIORITY ORs its flag bits into every CL,
  TFU and CSD submit it makes, so contexts that share the screen fd keep their own priorities.
- **v3dv:** VK_KHR_global_priority, VK_EXT_global_priority and VK_EXT_global_priority_query list the levels the
  kernel allows. Each queue keeps the bits of its requested level and applies them to every submit; a level the
  kernel does not allow returns VK_ERROR_NOT_PERMITTED. On an old kernel, MEDIUM only (as before).

**Why per submission, not a per-file ioctl or a second fd per priority (2026-12-19).** The first version set the
priority on the file, so in GL, where every context of a screen shares one fd, the last context created with a
priority decided it for all of them. Two other fixes were weighed:
- *A second render-node fd per priority level.* GEM handles are per file, so every BO a context touches would need
  a PRIME export/import into that fd and a handle translation on every submit, and syncobjs would need the same
  for in/out syncs. That is a lot of new code on the hot submit path, and every BO import also costs an mmap and
  a GPU VA mapping in the second file's address space.
- *A per-submission choice.* drm_sched already orders work through one run queue per priority, and an entity is
  bound to one priority, so the kernel keeps one entity per queue and priority. The submit path changes by one
  array index. Userspace changes are a few ORs on flags it already builds. Jobs of one context keep their order
  (same entity), and jobs of different entities are ordered by the explicit and implicit fences that already
  order work across queues. This is the same model as amdgpu and msm (priority per context or submitqueue), and
  NORMAL work takes the same path as before; each file holds two more idle entities per queue.
The per-submission version was chosen.

Checks (2026-12-19): built on the M5 as d17 (prio-own, the patch file): rc=0, 92 steps, 7 warnings, all in
v3dv_host_copy.c from the Pi5-next stack (none in this patch). On the Pi with r26 (pfx-d17, ICD json pointing at
the private library): vulkaninfo lists VK_EXT_global_priority, VK_EXT_global_priority_query, VK_KHR_global_priority
and globalPriorityQuery; eglinfo (GBM) shows no EGL_IMG_context_priority, which is the old-kernel case. Not run:
any GPU job with d17, anything on r28.

## Test tool for r28

`tests/v3d_uapi_test.cpp` (C++, libdrm). Build and run lines are in its header.
- **tfu-ccol:** fills a 256x64 RGBA8UI raster with the TFU constant colour and checks every word. Also checks that
  a nonzero v71 pad is rejected.
- **priority:** checks the mask and the submit flags (both bits set gives EINVAL, HIGH gives EACCES without
  CAP_SYS_NICE). Then it checks that a small NORMAL job overtakes a 64-job LOW backlog: it must finish at least 4x
  sooner than behind a NORMAL backlog, once with the backlog on another file and once on the same file.
- **throttle:** 600 fills, each with its own syncobj. The first submit that blocks must be #256, and at most 129
  jobs may be pending when it returns.

Compiled on the Pi with -Wall -Wextra, no warnings. Run on r26 (no GPU jobs): all three subtests SKIP, as
expected. Not run: r28.

## Compile check (run 2026-12-19, M5 Lima guest)

`kcheck.sh`: rc6 tree (git archive 292ac9b693fa) + command-r26.patch + r26.config (sha 1fd1dd6c…dbdc38),
`make olddefconfig prepare`, then each patch applied in turn and `make W=1 drivers/gpu/drm/v3d/` rebuilt:
**every step compiles with 0 warnings** (13, 1, 9, 13, 13, 13, 1, 1, 1, 13, 13 objects recompiled). Rerun after
0010 became per-submission: same result, every step 0 warnings. (The first try of the new 0010 failed: the
prototypes were declared before struct v3d_submit. Fixed; kcheck.sh now prints compile errors instead of stopping
silently.) Toolchain caveat: the guest has GCC 14, not r26's LLVM-19. A clang-19 check on the Pi
session's verified r26-src is still to do. Not run: boot, IGT, any GPU test. Kernel patches stay C (in-tree driver;
the C++/Rust rule cannot apply here).
