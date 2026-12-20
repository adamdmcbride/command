# Partially bound sampled resources

A uniform index can be known at compile time even if a shader does not
execute the instruction. For a partially bound array the unused entry
can be absent. Make V3D 7.1 use its existing descriptor-memory lookup for
combined image samplers and uniform texel buffers in this case.
This follows the [Vulkan binding rule](https://docs.vulkan.org/refpages/latest/refpages/source/VkDescriptorBindingFlagBits.html).
Separate images, standalone samplers and immutable conversion paths
are outside this regression.

Use ../../vk/runtime.cpp and its normal headers. Compile ../../vk/sampled.comp
for Vulkan 1.3 with each of TEXEL, COMPONENT and HIGH set to 0 or 1.
Name the outputs sampleTCH.spv using the three digits in that order.
The eight shaders select a combined integer sampler or uniform texel
buffer, result component x or y, and constant array slot 0 or 2.
The push constant controls whether the access occurs.

Follow [the storage protocol](../../followup/vknext/README.md) with
sample-before and sample-after, replacing the partial patch with
sampled.patch. Use the original observe.patch for the diagnostic
builds only. Run the same Rust reader with RESULT_DIR sample.
The texture map should use one slot for ordinary bindings and none
for the two update-after-bind variants. Partial alone should change
from one entry to zero. Check that each revised partial program matches
the update-after-bind program and all 24 controls retain their code.

This checks instruction generation and the texture map. Only a physical
test can verify actual descriptor reads here. The critical next case is
to leave the referenced slot empty when the push constant prevents access,
then bind it and check a real result when access is enabled.
