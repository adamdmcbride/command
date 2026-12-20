# V3D OpenCL workgroup barrier isolation

## Reason

The CSD selector caps residency for workgroup barriers but still packs several workgroups in a supergroup for partial batches. V3D's TSY barrier synchronizes a whole supergroup. Independent OpenCL workgroups can take different control paths, even when each workgroup uses barriers uniformly. The narrower synchronization domain is enforced by dispatching one workgroup per supergroup for OpenCL kernels whose final compiled program reports a control barrier. A kernel with a required size also uses this guard. The rule preserves the existing tessellation discard guard and any compiler veto. It leaves GL compute, V3DV and barrier-free OpenCL packing unchanged. The command line, public caps, kernel limits, cache format, compiler flags and uniforms are unchanged.

The same gate covers ordinary barriers and wait_group_events. In src/compiler/spirv/vtn_opencl.c, SpvOpGroupAsyncCopy uses the strided libclc routine and SpvOpGroupWaitEvents emits a workgroup barrier. This depends on the final NIR barrier scan from vk14/patches/0063. The stack also already has dynamic local-index shift and wg_in_mem masks in the OpenCL series. The guard isolates workgroups regardless of the payload hypothesis.

The change isolates a scheduling hazard. The archived asy.c data in opencl/STATUS.md showed corruption at 9, 19 and 39 with packing, and zero mismatches with single-workgroup scheduling. It does not identify which hardware event caused wrong values or earlier resets. The guarded path can increase batch counts and scheduling overhead on partial groups.

## Reproduce the checks

Use the combined development series in the parent directory. It includes
opencl-next and the workgroup guard. For the isolated C++ test, verify
packet.sha256 with sha256sum -c in this directory and compile packet/check.cpp
with C++17. The packet fixture uses extracts of the old and new Gallium
launch code with modelled driver inputs. It checks 57,344 combinations
and requires one workgroup per supergroup for barriers at widths 9, 19
and 39. This checks scheduling decisions only.

For a live compiler test on Linux without a GPU, build Rusticl with V3D
from this series, once with the guard and once without it. Apply the
test-only clsim-observer.patch *after* each selection. Use a temporary
ICD directory with only the matching library. Compile clsim.cpp with
C++17, OpenCL headers, -lOpenCL and -ldl. Launch with RUSTICL_ENABLE=v3d,
the absolute ICD directory in OCL_ICD_VENDORS and only the absolute
libv3d_noop_drm_shim.so path in LD_PRELOAD. No version overrides.

Compile clsim_check.cpp with C++17 and feed the recorded stderr to
clsim_check guarded or clsim_check control. The reader requires one
packet per test, exact sizes, a final barrier for the two copy kernels,
and unchanged packing for ordinary kernels. Remove the observer and
compare the rebuilt library to its uninstrumented hash.

A physical copy check must validate the data and reset counters. The earlier
packed control stays off the device. Half Ops and C11 atomics have their
own unresolved resets and are outside this change.

## Packet capture and synchronization limits

Use the instrumented library only inside the isolated no-device guest.
Run clsim --packets and require its zero exit status, nine recorded packets,
zero submissions and zero readbacks. The parent starts a separate process
for each packet. The observer finishes the packet fields and stops the
child with status 78 before creating the job. A different exit, signal or
unflushed record is a failure. Require the separate reader to accept the
entire ordered trace including the parent markers. The observer must never
be included in a packaged library.

The ordinary client without --packets requests real completion. On the
recorded no-device setup the first queue flush logged Export failed,
followed by a Rusticl worker panic at context.rs:746. The shim stubs
DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD. No completion is credited. Preserve this
failure independently of the pre-submit test. The M5 SDK also warned that
it could not identify the patched libclc. The runtime must be checked
separately with a working fence provider and the intended library.

## Queue error regression

queue.patch adds a fallible flush for Rusticl queue events. Both a missing
fence and a reported reset send the existing CL_OUT_OF_RESOURCES event
status. A real fence with no reset follows the original completion worker
path. The separate helper-context interfaces still require a valid fence.

Run clsim --missing-fence on the uninstrumented driver in the no-device
guest only. This is a negative test. Require evidence of failed export
in stderr, two clWaitForEvents errors, all three retained event statuses
equal to CL_OUT_OF_RESOURCES, no worker panic and no timeout. The second
flush checks the same queue after the error. It does not promise that
an errored queue can resume useful execution. Treat a successful event
as a test failure. Check corrected and reverted library digests separately.
