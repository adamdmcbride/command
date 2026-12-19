# Pi 5 Mesa branch `pi-driver` (from the M5)

Four commits that lived only on the M5's Mesa clone (`command-build/pi-driver/mesa`, branch `pi-driver` `b6c80a4c5fa`),
on upstream Mesa `fc7db17d36441211cf35cb49b9c1e56c5e15711c`. Apply with `git am` on that commit.

1. MR 45589: wait in the binner only for textures really written (Engin Manap)
2. v3d: GL_ARM_shader_framebuffer_fetch_depth_stencil (depth read inside the tile, no copy); also in gl46 as `0066-v3d-fbfetch-zs`
3. util: no 4 KB of thread-local data for a debug print (dlopen failed with no room in the static TLS block)
4. v3d: no early Z/S clear where a shader reads Z/S from the tile; allow glthread
