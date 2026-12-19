# Display-only swapchain trial

The presentation decision belongs to the shared renderer. It moves the
last light-free canvas batch to the acquired main-window image when its
caller explicitly guarantees no viewport readers. It leaves the SCREEN
destination in the graph and removes one preceding full-size draw list.

* With a pending one-mode scale, the world copy and the HUD share the
  swapchain pass. This removes the intermediate write and read.
* When native 3D already wrote the SDR target, or an earlier canvas wrote
  it, one nearest copy of that target starts the final HUD pass. This
  avoids a full-resolution HUD load/store followed by a separate blit.
* Each eliminated single-sample RGBA8 pair represents 16,588,800 logical
  bytes at 1920×1080. Actual traffic depends on tile store, caches,
  compression, scheduling and display hardware. There is no FPS claim.

## Contract and rollback

Apply to private fork 6935f36f54b6ac2c00b7868bc99a78909b4f225a after
one-canvas.patch (SHA-256 adde08a499e36a4b0816e0fcf57434b0120f7458ffc7503ba190e41b05c34ecf).
Run `python3 apply.py /path/to/fork >direct.patch` from this directory.
The generator checks every edited source. Check and apply the generated
patch in the fork. Keep the Vulkan extent guard and FIFO integration.
Recompile the five changed translation units. On Pi the RD copy_effects
archive member must stay distinct from GLES3's member of the same name.

Use the existing Mesa selection with COMMAND_SYNC_PRESENT=1,
COMMAND_PI_CANVAS_SCALE=1 and COMMAND_DIRECT_PRESENT=1. The environment
variable permits the experiment. Set the transient ProjectSettings key
`rendering/one_mode/display_only` to true only for frames that have no
other consumer of the root image. Never persist that key. Before viewport
capture, sampling, recording or external export, set it false and let
at least one normal frame finish before reading. On direct frames the
root texture does **not** contain the final HUD. Future readers cannot be
detected from the current render pass. Keep this path disabled for
unmanaged launches. Unset COMMAND_DIRECT_PRESENT to opt out completely.

The renderer requires Vulkan, one opaque full-size mono main window,
swapping enabled, no HDR, no MSAA, no separate display layers and at
most 4096 pixels per axis. It holds at most one light-free nonempty
canvas list until the next list or viewport end. Only its last batch
can target the screen. Earlier draws and copies use ordinary storage.
A usable source must come from the one-mode post subpass or a fused
canvas. Only unrotated Rec.709 nonlinear RGBA/BGRA 8-bit UNORM surfaces
of the same extent qualify. The copy preserves sRGB code values.

Acquisition uses the normal screen_prepare_for_drawing path. If size,
rotation or format changes after acquisition the compositor uses the
acquired image once. Acquisition failure skips presentation in the same
way as a minimized ordinary window. Successful direct drawing uses the
normal screen render pass, semaphore wait, submit and present. The
compositor must not reacquire or clear an already drawn image.

## Verification

For a host decision test, remove include and pragma lines from generated
one_direct.h into policy.inc next to a temporary copy of policy.cpp,
then build with C++17 and assertions enabled. It checks 1024 combinations
of window state, extent, format, failure and one-attempt semantics.
It cannot prove live resize, minimize, HDR or device loss behavior.

Use a separate diagnostic build for swapchain readback. Require transfer
source support. Copy after the screen pass, restore PRESENT layout before
submission completes and wait for the submission before host readback.
Keep that instrumentation out of regular binaries. At frozen tick 310 run
base, direct, base2, direct2, base3 with the same camera. For each case
run `python3 validate.py RUN_DIR WORLD TICK_SHA256` using the raw captures,
game.log and the independent control's 311-line PI_TICK_HASH digest.
Require the same complete 8,294,400 bytes, real FIFO and one fewer draw
list. Validate the loader separately. Repeat with moving simulation and
ordinary viewport readbacks outside the display-only interval. Run
performance comparisons separately on the target without capture.
