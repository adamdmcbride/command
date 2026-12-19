# FEX GLX error delivery regression

This is an **offline comparison fixture**. No launcher, system library or
build recipe selects these thunks. Keep the paired host and guest libraries
together and separate from the Steam install. The installed Planetary
launcher still uses the previously verified route.

The failing client asks for a 4.6 core context on a renderer that cannot
supply it. Xlib on the host receives a synchronous GLXBadFBConfig with
minor opcode zero. The client needs its own Xlib error handler to observe
that failure before requesting a supported context.

[The comparison patch](0001-glx-error-delivery.patch) targets
[FEX 5c82a4d3](https://github.com/FEX-Emu/FEX/tree/5c82a4d3ccfdc30db601e32b2abdefe33eb968d5).
It saves the matching host error during context creation, restores the
translator and unlocks the host display before passing error fields to guest
Xlib. The guest uses its own X connection and sequence number. The link-only
placeholder for `_XError` must never be used as a runtime provider.

## Reproduce the checks

Use an isolated checkout at the stated revision. Apply the patch there once
and point `gl` to its ThunkLibs/libGL directory. With ARM64 Linux, Xvfb, X11
and GL development files installed, compile in a temporary output directory.
The commands below assume the compiler is run from this fixture directory.

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Werror -I"$gl" check.cpp -lX11 -lGL -ldl -o "$out/check"
g++ -std=c++20 -O2 -Wall -Wextra -Werror guest-test.cpp -lX11 -lGL -o "$out/guest-test"
g++ -std=c++20 -O2 -Wall -Wextra -Werror -pthread threads.cpp -lX11 -lGL -o "$out/threads"
xvfb-run -a "$out/check"
xvfb-run -a "$out/guest-test"
timeout 30 xvfb-run -a "$out/threads"
```

Use a renderer which rejects 4.6 and accepts 3.1 without version overrides.
The native [two-display test](check.cpp) must transfer four errors with
matching serials, restore host dispatch and leave unrelated BadMatch on the
host. The [client](guest-test.cpp) expects three rejections and a usable
3.1 request. Run each again under Xvfb with the argument `default`. Expect
exit 1 from the default X error handler. Native runs exercise the fixture
and headers only.

The [two-thread client](threads.cpp) opens a separate X connection per
thread and synchronizes concurrent requests. Each thread must receive 16
expected rejections on its own display and successfully create four
supported contexts. Check the exit status and both per-thread counts.
The printed request totals alone are fixed labels.

For the FEX comparison compile that same client for x86-64 and hold its
bytes constant. Regenerate both thunk interfaces and build both libraries
from the same revision for each arm. The December 15 ARM64 Linux experiment
used FEX 2612 and Xvfb with Mesa 25.0.7 llvmpipe. The original pair exited
139 on GLXBadFBConfig. The patched pair returned zero and the default-handler
control exited 1. The successful 3.1 request produced a 4.5 compatibility
profile. This provides no evidence of hardware OpenGL 4.6.

| Recorded input | SHA-256 |
| --- | --- |
| Patch | `483399aef2b40321244431a1e4c8935acfc6df2d663c122339ed58d3bf0b4eca` |
| x86-64 client | `0596ef57cc07531baf6a51e00273bbf214f9df66c545f029225ffc15a70dd36e` |
| x86-64 two-thread client | `d9299222eeb426ddfd1071a18dfd0d708a5ba3a5dbe81cddc6f16831ecb3c237` |
| Original guest | `b5f86867b37dedbd605309b4d12b57a668317acbc5f27e3ef023939d5882c390` |
| Original host | `e3507160a55cec0b78b5fd6c80d185e580ef64c21432f6968e309c48235a3ce5` |
| Patched guest | `32b0006d150e71910cf026d3ac37ce286946eaca52612f39846466a3cfb490c3` |
| Patched host | `db12b536b70baacb9a14a2a233137d15086e99103f09644953c31172eba186aa` |

## Limits

The revised host checks the loaded GLX function on both entry paths. It
requires successful XInitThreads at registration and a lockable display
before forwarding. The two-thread client passed three trials through the
paired thunks. This covers separate guest displays. Shared guest displays
and concurrent use by a browser are still unverified.

Before any hardware trial verify that the actual FEX executable exports
`MakeHostTrampolineForGuestFunction` and guest Xlib exports `_XError`.
The host uses the trampoline unconditionally despite its weak linkage.
Verify the guest GL provider and guest thunk both resolve to the tested
guest bytes and the host thunk resolves to the paired host bytes. Keep the
standalone client check separate from any game or Gamescope trial.

## Follow-up on context creation errors

Apply [0002](0002-context-errors.patch) after 0001 on the same upstream
revision for the private v3 comparison. This replaces the paired host with
d20a1166 and retains guest 32b0006d. It forwards synchronous BadMatch,
BadValue, BadAlloc, GLXBadContext, GLXBadFBConfig and GLXBadProfileARB
when the display, opcode and minor code match. It retains the prior
translator and delivers to the guest after unlocking the display.

[The context fixtures](contexts) include offline Xlib routing, concurrent
displays and default-handler controls. The synthetic 9.9 request is for
a disposable reference environment only. Under public FEX 2612 with Xvfb,
the normal sequence passed on both versions. The extra BadMatch control
failed with the previous host and passed with 0002. The default handler
still reported failure when unhandled. Only pi.cpp targets the original
isolated Pi context comparison. Never install these test pairs into Steam.
See [the browser results](browser/README.md) for the separate application failure.
