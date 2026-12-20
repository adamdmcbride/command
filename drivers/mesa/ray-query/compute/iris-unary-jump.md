# Unary BVH links and nested scheduling

19 December 2026 · [Timings and five FLIP comparisons](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/report.html) · [Previous Iris measurements](iris-compute-profile.md) · [Local experiment directory](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/)

**Keep the existing masked walker for this Mac.** No tested change demonstrated a speedup at matching quality. None of the 2,524 timed gameplay frames finished work in 16.67 ms. The fastest work interval was 46.62 ms, even before thermal pacing. The tested options remain off by default.

| Standalone q2demo1 | FPS | Work ms | Query passes ms | Mean FLIP vs 140 | First capture FLIP |
| --- | ---: | ---: | ---: | ---: | ---: |
| [140 · Existing control](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/verify-140.log) | 5.74 | 61.22 | 34.23 | — | — |
| [146 · Unary links alone](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/verify-146.log) | 5.57 | 61.98 | 34.48 | 0.03082 | 0.0000134 |
| [148 · Unary links and whole groups](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/verify-148.log) | 5.69 | 61.30 | 34.16 | 0.03615 | 0.0000035 |
| [144 · Unary links and nested tiles, rejected](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/verify-144.log) | 5.74 | 62.10 | 34.98 | 0.03712 | 0.0260446 |

Each timing row represents one full run. All four and the separate counter run peaked at 77°C. No thermal pause or change in the package throttle counter occurred during any of these runs. The short tests do not establish sustained thermal stability. Session 147 exited before launch because available memory was below 4.75 GiB. Session 148 used the same limit. All jobs [released the GPU](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/handback.log).

## Which Quake

The measured program was **standalone Quake II RTX 1.8.1**. It submitted ray queries through the private Command Mesa Vulkan layer. The Studio example loads a Quake II map into a separate project. Its path mode updates selected lightmap texels with bounce rays and can update probes. Neither the timedemo frame rate nor its FLIP results describe that scene.

As a separate [offline compatibility check](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/studio-shaders/check.log), both embedded compute shaders in Studio's `studio/binding/command_bsp.cpp` compiled for Vulkan 1.2. The translator lowered the five ray-query initialization sites and the outputs passed SPIR-V validation. Both use 64×1×1 workgroups. Enabling 2D scheduling produced byte-identical SPIR-V to ordinary lowering. This check did not launch Studio or measure its performance.

## Experimental options

* Generate the ordered wide builder and shaders with `COMMAND_QUERY_SAH_LEVELS=1`, `COMMAND_QUERY_SINGLETON_LEAVES=ON` and `COMMAND_QUERY_UNARY_JUMP=ON`. Use the same options when consuming prepared headers. Generation selects masked step traversal. The compact sidecar, deferred pruning and relay path are incompatible. The build checks the order version and the builder and walker hashes. A negative test [replacing only the walker](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/mixed-build.log) failed configuration as intended.
* [Ordered construction](spatial.cpp) propagates the sole valid link through a branch with one live child. The last workgroup shares links alongside the bounds. Full-precision bounds and both children of every split stay in the heap. The [walker](walker.cpp) uses the destination index and shifts the deferred-sibling bits by the skipped depth. A promoted leaf retains the direct child position. A pop can still walk the original heap. No intersection threshold changes.
* `COMMAND_QUERY_NESTED_TILES=1` selects the [SPIR-V transform](lower.cpp) independently of the builder. Two disjoint bit swaps assign adjacent invocations to 4×2 patches and move groups in 4×2 patches. Incomplete group strips keep their original groups. Only eligible compute modules with fixed power-of-two group sizes and compatible invocation IDs qualify. Other shaders retain their launch mapping. The layer logs every transform with `unit=nested`. The mapping cannot guarantee the order in which a GPU schedules workgroups.

When descriptor pages are active, nested scheduling now retains the outer group permutation only. The log shows `group_fallback=descriptor_pages` and `unit=group`. This preserves lane membership for the subgroup ballots inserted by descriptor translation. The fix is selected by the device path. It has no game, shader ID or scene checks. The older explicit lane-only experiments still exist as separate flags.

Vulkan pipelines created with `VK_PIPELINE_CREATE_DISPATCH_BASE_BIT` can shift their dispatch origin. The shader cannot deduce that origin from the workgroup count. The [layer](layer.cpp) keeps a copy of the original code while a group-remapped shader module lives. For pipelines allowing offsets it lowers the original code again without scheduling. The temporary shader is released when pipeline creation returns. Shader module creation flags or extension chains disable group remapping.

## Replay and validation

The [host test suite](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/jump139-test.log) passed 428 tests, including shader validation. Those are local tests. On an Apple M3 Max through Vulkan, `vulkan-queries --check-jumps ORDER.spv` checked all 4,095 internal nodes in a sparse GPU-built tree against the expected links and masks. The independent replay used two previously captured Quake II RTX ray streams. The converted trees preserve the geometry. Both `--nested` and `--ragged-nested` matched the control byte for byte across 6,703,765 hit records per configuration. The ragged replay includes a 19×25×2 grid and the temporal predictor.

| Capture | Rays | Singleton node visits | Unary node visits | Reduction |
| --- | ---: | ---: | ---: | ---: |
| 59 | 3,352,634 | 169,758,343 | 169,635,486 | 0.072% |
| 60 | 3,351,131 | 130,895,424 | 128,150,254 | 2.097% |
| Total | 6,703,765 | 300,653,767 | 297,785,740 | 0.954% |

The separate [counting replay](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/reduction.log) recorded fewer visits for 1,372,192 rays and no increases. Visit counts measure tree work. The extra instructions for each visited node still cost time. Replay agreement does not establish game image parity, frame rate or sustained thermals on Intel.

The offset regression test compiled the [replay shader](replay_query.cpp) with `OFFSET_GRID` and passed the original SPIR-V through the layer with nested scheduling enabled. The same module creates both an ordinary pipeline and a dispatch-base pipeline in one call. The second starts at group (1,0,0) with 64×16 groups. Both [scene 59](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/offset-layer-59.log) and [scene 60](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/offset-layer-60.log) selected the fallback only for pipeline index 1. All hit records matched the reference on the M3 Max. Use the private ICD and layer path, the corresponding capture with an expanded ordered tree and its previously verified output.

```sh
replay-query > offset.comp
glslangValidator -V --target-env vulkan1.2 -DOFFSET_GRID=1 offset.comp -o offset.spv
spirv-val --target-env vulkan1.2 offset.spv
VK_INSTANCE_LAYERS=VK_LAYER_COMMAND_compute COMMAND_QUERY_DEVICE_BUILD=1 \
  COMMAND_QUERY_ENABLE=1 COMMAND_QUERY_NESTED_TILES=1 COMMAND_QUERY_LOG=offset.log \
  vulkan-queries --layer-base scene.cqr offset.spv offset.bin
grep 'group_fallback=dispatch_base index=1' offset.log
cmp offset.bin control.bin
```

## Physical run protocol

The Linux Mac uses HasVK with the private Command Mesa Vulkan compute layer, an Xwayland shared-memory preview and the same unmodified q2demo1 timedemo as the [previous runs](iris-compute-profile.md). The 640×360 output uses a 320×180 internal image, one indirect bounce, caustics, fixed resolution and the existing reduced texture residency. Score five full screenshots at waits 12, 57, 210, 400 and 600 using LDR-FLIP. Compare with repeated controls because timing and particle effects influence playback. Measure gameplay work separately from the controller's sleep. GPU timestamps overlap the frame interval.

The harness waits for the shared GPU lock, AC, active cooling, a package reading at or below 60°C and the active unlocked desktop. The original 5.5 GiB preflight blocked launches with two desktops resident. Run 140 used a 5 GiB gate with a live guard. Available memory fell from 5,367,800 to 2,584,096 KiB, a draw of 2.65 GiB. Run 141 exited before launch with 5,189,004 KiB available. The revised 4.75 GiB startup check budgets 3.25 GiB for the workload above a 1.5 GiB live reserve. `COMMAND_QUERY_MEMORY_GUARD=1` samples about every 50 ms and stops below the reserve or on missing readings. The thermal controller still pauses at 81°C, resumes at or below 74°C and aborts at 85°C or on a fourth pause. Compare package throttle counts before and after each timedemo.

## What changed in Quake

The control (140) and original nested prototype (144) ran on the same Intel Iris 5100, both with 3,155 query dispatches and 631 gameplay frames. They averaged 5.736 and 5.737 FPS. Frame work increased from 61.22 to 62.10 ms and the five timestamped query pipelines from 34.23 to 34.98 ms. These passes include shading. Only [226 of 631 matched frame positions](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/paired-144.log) were faster with the prototype. The driver remained opt-in.

The [four matched control runs](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/quality-140.tsv) were 64, 68, 69 and 140. Across their six pairs, mean FLIP averaged 0.03160 and ranged from 0.02999 to 0.03349. This is a descriptive comparison, not an acceptance threshold. Every first capture matched. The [prototype](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/quality-144.tsv) scored 0.03712 against 140, including 0.02604 on the first image. At the same wait it matched the earlier lane-only run 48 within 0.000004 mean FLIP. Whole-group run 52 matched 140 within 0.000004. This isolates a sensitivity to changing lane membership. The precise shading operation responsible is unknown.

The separate instrumented prototype (145) sampled 974,854 of 244,688,116 rays. Against the [earlier instrumentation control](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/verify-70.log), visits per sampled ray fell from 38.942 to 38.852. Estimated active lanes per internal node fell from 5.591 to 5.484 out of eight. Estimated subgroup steps per ray increased from 6.965 to 7.084. Timing excludes these diagnostic runs. On the [physical Intel GPU](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/native145/check-jumps.log), the separate sparse builder test verified 4,095 nodes and peaked at 61°C.

Comparing controls 140 and 70 with prototypes 144 and 145, the [repeat screen](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/nested-repeat/count.txt) flagged 6,892 pixels at the first wait. A pixel must reach FLIP 0.10 across all four cross-path pairs and remain below 0.01 in both within-path repeats. The [same check on controls](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/control-repeat/count.txt) found zero at the first wait. This is why the page path now keeps lanes together.

With scheduling disabled, the [unary-only capture scores](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/quality-146.tsv) against the four controls were all inside their repeat range. With the revised scheduling path, the verifier required a page fallback and a whole-group permutation for each of the four query modules. The [first capture](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/maps/148-0-flip.png) nearly matched, but the [five-capture means](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/quality-148.tsv) against those controls were still 0.03384–0.03716. The [wait 210 map](../../../../work/ray-query-1217/mac95/linux/iris60/packed1219/maps/148-2-flip.png) shows large local errors. Motion and exact lighting differences have not been separated for those later frames. All five images count toward each mean.
