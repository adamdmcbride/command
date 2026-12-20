# Rusticl callbacks after a failed fence

Private comparison for the OpenCL stack at OS 68a497d, including the queue fix from clnext. Apply callback.patch after that stack. The fix changes core/event.rs only.

| core/event.rs | Git blob |
| --- | --- |
| Before and reversed | 8e7b6a56ae99d77ca128a6ab5b1349ec77bfdcf8 |
| Revised | 6abfff28cc65ae17263653c18fbccb5857e78dcb |

When the callback is already armed, Event::set_status passes a negative terminal status through to it. When the callback is registered after the same failure, Event::add_cb previously supplied the requested stage, so a CL_COMPLETE callback could report success. Both paths now preserve a negative status. Successful delivery still reports the requested stage and executes outside the state lock.

The [OpenCL callback specification](https://registry.khronos.org/OpenCL/specs/unified/refpages/man/html/clSetEventCallback.html) requires the abnormal termination code to reach the callback.

## Test contract

Use one C++17 build of ../../cl/clsim.cpp with the existing private V3D shim, private Rusticl ICD, no real DRM node and no packet interceptor. Keep the outer timeout. Require normal exit zero, an actual export failure diagnostic, no panic and all seven CLSIM_CALLBACK_CASE lines in slot order, each calls=1. Use --callback-control before and after reversal, --callback-fence for the changed driver. The modes select assertions only. A mismatched mode and driver must fail.

| Slot | Event and registration | Control | Revised |
| --- | --- | ---: | ---: |
| 0 | Successful user event, before completion | 0 | 0 |
| 1 | Successful user event, after completion | 0 | 0 |
| 2 | Same event, late CL_SUBMITTED request | 2 | 2 |
| 3 | Failed user event, before failure | -77 | -77 |
| 4 | Failed user event, after failure | 0 | -77 |
| 5 | NDRange, before explicit flush | -5 | -5 |
| 6 | Same NDRange, after wait and negative status query | 0 | -5 |

Expected final lines

```
CLSIM_CALLBACK mode=control callbacks=7 user_late=0 fence_late=0 blocking=-5 finish=-5 readbacks=0
CLSIM_CALLBACK mode=guarded callbacks=7 user_late=-77 fence_late=-5 blocking=-5 finish=-5 readbacks=0
```

Both failures must return -14 from clWaitForEvents. Both drivers must also propagate -5 to the subsequent blocking clEnqueueWriteBuffer and clFinish on that queue. The blocking path already uses q.flush(true)? in api/event.rs, so it needs no change here. The callback records use atomics and the verifier allows the worker to publish after an event waiter wakes.

The user event is a positive API control only. A successful device fence, actual output, reset behavior and conformance remain untested by this probe. No capability, installation or hardware changes.
