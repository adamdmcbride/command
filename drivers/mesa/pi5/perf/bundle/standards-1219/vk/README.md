# V3DV runtime descriptor arrays

A storage image or texel buffer declared with an unsized array can reach
expand_dynamic_deref_src with a zero GLSL length. Expanding zero branches
removes stores and replaces reads with undefined values. For ordinary
bindings the layout supplies the missing count. A static length takes
precedence. Bindless indexing skips expansion as before. If there is
still no length, leave the instruction in place.

## Regression

Use the vkt-api.h declarations from the binary-tess regression under
vk14/regressions. Build runtime.cpp with C++17, Mesa's include directory
and -ldl. Build eight variants of runtime.comp with glslangValidator -V
--target-env vulkan1.3. For each binary triple ABC, use -DTEXEL=A
-DREAD_OP=B -DSIZED=C and write spv/ABC.spv. Verify the V3D no-device
shim is the sole preload, VKT_GPU is absent and shader caching is disabled.
The executable loads the private Vulkan library directly.

Run runtime /absolute/icd.so spv control before applying runtime.patch
and in fixed mode after applying it. Use separate output files per run.
Each run creates 16 compute pipelines without a queue submission and
reads the QPU executable representation. Compare the four ordinary
runtime-sized programs with the corresponding size-three controls.
Four further pairs use update-after-bind. The descriptor type, image
coordinate, push constant and read/write direction stay matched.

Save stderr as original.qpu, corrected.qpu, revert.qpu, check.qpu and
all.qpu for the control, patched, reversed, repeated and integrated
driver respectively. Compile compare.rs with rustc --edition=2021 and
pass that directory. It compares full shader text, including all eight
constant-size controls and the four update-after-bind pairs. Compile
again with --test to run the corruption cases.

The test measures compiler output. It does not execute shader memory
accesses or establish how many physical descriptor tests are fixed.
