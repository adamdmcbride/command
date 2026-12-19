# Matched Mac preview and export

Use a fresh Mac kit built from the renderer owner's ONE_FRAME fork with this
kit.sh (Vulkan, Volk and Metal) and Studio module. Do not use a Metal-only
engine.o or the diagnostic 0e2a2771d capture hook. Build the runtime, then use
the already signed executable, signed redistributable self-contained loader and
Mesa KosmicKrisp driver, matching ICD, 02 graph and license notices.

    python3 -B engine/mesa_kit.py --arch arm64 --engine dist/ces \
      --layer "$LOADER" --manifest "$ICD" --driver "$MESA" \
      --graph "$GRAPH" --notices "$NOTICES" --app "$NEW/Studio.app"
    env -u COMMAND_ENGINE "$NEW/Studio.app/Contents/MacOS/Studio" build "{\"project\":\"$PROJECT\"}"

The app must be in a fresh trusted location outside the project. Use the same
program for Studio play and build. The Mac exporter copies the loader and ICD
library without changing their signatures, verifies the relocated manifest and
preserves license notices. Existing unprovisioned kits are separate controls.
The graph stays at the game's own path (foundation/render_graph_v1.gd or the
Skirmish graph.gd). If present it must match the kit. This gate does not inject
a replacement selector or turn a game without an asset graph into one with it.

Provisioned apps select their packaged manifest and require the One renderer
on Vulkan. Test with a project requesting Metal and Mobile as well as the
default project. Engine.get_meta("command_mesa_kit", false) expresses the launch
requirement only. With GODOT_ONE_TRACE=1 verify ONE_FRAME for the actual device,
graph decision, rendered dimensions and post-processing. Require matching live
loader and ICD mappings in both programs. Reject a different driver, a direct
Metal startup or missing trace. The module's dlopen does not establish which
ICD or renderer was selected. Also run without SDK environment or external
drivers available. Test alternate mappings and missing driver files. Never
accept packaged filenames as execution evidence.

Offline check from studio on macOS with cached release dependencies

    deps=target/release/deps
    rustc --edition 2021 -C panic=abort -L dependency="$deps" \
      --extern libc="$(ls -t "$deps"/liblibc-*.rlib | head -1)" \
      --extern serde_json="$(ls -t "$deps"/libserde_json-*.rlib | head -1)" \
      engine/graphics_check.rs -o "$TMPDIR/check-graphics"
    "$TMPDIR/check-graphics" "$GRAPH"

This checks packaging logic and refusal paths only. Retain the previous app
until the signed build, preview, standalone and Command traces all qualify.

For sandbox regression run `bash engine/check_mesa_sandbox.sh`. Preview needs
literal app and bundle directory access for NSBundle lookup, plus the kit
marker before the project loads. The Metal compiler on macOS uses the Studio
bundle identifier for its cache. Keep compiler extension requests local to the
app, its Resources and those cache paths. Avoid granting recursive library or
app reads. Check the sandboxed play command in addition to raw player launch.

A matched fork must distinguish actual headless display without an RD from a
graphical launch when enforcing Mesa. Test pack, build and exported smoke with
that same kit. Do not turn off the graph to work around a pack failure. In a
live Skirmish test, record the actual post decision at each zoom stop. Glow,
intermediate readers and an attachment-inspecting compositor can each prevent
a merged post pass. Keep the unmodified scene as a separate control.

### Separate tools build

Use the app directly for self-hosted development. To delegate project runs to a
different app, provision the tools **at compile time** from an independently
reviewed release inventory. COMMAND_MAC_OVERRIDE_ENTRY_SHA256 covers the exact
launcher or single player. COMMAND_MAC_OVERRIDE_GRAPHICS_SHA256 covers the exact
Resources/command-graphics.json and COMMAND_MAC_OVERRIDE_GRAPH_SHA256 covers its
approved graph. For a CPU kit also set COMMAND_MAC_OVERRIDE_PROFILES_SHA256 to
the approved Resources/<launcher>.profiles digest. Without this last pin only a
single player is allowed. Do not derive approval from the candidate at runtime.
COMMAND_ENGINE must be the absolute, link-free app executable, outside the
project. Loose players cannot serve as an external override. These pins do not
authorize cross-target kits or replace the release signing and packaging checks.
