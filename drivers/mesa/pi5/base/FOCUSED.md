# Focused Pi checks for the private port

**The standalone Vulkan regression [passed on the Pi](Hardware.md).** The GL multisample test is still awaiting hardware verification. [Current test policy](../vulkan14-1216/CURRENT-TEST-PLAN.md) reserves full conformance for the finished port. Operator 02 retains the Pi. Preserve the pending Studio display slot separately. The Studio owner reported that its older package has not been requalified following the allocator correction.

## First diagnostic — partial clear

Use only [roles2](../mesa-match/roles40-1217/roles2/review.sha) with the isolated Vulkan driver bd0e706d and client 67eb8845 after independent approval. The [client](../mesa-match/roles40-1217/input/device.cpp) uses public Vulkan calls available from API 1.1 and checks a physical V3DV 1.4.370 device. It exercises previously demonstrated data loss following a small clear. Treat it as a focused regression. It cannot verify all Vulkan 1.4 features.

- The previous single-identity client is ineligible. Verify physical and logical clients, maps, worker isolation, all expected providers including the Vulkan loader and original Expat, and 31 reset checks. The [operator review](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-roles-02/REVIEW.md) gives the exact conditions.
- Confirm ten 32×32 results including guard ranges. Require the complete 46,080-byte output to match both independent software references, both observations and the exact channels. Check all 640 shader pixels, 350 clear pixels, 9,250 background pixels and 5,120 guard bytes.
- A width of 128 bytes in the public constants layout is intentional. The internal 256-byte storage regression is a distinct test.
- The separate Vulkan binary 5f3ef4e1 in the combined package is outside this diagnostic. Its use would require its own review.

## Multisample shader check for later review

The [source](guard/query.cpp) is compiled independently for command tracing, software readback and a protected device. [The M5 hardware candidate hashes](guard2/payload.sha) identify only the proposed binaries under command-os/work/port17.1vfCaNKG. No plan here changes the prior GL order. The selected driver is joint2/pairgl.so d1e0c0b1. The only device client is guard2/device.1 f3acb8c6. Keep the host reader and reference data separate. The command trace and reference executables cannot be used for hardware.

- M5 ARM64 [build and negatives](guard2.log) compiled two byte-identical device clients. The first attempted build refused a legacy 10/40-draw assertion. The private 72-draw specialization keeps all three checkpoint types and final completion. Both protected binaries [refused the missing GPU](guard2/refused.1). The [synthetic guard](guard2/guard.out) rejected 2,170 faults. The [raw checker](guard/reset_rows.cpp) accepted a 217-row model with the supplied test identity and [refused 2,174 edits](guard2/selftest).
- Every real readback must overwrite a negative integer sentinel, including when the expected result repeats. On the [software reference](guardref1/ref1.out), 1,152 pixels matched twice. The no-device trace recorded 72 draws with 72 export errors. Any export error on real hardware fails this test.
- Admission requires verified actual EGL/V3D selection on renderD128, one independently observed GPU identity, the right loader and Expat, protected idle system, and appropriate logging capacity for all 217 observations. The client accepts no arguments and requires the native GL 4.0 core context without a version override. Keep the two observation windows separate and verify the render counter rises. Check the full [expected stream](guard/expected), the externally observed ID, ordered and bounded monotonic times, all 217 zero reset triplets and a successful exit. The stderr parser alone does not establish external time bounds. A different supported allocation count needs review against the actual profile.
- Keep sample count and width distinct. The current configuration returns four samples for requests of one and four. The width changes prove slot selection only. General mixed sample-count support, additional stages and true 1× hardware allocations remain open.

For both checks use maximum cooling throughout loaded work and cooldown, stop on drift, verify automatic restoration and independent cleanup. No package here authorizes contact, a restart, installation, system graphics changes or a new conformance run.
