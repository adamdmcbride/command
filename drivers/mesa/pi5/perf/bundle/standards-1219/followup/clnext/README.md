# Rusticl blocking finish on a failed fence

Use the private baseline specified in [the comparison](../README.md).
It includes ../../cl/queue.patch. Build ../../cl/clsim.cpp once and
run that same executable against the two private ICDs.

The existing worker returns CL_OUT_OF_RESOURCES when export fails and keeps that failure for later commands. The blocking flush waits on a weak event and discards its status. Once the event expires there is no status left to query. Record the fence failure on its queue before publishing a terminal event status, including failed fence waits and reset reported at flush. Every blocking flush still waits for its last live event and now checks the queue flag even if that event expired. The flag stays set for the lifetime of this affected queue. The worker and signal paths hold no new lasting references. Neither other queues nor nonblocking flush inherit this flag. No capability or provider changes.

## Off-device contract

Use the existing isolated V3D shim and private Rusticl ICD with the same build settings and no packet interceptor for these modes. Require the actual export failure diagnostic and normal process exit. Reject hangs, panics, signals or any unexpected return code. Run the same clsim executable against both driver builds.

- Original tree with --finish-control should reproduce five false successes.
- Patched tree with --finish-fence should return CL_OUT_OF_RESOURCES five times.
- Reverse to the original and repeat the control.
- Retain --missing-fence for batch and event regressions. The separate --packets mode still requires the pre-submit recorder.

Expected final lines for the two respective modes

```
CLSIM_FINISH mode=control finish=0 cases=5 empty=2 wait=-14 event=-5 refs=1 readbacks=0
CLSIM_FINISH mode=guarded finish=-5 cases=5 empty=2 wait=-14 event=-5 refs=1 readbacks=0
```

Check stderr CLSIM_FINISH_CASE in order for retained, expired, repeat, subsequent and no-event. The probe checks both clean empty queues, clFlush success, wait-list error -14 and event status -5. The reference-count check uses the specific Rusticl mapping from CL_EVENT_REFERENCE_COUNT to Arc::strong_count. It requires only one strong reference before the final client release in the isolated single-client run. This observation is specific to this implementation.

This probe exercises the ordinary command queue with a missing export. It does not exercise a successful fence, reset reporting, a failed fence wait, concurrent submissions or execution on a device. It establishes no GPU results or conformance. A separate positive control needs a real working provider and verified results with successful clFinish. No hardware authorization is implied.
