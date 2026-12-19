# Mesa V3DV cache-blob validation (default driver + one fix)

Base: Valve tree 4e819fca (Mesa 27.0.0-devel), the same source as /opt/command-os/mesa27.
`patches/0001` is the pipeline-cache blob validation from vk14 (fixes the double free in
`v3dv_pipeline_shared_data_create_from_blob`). Build with `build.sh` (prefix
/opt/command-os/mesa27-cachefix, Vulkan only), install side by side with `deploy-to-pi.sh`.
Select per run with a wrapper that sets VK_DRIVER_FILES/VK_ICD_FILENAMES:
`command-os-graphics` env.sh overrides those variables, so exporting them before it has no effect.
Pipeline-cache UUID derives from the driver build-id, so a cache written by mesa27 is rejected
by this build at the header; to exercise the fix, re-badge the blob (uuid, hash) as the new build.

Driver selection: env.sh's supported switch COMMAND_OS_GRAPHICS_DRIVER only knows 27 and 26.2.8, so
this prefix needs a case entry there (not done: root-owned default). Until then a wrapper candidate that
sets VK_DRIVER_FILES after env.sh was used.

Proof (a), run on the Pi: the mesa27 crash cache aborts mesa27 with `double free or corruption`;
the same blob re-badged for this build loads and the battle runs to its end, the cache growing 14.2 to 17.4 MB.
CTS and battle-with-cache proofs: queued, not yet run.
