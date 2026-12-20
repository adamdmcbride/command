# Negative wait-list events

The Rusticl common enqueue helper rejected an already-failed dependency
before checking whether the request was blocking. This gave nonblocking
callers different results depending on when the dependency failed.
[dependency.patch](dependency.patch) retains the immediate error for
blocking calls. Nonblocking requests create an event and let the worker
propagate failure without running the work.

Run [clsim.cpp](../../cl/clsim.cpp) under the private ARM64 ICD and V3D
shim with a timeout. Use `--dependency-control` on the original build and
after reversal. Use `--dependency-event` on the changed driver. No packet
diagnostic is required. Reject a timeout, a panic or a fence export error
in these modes. See the [marker API](https://registry.khronos.org/OpenCL/specs/unified/refpages/man/html/clEnqueueMarkerWithWaitList.html)
and the [write API](https://registry.khronos.org/OpenCL/specs/unified/refpages/man/html/clEnqueueWriteBuffer.html).

The client creates an independent in-order queue per case. A completed
user event and a second user event form the wait list. The latter fails
before enqueue or after flush. The baseline rejected all three early
cases with −14. The revised driver accepted all six enqueues and returned
the expected command types. Waiting returned −14 on each failed command.

| Command | Event status at either timing |
| --- | ---: |
| Marker | −77 |
| Barrier | −78 |
| Nonblocking write | −79 |

A blocking write still returned −14. The client also checked malformed
wait lists and repeated attempts to set a terminal user event. These
results cover queue semantics. They do not establish successful GPU
compute, out-of-order queues, interoperability or buffer readback.
