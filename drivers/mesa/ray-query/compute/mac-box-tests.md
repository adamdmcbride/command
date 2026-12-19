# M5 Max indirect traversal and lighting

17 December 2026 · [Latest comparison](../../../../work/ray-query-1217/mac95/lighting206.html) · [Earlier timing order](../../../../work/ray-query-1217/mac95/ordered-pr152.tsv) · [Profile samples](../../../../work/ray-query-1217/mac95/profiles.tsv) · [Images and FLIP maps](../../../../work/ray-query-1217/mac95/flat-flip.html)

## Split granularity, contact tests and indirect traversal

[Seven-view FLIP comparison](../../../../work/ray-query-1217/mac95/lighting198.html) · [Exclusive timing order](../../../../work/ray-query-1217/mac95/ordered-pr197.tsv) · [Full timing results](../../../../work/ray-query-1217/mac95/timings197.tsv) · [Per-pass samples](../../../../work/ray-query-1217/mac95/profiles197.tsv) · [Source hashes](../../../../work/ray-query-1217/mac95/current98.sha256)

The paired-leaf configuration with 16 bins per axis remains the baseline. The [ordering kernel](spatial.cpp) can now evaluate 32 centroid bins per axis with `COMMAND_QUERY_SAH_BINS=32`. It evaluates 96 slots with the existing 128-lane group and uses another 1,344 bytes of shared histogram storage per group. The centroid key and padding boundary use the same bit shift. Tree capacity, leaf layout, memory reservations and the ray intersection program stay unchanged. The default 16-bin choice preserves existing prepared builds. The [configuration check](CMakeLists.txt) requires the `-bins32` suffix in the generated ordering metadata for 32 bins. Three invalid widths and both directions of a prepared-header mismatch were [rejected](../../../../work/ray-query-1217/mac95/testbins98.log). The default, paired and fine configurations each passed 95 host tests. The 32-bin library matched the tested `finer` binary byte for byte.

### Performance on the M5 Max

The game supplies the path tracer. Both hardware pass-through and software traversal use the Command Vulkan layer with Mesa KosmicKrisp. The 631-frame timedemo uses one indirect bounce and caustics, 960×540 internal rendering and 1280×720 output with VSync and dynamic resolution off. Four uncapped timings per renderer were interleaved. Two separate launches per renderer collected 575 observations each for the direct and first indirect passes, including shading. The Apple and 32-bin launches used the same library. The [raw log](../../../../work/ray-query-1217/mac95/m5/log/pr197.log) and [aggregation](../../../../work/ray-query-1217/mac95/timings197.cpp) cover all 18 launches.

| Path | Median FPS | FPS range | Direct ms | First indirect ms |
| --- | ---: | ---: | ---: | ---: |
| Apple hardware | 203.91 | 195.42–204.34 | 0.531 | 0.841 |
| Command 16 bins | 153.74 | 150.42–156.19 | 0.865 | 2.371 |
| Command 32 bins | 153.34 | 148.68–156.03 | 0.891 | 2.443 |

The 32-bin indirect samples were 2.516 and 2.370 ms. Retain both. The [earlier profile](../../../../work/ray-query-1217/mac95/profiles187.tsv) had 2.370 and 2.369 ms for that variant versus 2.370 and 2.375 ms with 16 bins. No repeatable speed advantage is evident. In this series Apple delivered 32.6% more frames per second than the faster Command path.

An [eight-bin trial](../../../../work/ray-query-1217/mac95/timings183.tsv) and [deeper variants](../../../../work/ray-query-1217/mac95/timings187.tsv) gave no convincing gain. The three-level tree exceeded the test harness's 6 MiB slot at 4,097 primitives and above. The [failures](../../../../work/ray-query-1217/mac95/m5/log/gates182/results) occurred before submission. With a larger test arena and identical driver binaries [50 of 50 checks passed](../../../../work/ray-query-1217/mac95/m5/log/gates184/results). The deeper 32-bin profile reached 2.367 ms and required another doubling of capacity below the cap. It remains outside the driver. Four [other walkers](../../../../work/ray-query-1217/mac95/timings193.tsv) tested sign-based slab selection, deferred sibling loads, bitfield updates and cached ray projection. All [100 cases passed](../../../../work/ray-query-1217/mac95/m5/log/gates190/results) with identical result hashes on [both](../../../../work/ray-query-1217/mac95/m5/log/cqr191/59/hashes.txt) [replays](../../../../work/ray-query-1217/mac95/m5/log/cqr191/60/hashes.txt). No consistent timing win emerged.

### Full-output lighting

[First series](../../../../work/ray-query-1217/mac95/quality192.tsv) · [Second series](../../../../work/ray-query-1217/mac95/quality196.tsv). These use unmodified playback through both renderers, seven console waits per launch, 67.02 pixels per degree and LDR FLIP over the entire 1280×720 frame. Each Command path has four runs paired with the same four Apple runs. The average Apple repeat was 0.009891. The mean between Apple and Command fell from 0.010397 to 0.009899 with 32 bins. Repeatable locations at 0.10 went from 119 to 111 in one series, then from 134 to 159 in the other.

The stricter four-run comparison counts locations reaching 0.10 in all 16 cross-path comparisons while every within-path pair stays below 0.01. Of 6,451,200 positions there were [90 with 16 bins](../../../../work/ray-query-1217/mac95/persistent198-spread.tsv) and [92 with 32 bins](../../../../work/ray-query-1217/mac95/persistent198-finer.tsv), including one and two at 0.20. The mean and the repeatable differences give mixed evidence. Keep the 32-bin mode experimental.

### Replay coverage and numerical checks

The new [capture tool](vulkan_queries.cpp) accepts `--extract-tree INDEX input.cqr output.cqr`. It selects one complete top-level acceleration structure, its referenced lower levels and all rays that use it. It rewrites tree indices, preserves instance indices, primitive IDs, ordering, material callback flags and hit records, and refuses to overwrite a capture. [Synthetic checks](../../../../work/ray-query-1217/mac95/extract98.log) include two instances of a shared bottom-level tree, callbacks and bad indices.

[Full captures](../../../../work/ray-query-1217/mac95/m5/log/pr194.log) at 210 and [400](../../../../work/ray-query-1217/mac95/m5/log/pr195.log) include queries requiring material callbacks. The standalone Metal reference requires opaque instances. At 210, the [full reference](../../../../work/ray-query-1217/mac95/m5/log/csspreadsnap210/apple.txt) stopped at that check. For the [partial reference](../../../../work/ray-query-1217/mac95/m5/log/pr200.log), tree zero covered 2,921,686 of 3,669,157 rays at 210 and 2,616,415 of 3,354,917 at 400. The other trees were excluded in full. The real game FLIP tests retain their contributions. The compact and expanded inputs passed the shortcut check and the baseline compute replay returned byte-identical results to the selected capture. The initial diagnostic scripts also stopped on a loader path, a real visibility mismatch in a rejected trial, and a reader that requires expanded links. The corrected invocation retains the mismatch statuses and feeds that reader the verified expanded tree.

The initial contact-sign experiments [failed origin-plane cases](../../../../work/ray-query-1217/mac95/m5/log/gates185/results). A more conservative calculation, `consensus`, passed [25 device checks](../../../../work/ray-query-1217/mac95/m5/log/gates188/results) and reduced [early visibility disagreements](../../../../work/ray-query-1217/mac95/changes189.tsv) from 51 to 33, introducing four missed hardware hits. It went from eight to six differences [at 210](../../../../work/ray-query-1217/mac95/m5/log/csspreadsnap210/changes.tsv) and 28 to 18 [at 400](../../../../work/ray-query-1217/mac95/m5/log/csspreadsnap0400/changes.tsv), including five new misses at 400. The first FLIP series had 139 repeatable differences versus 119 with the original. Leave the sign experiments out of the driver.

### Projected triangle depth

[Compare the seven views](../../../../work/ray-query-1217/mac95/lighting206.html) · [Validated game timings](../../../../work/ray-query-1217/mac95/ordered-pr207.tsv) · [Summary](../../../../work/ray-query-1217/mac95/timings207.tsv) · [Per-pass samples](../../../../work/ray-query-1217/mac95/profiles207.tsv) · [Tested binaries](../../../../work/ray-query-1217/mac95/binaries98.sha256)

The [walker](walker.cpp) can weight the three projected depths by their edge functions before normalizing. Set `COMMAND_QUERY_PROJECTED_DEPTH=ON` when generating the traversal headers for the paired-leaf configuration. Constant-depth triangles retain the old result. Both estimates must be strictly inside the current ray interval to use the alternative. There is no scene identifier, distance bias, sample reduction or material exception. The option defaults off. [Reconfiguring it at the prepared-header consumption stage fails](../../../../work/ray-query-1217/mac95/reject99.log). The rebuilt library and shader matched the ones tested as `areaavg`. All four host configurations passed 95 tests each, including [the new variant](../../../../work/ray-query-1217/mac95/dotfull.last99.tests). All four distance experiments passed [25 GPU checks each](../../../../work/ray-query-1217/mac95/m5/log/gates201/results).

The [59](../../../../work/ray-query-1217/mac95/m5/log/cqr202/59/metrics.tsv), [60](../../../../work/ray-query-1217/mac95/m5/log/cqr202/60/metrics.tsv), [210](../../../../work/ray-query-1217/mac95/m5/log/csspreadsnap210/depth.tsv) and [400](../../../../work/ray-query-1217/mac95/m5/log/csspreadsnap0400/depth.tsv) replays cover 12,241,864 rays using the whole-tree restriction above for the last two. For the first two, compare against the [initial](../../../../work/ray-query-1217/mac95/m5/log/cqr161/59/metrics.tsv) [axial results](../../../../work/ray-query-1217/mac95/m5/log/cqr161/60/metrics.tsv) on the same inputs. Weights for average absolute hit-distance error use the 5,108,694 common closest hits.

| Distance method | Exact distance matches | Mean absolute error | Shadow disagreements at zero | Closest ID disagreements |
| --- | ---: | ---: | ---: | ---: |
| Original | 2,598,022 | 0.0000107723 | 87 | 0 |
| Nested multiply-add trial | 3,290,158 | 0.0000078990 | 87 | 0 |
| Projected depth | 3,236,233 | 0.0000081232 | 87 | 0 |

Projected depth reduced the average distance error by 24.6%. [Record comparisons](../../../../work/ray-query-1217/mac95/depth98.tsv) show that only interior hit distances changed on these inputs. This does not resolve the remaining shadow disagreements. The nested multiply-add variant had a lower numerical error but worse full-frame FLIP in the first series.

| M5 Max path | Median FPS | FPS range | Direct ms | First indirect ms | Mean FLIP vs Apple | Repeat FLIP |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Apple hardware | 204.01 | 203.55–205.14 | 0.531 | 0.842 | — | 0.009294 |
| Command original | 155.23 | 152.64–155.69 | 0.877 | 2.406 | 0.010018 | 0.009198 |
| Command projected depth | 155.08 | 154.28–155.57 | 0.858 | 2.394 | 0.009945 | 0.008922 |

[Four uncapped launches and two profiles per path](../../../../work/ray-query-1217/mac95/m5/log/pr207.log) used the settings above. The projected-depth library ran both the Apple pass-through and projected paths. The first indirect pass still took about 2.85 times as long as Apple's. The [earlier profile](../../../../work/ray-query-1217/mac95/timings205.tsv) had 2.374 ms for the original and 2.393 ms for projected depth. The difference reversed direction. Neither timing series supports promoting a faster walker.

Full-output FLIP on 28 matched pairs per Command variant improved from 0.010224 to 0.009616 in the [first series](../../../../work/ray-query-1217/mac95/quality203.tsv) and regressed from 0.009811 to 0.010275 in the [second](../../../../work/ray-query-1217/mac95/quality206.tsv). Both [original](../../../../work/ray-query-1217/mac95/persistent206-spread.tsv) and [projected](../../../../work/ray-query-1217/mac95/persistent206-areaavg.tsv) had 65 persistent positions at 0.10, 63 of them in common. Two in each reached 0.20. The largest cluster was near the top of the image at wait 60. Counts use all four runs of each renderer. Different sets of Apple captures make counts from separate experiments unsuitable for ranking. Keep the original as the performance baseline. Equal lighting remains unproven.

The [pixel diagnostic](../../../../work/ray-query-1217/mac95/localize206.cpp) reads the original PNGs at those locations and compares the full ranges of (R + 2G + B) / 4 in 8-bit display values. Each of the [original](../../../../work/ray-query-1217/mac95/localize206-spread.tsv) and [projected](../../../../work/ray-query-1217/mac95/localize206-areaavg.tsv) sets contained 31 brighter positions, 10 darker positions and 24 with overlapping ranges. At wait 60, (336, 2) stayed at 52 for Command and 24.5 for Apple. At wait 300, (50, 373) stayed at 5.25 for Command and 24.5 for Apple. A uniform exposure correction would push one farther from the reference. At wait 210, (969, 650) scored above 0.20 FLIP despite a matching intensity of 16.5. FLIP responds to colour and neighbouring features. Treat these as localization aids rather than a count of erroneous rays.

## Earlier paired leaf shortcuts

[FLIP viewer](../../../../work/ray-query-1217/mac95/spread-flip.html) · [Alternating game timings](../../../../work/ray-query-1217/mac95/ordered-pr174.tsv) · [Timing summary](../../../../work/ray-query-1217/mac95/timings174.tsv) · [Build comparison](../../../../work/ray-query-1217/mac95/timings171.tsv)

The current opt-in build is `spread`. In the final four-slot groups of a sorted bottom-level tree, two primitive indices can land together beside two padding slots. The [builder](spatial.cpp) swaps the middle indices to keep the primitive order and place one in each half. The existing singleton shortcuts then bypass the two intermediate boxes. This uses the same layout and traversal shader. It only affects ordered builds with `COMMAND_QUERY_SINGLETON_LEAVES=ON` and wide boxes. The M5 configuration also sets `COMMAND_QUERY_MSB_STACK=ON`, `COMMAND_QUERY_SAH_LEVELS=2` and `COMMAND_QUERY_OPEN_AXIAL_ORIGIN=ON`. The default build retains its previous hash.

The unmodified game ran the same 631-frame demo through the Command layer and Mesa KosmicKrisp with 960×540 internal, 1280×720 output, one indirect bounce, caustics enabled, dynamic resolution and VSync disabled. The [series](../../../../work/ray-query-1217/mac95/pr174.command) interleaves four uninstrumented timings per path under an exclusive turn. The Apple and new Command paths load the same binary. A switch forwards the game's Vulkan queries to hardware or runs them through Command compute.

| Path | Median FPS | Direct pass ms | First indirect pass ms |
| --- | ---: | ---: | ---: |
| Apple hardware | 204.57 | 0.531 | 0.840 |
| Previous Command | 151.49 | — | — |
| Command with paired leaves | 152.84 | 0.874 | 2.393 |

The median improved 0.89% within the session, less than the observed spread of the runs. Apple was 33.85% faster. [Pass measurements](../../../../work/ray-query-1217/mac95/profiles174.tsv) include shading, with two separate launches of 575 observations each per reported path. A separate [builder profile](../../../../work/ray-query-1217/mac95/profiles171.tsv) compared only Command variants. The first indirect pass fell from 2.38885 to 2.37044 ms, a 0.77% reduction. Rearranging three leaves as well produced 2.37285 ms. [Two walker alternatives](../../../../work/ray-query-1217/mac95/timings168.tsv) both cost more. Three [additional partition methods](../../../../work/ray-query-1217/mac95/timings177.tsv) penalized child overlaps by area or volume. All passed the [geometry tests](../../../../work/ray-query-1217/mac95/m5/log/gates176/results), but the indirect pass rose from 2.380 ms to between 2.449 and 2.609 ms. Keep the existing walker and split cost.

### Geometry and image checks

Both builder variants passed all [25 physical query cases](../../../../work/ray-query-1217/mac95/m5/log/gates169/results) each. Two new [captures](../../../../work/ray-query-1217/mac95/m5/log/pr172.log) had 27,860 shortcuts each. Restoring every omitted box and replaying the same inputs produced byte-identical results for all 6,703,761 queries. Run `vulkan-queries --verify-expanded scene.cqr expanded.cqr` to verify the restored links and all other bytes, then `--verify-exact scene.cqr scene.bin` for the original hits. [Checks](../../../../work/ray-query-1217/mac95/m5/log/check175.txt) · [Unchanged control rejected](../../../../work/ray-query-1217/mac95/m5/log/reject175.txt). The Apple comparison still disagreed on 27 and 24 zero-distance shadow queries, with no closest-hit ID differences.

[Four independent image sequences](../../../../work/ray-query-1217/mac95/ordered-pr173.tsv) cover seven waits. Full-frame LDR FLIP at 67.02 pixels per degree averaged 0.010569 across paths, 0.010315 within Apple and 0.009172 within Command. [113 positions](../../../../work/ray-query-1217/mac95/spread-flip/coverage.tsv) in 6,451,200 reached 0.10 in both cross-path pairs with both self-repeats below 0.01. Two reached 0.20. The earlier bright point at wait 60 scored 0.00556 in each pair.

| Fixed Apple references | Previous Command mean / count at 0.10 | Paired leaves mean / count at 0.10 |
| --- | ---: | ---: |
| [Earlier captures](../../../../work/ray-query-1217/mac95/quality-axisbits-same-spread.tsv) | 0.010105 / 132 | 0.009811 / 106 |
| [Fresh captures](../../../../work/ray-query-1217/mac95/quality-spread-same-axisbits.tsv) | 0.009892 / 136 | 0.010569 / 113 |

Repeatable differences decreased in both comparisons. The mean error moved in opposite directions. Neither visual parity nor a causal lighting improvement is established.

[Two candidate treatments of oblique origins](../../../../work/ray-query-1217/mac95/m5/log/gates167/results) were excluded. The first, `project`, brought the total visibility differences from 51 to 44 in [one replay](../../../../work/ray-query-1217/mac95/m5/log/cqr166/59/metrics.tsv) and [the next](../../../../work/ray-query-1217/mac95/m5/log/cqr166/60/metrics.tsv) combined, including 15 newly missed positive hardware hits. It produced [139 repeatable differences](../../../../work/ray-query-1217/mac95/quality-axisbits-same-project.tsv) with fixed Apple images versus 132 previously. The second, `dual`, failed all five origin-plane cases. Both remain outside the driver.

### Rechecking the remaining lighting differences

Three alternatives checked the sign of the projected intersection depth again for an origin on the triangle plane. `cyclic` evaluates from each vertex, `residual` also uses the area-weighted numerator, and `concur` swaps the order of two fused operations. All passed [25 device tests each](../../../../work/ray-query-1217/mac95/m5/log/gates179/results). The [two](../../../../work/ray-query-1217/mac95/m5/log/cqr178/59/metrics.tsv) [replays](../../../../work/ray-query-1217/mac95/m5/log/cqr178/60/metrics.tsv) over the earlier fixed inputs gave 48, 36 and 41 visibility differences respectively, down from [27](../../../../work/ray-query-1217/mac95/m5/log/cqr161/59/metrics.tsv) plus [24](../../../../work/ray-query-1217/mac95/m5/log/cqr161/60/metrics.tsv). But `residual` and `concur` introduced five and eight differences respectively at nonzero distances. The sign of a rounding error is an unreliable basis for removing a contact.

| Candidate | Mean LDR FLIP | Repeatable ≥0.10 | Repeatable ≥0.20 | Indirect ms |
| --- | ---: | ---: | ---: | ---: |
| Paired leaves | 0.010106 | 140 | 14 | 2.3723 |
| Cyclic | 0.010102 | 149 | 2 | 2.3829 |
| Residual | 0.010194 | 184 | 15 | 2.3770 |

[Same two new Apple sequences for every row](../../../../work/ray-query-1217/mac95/quality180.tsv) · [Isolated pass profiles](../../../../work/ray-query-1217/mac95/profiles181.tsv). Neither variant improved both playback differences and traversal cost. All three remain experiments outside the driver.

To locate persistent differences, [flip-score](flip_score.cpp) now accepts `1280 720 --persistent-png A1 C1 A2 C2 ...`. It compares every A to every C and every pair of runs within each renderer. The [first](../../../../work/ray-query-1217/mac95/spread-flip/score.tsv) and [second](../../../../work/ray-query-1217/mac95/spread-180/score.tsv) series combined give four runs per path. Across the seven views, [87 locations](../../../../work/ray-query-1217/mac95/persistent97.tsv) had FLIP at least 0.10 in all 16 cross-path comparisons and below 0.01 in all 12 within-path comparisons. The two above 0.20 are (336, 2) at wait 60 and (969, 650) at wait 210, measured from the upper left. This is a stricter repeatability test than either series alone. It excludes unstable regions and cannot establish perceptual equivalence or assign cause to a specific ray. [Input and ordering checks](../../../../work/ray-query-1217/mac95/repeat97.log) passed.

The [default](../../../../work/ray-query-1217/mac95/default96.final98.tests) and [optimized](../../../../work/ray-query-1217/mac95/optaxial.final98.tests) host configurations each passed 95 tests. The [shader validation list](../../../../work/ray-query-1217/mac95/checked97.sha256) contains 39 normal and 39 instrumented outputs. [Source hashes](../../../../work/ray-query-1217/mac95/current97.sha256) identify the retained implementation.

## Previous M5 build

[Rebuilt library](../../../../work/ray-query-1217/mac95/latest.sha256) · [FLIP viewer](../../../../work/ray-query-1217/mac95/axisbits-flip.html) · [Playback runs](../../../../work/ray-query-1217/mac95/ordered-pr164.tsv) · [Pass profile](../../../../work/ray-query-1217/mac95/profiles163.tsv)

The previous opt-in version, `axisbits`, combines the three projected vertex depths with integer OR, removes the sign bit and evaluates the zero-depth condition alongside the ray interval. No additional branch is needed. It returned the same binary hit records as the initial `axial` experiment at [wait 59](../../../../work/ray-query-1217/mac95/m5/log/cqr161/59/metrics.tsv) and [wait 60](../../../../work/ray-query-1217/mac95/m5/log/cqr161/60/metrics.tsv). All three optimization candidates passed all 25 [device cases](../../../../work/ray-query-1217/mac95/m5/log/gates162/results). Use `COMMAND_QUERY_OPEN_AXIAL_ORIGIN=ON` with the M5 high-bit stack, singleton leaves and two SAH levels to reproduce this version. The new `AXIAL_ORIGIN` query is also included in the optional CPU Vulkan probe suite when that option is enabled. The 94 host tests and physical M5 tests were run separately.

The [eight profile runs](../../../../work/ray-query-1217/mac95/ordered-pr163.tsv) alternated order. The first indirect pass measured 2.3901 and 2.3888 ms on `axisbits`. The initial `axial` version measured 2.8356 and 2.4189 ms. The first control was unusually slow. The other two variants averaged 2.3942 and 2.4067 ms, so the separation between the fastest two is small. A pass includes shading and traversal.

The [fresh mixed FLIP mean](../../../../work/ray-query-1217/mac95/quality-axisbits.tsv) was 0.010105, with Apple repeats at 0.010031 and Command repeats at 0.008975. The [previous bright point](../../../../work/ray-query-1217/mac95/axisbits-flip/spot.tsv) scored 0.00557 and 0.01106. There were still [132 repeatable locations](../../../../work/ray-query-1217/mac95/axisbits-flip/coverage.tsv) at 0.10 and seven at 0.20. Five of the latter were at wait 120. Similar global means do not establish visual equivalence.
On the [same two Apple reference sequences](../../../../work/ray-query-1217/mac95/quality-latest.tsv), changing only the Command captures reduced mean FLIP from 0.010495 to 0.009563 and repeatable positions from 165 to 149 at 0.10 and from 17 to 11 at 0.20. This is a separate comparison from the four fresh launches.

The final [exclusive timing series](../../../../work/ray-query-1217/mac95/ordered-pr165.tsv) measured **155.19 FPS for Command versus 205.34 for Apple hardware**. Both used the same verified library for [all eight runs](../../../../work/ray-query-1217/mac95/timings165.tsv), alternating the order within pairs at 960×540 internal and 1280×720 output, with one indirect bounce and caustics. Apple was 32.31% faster. The earlier results below are retained to separate the traversal speedup from the change in lighting.


## Inclusive traversal results

Apple's hardware path is faster. Quake II RTX 1.8.1 supplies the lighting and sampling code on both paths. The comparison changes how the driver builds acceleration structures and answers ray queries. The same game executable, shader assets, Vulkan loader, Command layer and private Mesa KosmicKrisp ICD run on both sides. The layer forwards queries to Apple or lowers them to GPU compute. The Apple and optimized Command paths used the same [library hash](../../../../work/ray-query-1217/mac95/ordered-pr152.tsv).

| Path | FPS in run order | Median FPS | Direct ms | First indirect ms |
| --- | --- | ---: | ---: | ---: |
| Apple | 203.88, 170.54, 201.28, 204.67 | 202.58 | 0.531 | 0.841 |
| Previous Command | 153.30, 155.15 | 154.23 | 0.866 | 2.421 |
| Optimized Command | 155.50, 155.07, 155.04, 154.69 | 155.06 | 0.861 | 2.390 |

The [timedemo](../../../../work/ray-query-1217/mac95/pr152.command) played 631 frames at 960×540 internally and 1280×720 output, with one indirect bounce and caustics enabled. VSync and dynamic resolution were off. The [summary](../../../../work/ray-query-1217/mac95/timings.tsv) includes every timing, including Apple's slowest run. The extra variants in this series were exploratory. Pass timings use two separate launches per path and 575 samples per launch, including shading. Exclusive GPU scheduling applies to timing and profiling. Image capture, counter probes and query replay used separate turns.

The indirect pass fell 1.24% in the same session. The 0.54% change in median FPS is small relative to the spread of the two control runs. Do not attribute differences between sessions to this code. Moving the centroid toward a box corner, saving an extra sibling link and replacing all masked comparisons with integer arithmetic were slower on the indirect pass or in frame timings. [Centroid comparison](../../../../work/ray-query-1217/mac95/ordered-pr149.tsv) · [Sibling comparison](../../../../work/ray-query-1217/mac95/ordered-pr150.tsv)

## Inclusive traversal quality

Apple and Command each supplied two independent [image sequences](../../../../work/ray-query-1217/mac95/ordered-pr151.tsv). The [full-frame LDR FLIP measurements](../../../../work/ray-query-1217/mac95/flat-flip/score.tsv) use 67.02 pixels per degree. The 14 cross-path pairs average 0.010495. Apple repeats average 0.008589 and Command repeats 0.008782. The noisy frame at wait 210 is included. Across 6,451,200 positions in seven frames, [165 locations](../../../../work/ray-query-1217/mac95/flat-flip/coverage.tsv) score at least 0.10 in both mixed pairs while remaining below 0.01 on both controls. Seventeen reach 0.20. The [bright point](../../../../work/ray-query-1217/mac95/flat-flip/spot.tsv) at wait 60 remains near 0.274 in both pairs. These data do not establish visual parity.

## Traversal and lighting diagnosis

The [walker](walker.cpp) combines the two available box-hit booleans as bits. It keeps left-first ties and sets the high bit of the deferred subtree stack only when both children intersect. This is limited to the existing `COMMAND_QUERY_MSB_STACK` option. The faster version does not change ray limits, candidate ordering, geometry, sample count or shader inputs.

The [replay tool](vulkan_queries.cpp) now accepts `vulkan-queries --verify-exact scene.cqr output.bin`. Use it to check changes that should preserve all recorded hits. It compares result kind, instance, geometry, primitive, distance and both barycentric coordinates, including for terminate-on-first queries. It rejects any query requiring an unavailable shader decision. The previous visibility and closest-ID checks remain available. An [offline negative check](../../../../work/ray-query-1217/mac95/strict-probe/different.log) shows that one changed bit in hit distance is detected even when visibility and all IDs agree.

| Capture | Queries | Changed from previous Command | Closest ID differences vs Apple | Visibility differences vs Apple |
| --- | ---: | ---: | ---: | ---: |
| [59](../../../../work/ray-query-1217/mac95/m5/log/cqr154/59/metrics.tsv) | 3,352,634 | 0 | 0 | 83 |
| [60](../../../../work/ray-query-1217/mac95/m5/log/cqr154/60/metrics.tsv) | 3,351,129 | 0 | 0 | 69 |

These are same-input replays, separate from playback. All 152 visibility differences against the captured hardware references concern an intersection at zero distance with a zero lower bound. This accounts for the replay mismatches. It does not establish the cause of every different pixel. The [Vulkan traversal specification](https://docs.vulkan.org/spec/latest/chapters/raytraversal.html) discusses floating-point ambiguity on rays launched from a surface. Keep real origin-plane hits. Strict rejection of zero previously broke that probe. A second candidate, `moment`, changes the order of multiply-adds for interior hit distance. It improves many distance matches but worsens barycentric agreement and leaves all 152 visibility disagreements. In [independent image sequences](../../../../work/ray-query-1217/mac95/quality.tsv), its mean FLIP dropped to 0.009415 but the number of persistent differences at 0.10 rose from 165 to 299. The 0.20 count rose from 17 to 43. This variant was rejected.

## Verification

Use the [previous build configuration](mac-sah.md) with two surface area heuristic levels, singleton shortcuts and the high-bit stack. The [rebuilt library](../../../../work/ray-query-1217/mac95/release.sha256) is identical to the timed version. The [default build](../../../../work/ray-query-1217/mac95/default95.tests) and the [local suite](../../../../work/ray-query-1217/mac95/release95.tests) passed all 94 tests. [Physical probes](../../../../work/ray-query-1217/mac95/m5/log/gates153/results) passed all 20 mask, grazing, origin-plane and shared-edge cases per candidate at 257, 4095, 4096, 4097 and 8192 primitives. The [strict replay at 59](../../../../work/ray-query-1217/mac95/m5/log/cqr154/59/strict.log) and [at 60](../../../../work/ray-query-1217/mac95/m5/log/cqr154/60/strict.log) used independently compiled kernels generated by each corresponding translator. These results apply to the private M5 setup only.

## Exact starts on a plane

A [separate hardware capture](../../../../work/ray-query-1217/mac94/m5/log/cssnapshot60/apple.txt) contains 171 zero-distance hits from the compute path. A [geometry check](../../../../work/ray-query-1217/mac95/plane.cpp) found 74 cases where all three vertex depths were zero in the coordinate system of the projected ray. [Apple missed 43 and found a different hit in 31](../../../../work/ray-query-1217/mac95/plane.tsv). It kept the same triangle in 31 of 94 oblique cases. A [double-precision diagnostic](../../../../work/ray-query-1217/mac95/depth_study.log) reduced the 69 disagreements to 26 on this capture when it continued past the first group of hits.

The opt-in `COMMAND_QUERY_OPEN_AXIAL_ORIGIN=ON` [walker](walker.cpp) continues traversal if each original triangle vertex lies at zero depth along the dominant object-space ray axis. This implements an open boundary for that case. It leaves positive distances, oblique projections and AABBs alone. There is no distance bias, game identifier or material test. It can skip a genuine surface hit. Leave it off for the normal inclusive interval. Choose it when generating the headers, alongside the M5 options above. The [earlier Apple probe](../../../../work/ray-query-1217/mac94/m5/log/boundary/apple-upright.log) also returned misses for exact perpendicular starts. This is a compatibility experiment for those observed results.

| Same-input M5 replay | Original visibility differences | Open axial origin | Closest ID changes vs Apple |
| --- | ---: | ---: | ---: |
| [Wait 59](../../../../work/ray-query-1217/mac95/m5/log/cqr156/59/metrics.tsv) | 83 | 27 | 0 |
| [Wait 60](../../../../work/ray-query-1217/mac95/m5/log/cqr156/60/metrics.tsv) | 69 | 24 | 0 |

The new replay differs from the captured Command answers on 167 rays. Of these, 101 previously returned an immediate hit and now miss. The remaining 66 terminate-on-first rays found another blocker. All 51 remaining visibility differences against hardware occur at zero. The [existing probes](../../../../work/ray-query-1217/mac95/m5/log/gates157/results) passed 20/20. The new [AXIAL_ORIGIN probe](mask_probe.cpp) expects two positive-distance hits and six misses. It [passed](../../../../work/ray-query-1217/mac95/m5/log/gates159/results) at all five scene sizes. The [opt-in build](../../../../work/ray-query-1217/mac95/optaxial.tests), [standard build](../../../../work/ray-query-1217/mac95/default96.tests) and [high-bit stack](../../../../work/ray-query-1217/mac95/final95.tests) each passed 94 host tests. The latter two reproduced their prior library hashes.

### Initial open-origin playback quality

The [comparison](../../../../work/ray-query-1217/mac95/axial-flip.html) uses two new seven-image sequences from each renderer and the same settings. The [per-run validator](../../../../work/ray-query-1217/mac95/ordered-pr158.tsv) checked game and library identity, selected backend, render settings, frame counts and query work. The [order log](../../../../work/ray-query-1217/mac95/m5/log/pr158.log) contains the four start lines transcribed from the SSH output. They match the timestamps on the captured argument files.

The [measurements](../../../../work/ray-query-1217/mac95/quality-axial.tsv) show a mean cross-path FLIP of 0.009454. The Apple and Command control means are 0.008326 and 0.008677. The bright point fell from 0.274 to 0.00556 in both pairs. The [repeatable differences](../../../../work/ray-query-1217/mac95/axial-flip/coverage.tsv) fell from 165 to 133 at 0.10 and from 17 to 12 at 0.20. Wait 210 worsened from 20 to 43 positions at 0.10. This improves a specific lighting discrepancy and still falls short of demonstrated parity.

To control for different noise in the Apple captures, a [cross-check](../../../../work/ray-query-1217/mac95/quality-control.tsv) held each Apple pair fixed while switching the Command version. The count at 0.10 fell from 165 to 140 on the first reference and from 156 to 133 on the second. The bright point stayed below 0.0056 with either reference. The absolute averages vary with the reference, so the size of the improvement is uncertain.

### Isolated timing after the lighting change

The [new 631-frame timing series](../../../../work/ray-query-1217/mac95/ordered-pr160.tsv) repeated the same 960×540 internal settings. [Pass timing](../../../../work/ray-query-1217/mac95/profiles160.tsv) used two separate runs per path. All timings include the complete game workload. The GPU profile excludes warmup and measures the passes separately.

| Path | Whole-game median FPS | First indirect pass in ms |
| --- | ---: | ---: |
| Apple hardware, four runs | 204.80 | 0.841 |
| Command inclusive, two runs | 155.17 | 2.391 |
| Command open axial origin, four runs | 152.94 | 2.418 |

[Individual results](../../../../work/ray-query-1217/mac95/timings160.tsv) include every run. The open-origin result is 1.43% below the inclusive Command median. Apple remains 33.91% faster than the open-origin candidate. These settings do not demonstrate a performance win over hardware traversal.
