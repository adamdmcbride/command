# Forward+ depth readers

Studio uses the existing kit overlay on **13c17c4d7f4fdf66e2e5888fff2754c79e7f0b2e**.
`streaming-prepass.patch` owns both depth decisions in the same clustered renderer
file. `pipeline_overlay.py` verifies that file before and after the inner overlay.
Pi first applies its scaled-blit override. Both recipe files are already part
of the Pi kit digest. Rebuild affected kits and players from fresh objects.

Lean creates a raster resolver. With MSAA and an ordinary material depth reader,
resolve directly from multisampled depth into the sampled R32F back buffer in
the existing copy helper. A screen-color read can coexist. Keep the other depth
consumers on their original path, including normal/GI, separate specular,
resolved-depth compositors, TAA, temporal upscaling and DOF. This does not
repair unsupported mixed Lean paths. The ordinary Full and non-MSAA routes,
the AA setting and the tile graph decision stay intact.

## CPU regression

Run from `studio/engine` with `FORK` pointing at the clean pinned source,
`GAME` at Command-Game and `T` a fresh empty scratch directory outside Git.
The existing overlay test stubs SCons on seven targets, including both exit
paths and refusal on source drift. The native fixture compiles the actual
resolve and copy statements, requested usage flags and both depth-only GLSL
accumulations against CPU doubles. It expects 2,176 routing cases and 276 edge
masks. Verify the copied files before extracting by line number.

```sh
set -eu
export COMMAND_FORK_SOURCE="$FORK"
python3 -IB test_pipeline_overlay.py
python3 -IB test_pi_build.py
here="$PWD"
rd=servers/rendering/renderer_rd
x=$rd/forward_clustered/render_forward_clustered.cpp
(
    cd "$FORK/$rd"
    shasum -a 256 -c - <<'HASH'
09c6f2fcab8770895ce50a2ad71e34bca0533d2844d7ef685b2f0313fb298199  renderer_scene_render_rd.cpp
c6f332420cb9c14c5c54e1a367e19398652e97d1acef26068887515654d33075  storage_rd/render_scene_buffers_rd.cpp
6df3dff7f07866a46013562c1d719eecc713c0ff3043c7032c1199070ae7414b  shaders/effects/resolve.glsl
1a1ff64c86771bf832f5bd20ff71fdbc1627261a5ac1e04ffec46225bd51bbad  shaders/effects/resolve_raster.glsl
HASH
    sed -n '451,469p' renderer_scene_render_rd.cpp > "$T/copy.inc"
    sed -n '433,435p' renderer_scene_render_rd.cpp > "$T/back.inc"
    sed -n '855,870p' storage_rd/render_scene_buffers_rd.cpp > "$T/source.inc"
    sed -n '44,48p' shaders/effects/resolve.glsl > "$T/compute.inc"
    sed -n '40,44p' shaders/effects/resolve_raster.glsl > "$T/raster.inc"
)
cd "$T"
mkdir -p "base/$rd/forward_clustered" "pi/$rd/forward_clustered"
cp "$FORK/$x" "base/$x"
cp "$FORK/$x" "pi/$x"
(cd pi && git apply --no-index --include="$x" "$here/overwrite.patch")
(cd pi && git apply --no-index --unidiff-zero "$here/streaming-prepass.patch")
(cd base && git apply --no-index --unidiff-zero "$here/streaming-prepass.patch")
shasum -a 256 -c - <<HASH
f34a3ec8c18f7cafab8fc501442f91f035a99ef5a7bb1aa919dffa318eb51ccb  base/$x
e60a5ac7b2bf1a29d6634ed418d1b03b0fb12468f619ef9fa8436c299ba41156  pi/$x
HASH
sed -n '3160,3189p;3245,3255p' "base/$x" > route.inc
sed -n '3162,3191p;3247,3257p' "pi/$x" > pi.inc
cmp route.inc pi.inc
c++ -std=c++17 -Wall -Wextra -Werror -ffp-contract=off -I. "$here/tests/depth.cpp" -o depth
./depth
```

## Tile-local fog experiment

Only `tests/local_depth.cpp` models a tile-local depth input. It starts disabled
and is outside all kits. The fixture models the Vulkan 1.2 render-pass and
combined format/usage checks, single-sample single-layer shape, compatible
graph, both regular and uber shader variants at UV revision 2, known alpha
readers, and fallback after an unknown reader, a writer or an invalid framebuffer.
It compares a deliberately rounded pixel-center UV against sampled NDC on both
axes at 1280×720 and 1920×1080. Fused arithmetic supplies a negative control.
The two hashes below bind the Game shader and its Forward+ preprocessing
projection separately. Continue in the same scratch directory.

```sh
git -C "$GAME" show afc1bbd64cc44491c31dba3c0cff1adaf643e188:godot/bridge/client/command_fog_view_v1.gd > game.gd
c++ -std=c++17 -Wall -Wextra -Werror -ffp-contract=off "$here/tests/local_depth.cpp" -o local_depth
./local_depth game.gd > fog.gdshader
./local_depth game.gd --forward > fog.forward
shasum -a 256 -c - <<'HASH'
6330619f1d0b46cd5bff803f5c01956d99ea99dc9370a5e64ed2f61f1fbc59b6  game.gd
0d64cc989779af508ce3e54e3b024ad56d469d7301403ad793114658835ca3ff  fog.gdshader
cb58f7e76f93f01eca8e66dffec520a79050d4ccfab7034d3543a0ea96f0e09e  fog.forward
HASH
```

## Before qualification

Capture actual compiler status, archive contents, player and graphics stack.
With original AA, confirm effective samples and one raster resolve per eligible
view, preserved MS depth through the read, disjoint images and the transition
from color write to sampled read before alpha. Validate near/far edges, resize,
Y orientation and full/FXAA controls. Sample into a separate readback-capable
target because back depth lacks copy-from usage. Fail on validation or resolve
errors even when the frame trace says depth was copied. Verify each device.

Tile-local activation separately needs actual generated shader checks, a
complete reader census including startup, supported depth format and input
aspect, compatibility through pass changes, and matched moving images at both
sizes. Keep the sampled path until those checks pass. Neither fixture measures
GPU timing or proves a live frame.
