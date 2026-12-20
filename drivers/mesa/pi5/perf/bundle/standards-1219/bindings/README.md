# Pi 5 development comparison

Private source only. Keep the installed stack and selected series unchanged.
Use [the preceding export](../extended/README.md) and build
[assemble.rs](../assemble.rs) with Rust 2021. Run it with a local Mesa
repository containing 5040b58efe, the preceding full patch, the
components/mesa/pi5 directory and a fresh output path. The input digest
selects [three changes](series.sha256). Diagnostic files are separate.

| Identity | Value |
| --- | --- |
| Input SHA-256 | `95da6a7968eb3644fe5f1ce698d5ab3128652a20c11b5ee96c45d79770199a12` |
| Input tree | `ff89281e4f5bb5e347062c7b236b433aea6b5869` |
| Result tree | `4857725c8b24f67ffee4fc50cf92beeae64252f2` |
| Export SHA-256 | `6bbe808eeb97f7645cbb6f501d019969dadcfcbfe4ff65cab6882350c04f9d95` |
| Original Mesa tree after reversal | `966a7e2b2749fb526dcb15ecf857e0d697ad181e` |

The M5 assembler reproduced four exports from their respective inputs
and rejected an unknown baseline and modified patches. A pre-existing
blank line at EOF in the full export still triggers a Git whitespace
warning. All three new patches applied with strict whitespace checks.

## Targeted tests

* [OpenGL](glselect/README.md) added 108 draw-wide signed stencil
  selections. Two software runs matched 92,416 pixels each.
* [Vulkan](vksplit/README.md) compared 64 compiler outputs for independently
  bound images and samplers. The sampler change affected 16 programs.
  The image change dropped needed allocations in eight mock submissions
  and is excluded. Keep the remaining bindless image work off hardware.
* [OpenCL](clevent/README.md) returned a failed event at both timings for
  each of three nonblocking commands. The combined build repeated the six
  cases and seven callback checks three times. Five finish errors, the
  missing-fence control and all nine packet captures retained their results.

These are private Linux ARM64 comparisons on M5 with no DRM device.
Rusticl used upstream libclc and warned about the missing patched Mesa
variant. There was no successful hardware fence, pixel or compute readback
on a Pi. DeviceLost recovery remains unverified. All board access stays
with the coordinator and operator 02. Defer full conformance until a
stable complete candidate is available.

## Binary comparison

The first experimental V3DV hash check stopped. The isolated image and
sampler build gave 3529fc5c, while the combined build gave 5c9cef60.
The stencil evaluator is part of the shared Broadcom compiler. Removing
just the signed stencil patch restored the first binary and reapplying it
restored the second. Both produced identical programs in the 64 cases.
The later handle check disqualified that image experiment independently.
The retained series starts from the same prior export, applies the sampler
patch without the image change, then applies the GL and CL patches.
Neither observer nor the excluded change is in series.sha256.

| Final ARM64 library | SHA-256 |
| --- | --- |
| Gallium | `ce8af507aa366d2a47a2ab271961204d3b7eb33e8b8b7be9a6f03ac183b1fda2` |
| V3DV | `ccb3e17bfc1495b1f03d1b0229f84df8a1b39db946fcc849c9cc02b4efabaeff` |
| Rusticl | `a75e99280ecaf85570fa33343b17300cc77c1940539546666c8bb88bfdae5768` |
