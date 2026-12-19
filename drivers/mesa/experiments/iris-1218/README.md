# Iris 5100 ray-query experiments, December 18

These are the source differences from Claude’s RT-PATH work under
`work/ray-query-1218/claude`. Keep them separate from the shipped driver and
the default compute layer. No build or installer consumes this directory.

* `fetch/` compares node fetches and layouts. `replay/` contains the query shader.
* `hasvk/` holds four independent driver trials. They have different starting
  points and are **not a patch series**. Keep them out of the Mesa package.
* `traversal.patch` adds a quantized quad sidecar and measurement modes.
  Stub and lean modes intentionally skip work.
* `spirv-raise.patch` is an experimental shader conversion. Its effect on actual
  game shaders remains unverified.
* `pacing.patch` records a thermal experiment. Do not deploy it or change the
  stock thermal limits based on the host tests.

## Reproduce the source snapshot

From the OS repo root, use a fresh temporary directory outside any checkout.
The three patches are disjoint. Together they reproduce all twelve changed or
added files in the original `src/`. No binary or SDK is needed for this check.

```sh
base=$(mktemp -d)
lab=$PWD/components/mesa/experiments/iris-1218
git archive af0c71d:components/mesa/ray-query | tar -x -C "$base"
(cd "$base" && git apply "$lab/traversal.patch" "$lab/spirv-raise.patch" "$lab/pacing.patch")
```

December 19 on M3 Max, the reconstructed tree matched the working copy
recursively. The quad option alone fails shader compilation on an undeclared
`sibling`. The original combination below built the compute layer and passed
all seven host tests. Use these options in addition to the compute build's
normal SDK and tool paths.

```text
-DCOMMAND_QUERY_QUAD=ON -DCOMMAND_QUERY_MASKED_STEP=ON -DCOMMAND_QUERY_MSB_STACK=ON
-DCOMMAND_QUERY_SINGLETON_LEAVES=ON -DCOMMAND_QUERY_SAH_LEVELS=1 -DCOMMAND_QUERY_TEMPORAL=ON
```

Clang checked the fetch harness. glslang and spirv-val checked ten Vulkan 1.2
variants across the four standalone shaders. This covers compilation and host
tests only. HasVK, device traversal correctness, performance and thermal
behavior still need separate evidence.
