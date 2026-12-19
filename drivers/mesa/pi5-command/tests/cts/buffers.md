## Descriptor arrays

The 57 [focused cases](buffers.txt) include all 49 earlier regressions, all
seven failures from the second attempt at group zero, and the case interrupted
at ordinal 20,458. Use the same Default executable, assets, loader and
private virtual displays as the 49-case run. The first seven added cases
had completed failure reports. The eighth had no result. Keep incomplete
attempts separate when comparing drivers.

Apply [0006](../../patches/0006-v3dv-buffer-ranges.patch) after 0003–0005.
The Vulkan compiler was allocating new descriptor map entries on every
dynamic reference and tracking at most 32 dynamic definitions. Reserve one
range for each ordinary buffer binding in each stage and descriptor class.
Allocate one slot per inline block even though its size is in bytes.
Recognize references to the same array through constant and dynamic indices.
Propagate errors for reservations that cannot fit.

On ARM64, test with a 256-byte inline block and both uniform and storage
buffers. The compiler checks used these array sizes and reference counts
per array. A constant first access reads the last element before indexing
both arrays in alternation with the value of the preceding load.

| Uniform | Storage | Dynamic references | Constant first | Expected slots including four reserved UBO slots |
| --- | --- | --- | --- | --- |
| 3 | 2 | 8 | Yes | 7 and 2 |
| 12 | 8 | 40 | Yes | 16 and 8 |
| 16 | 8 | 65 | No | 20 and 8 |
| 1 | 1 | 65 | Yes | 5 and 1 |
| 4 | 5 | 90 | No | 8 and 5 |

The previous compiler failed four patterns. The single-element control
passed. All five corrected cases passed twice with no invalid slot,
unresolved dynamic access or malformed map. The check targets the tested
shaders. Deeply nested selections and arbitrary pointer graphs remain
outside this evidence.

### Pi 5 comparison

The private driver `49d6f36e` replaced `f9e9bb30` with the same Expat
provider, loader `a77b2e6d`, and Default CTS `4295afff`. V3D 7.1.10.2
passed all 57 tests, including the eight added cases and all four display
backends in the original regression set. There were zero warnings, waivers,
unsupported results or missing cases. The test process emitted no stderr.
The verified fan command stayed at maximum through 137 dependency and
195 live samples. The independent post-test checks passed.

This comparison checks selected cases in a separate process. The
interrupted full run needs a fresh start with the corrected driver.
