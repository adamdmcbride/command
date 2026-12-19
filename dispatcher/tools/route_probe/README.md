# Command Engine startup route probe

At engine ca2d2f461, godot/project.godot selects Metal on macOS. In fork
635e230bc811, platform/macos/display_server_macos.mm:3930–3937 creates
the Metal or Vulkan context directly. The dispatcher choosing a technique
does not establish layer entry. This standalone probe uses the same macOS
default and Forward+ method. It does not change product startup.

From this folder, set G to the absolute fork executable. Run the first
command headless and the others inside a shared GPU turn on M5.

    "$G" --headless --script test.gd
    "$G" --verbose --rendering-driver metal --script probe.gd --quit-after 15 -- metal
    "$G" --verbose --rendering-driver vulkan --script probe.gd --quit-after 15 -- vulkan

Require one COMMAND_ROUTE JSON line, a true marker_readback and matching
engine hash. Exit 1 flags direct native, 2 is inconclusive, 3 fails readback.
Missing output is a failed probe regardless of process status. No route can
pass until the layer provides evidence tied to the draw.

For preview or export, preload route.gd and call sample(requested_driver)
after frame_post_draw. Pass the launcher's original request or an empty
string. Only the standalone probe adds marker_readback. This checks viewport
pixels, not display presentation. The backend comes from Godot's reported
driver. Compare the verbose device banner and loaded driver separately.
Fallback means a request/report mismatch only. It cannot detect internal
handoffs or stale driver reporting. A null layer_build means no receipt.

## M5 experimental upscale capture

Run upscale.gd with the 5befe80ec experimental binary in a fresh probe
folder with project.godot and route.gd. Use one shared GPU turn. For each
of native, refuse and fsr2, create a separate output directory and HOME.
Set VK_DRIVER_FILES to the build-rt3 KosmicKrisp development ICD and
DYLD_FALLBACK_LIBRARY_PATH to the Vulkan SDK lib directory. Use
DYLD_PRINT_LIBRARIES=1 VK_LOADER_DEBUG=driver and ROUTE_PNG pointing to
the absolute output frame.png. Set COMMAND_MFX_REFUSE=1 only for refuse,
0 otherwise. Capture both streams to each run.log using this invocation
with MODE=native for the first two and MODE=fsr2 for the last.

    "$G" --verbose --rendering-driver vulkan --fixed-fps 60 --quit-after 60 --script upscale.gd -- "$MODE"

Require zero exits. Save shasum -a 256 output for absolute paths to
godot-layer and libvulkan_kosmickrisp.dylib in identity.txt before running.
Check those files are unchanged afterward. Run python3 verify_upscale.py
with the capture folder as argument on M5. It checks this exact pair of
binaries, loaded and selected ICD, native counters and final PNG equality.
The raw viewport probe alone still has no layer identity. The verifier
reports startup errors separately. It cannot establish error-free operation,
physical presentation or visual equivalence over the entire sequence.

## Opt-in pinned Mac editor relink

On the reserved M5, copy this directory's scripts, pin.sha256 and project
files to a fresh directory and run `bash pin.sh`. It prints a new capture
path and uses the machine's build and shared GPU queues. It relinks the
635e230bc811 editor twice without compiling. The control embeds MoltenVK.
The candidate substitutes the SDK Vulkan loader and a local rpath. Both
request the same KosmicKrisp ICD and render the same 12-frame FSR2 scene.

From the capture directory, run `python3 /path/to/verify_pin.py` to repeat
verification and `python3 -B /path/to/test_pin.py` to exercise missing and
wrong driver evidence, missing dyld evidence and failed readback. Keep the
receipt, logs and images together. Warnings stay in the receipt. No claim
of identical pixels, native handoff support or physical presentation follows.

The script checks the ordered digest of the 29 objects, 69 archives and
four external static libraries, both link command hashes and Apple clang.
The manifest pins the ICD, driver, loader and scene inputs. Executable
hashes are recorded per run and checked again after drawing because relinks
can change Mach-O UUIDs. Absolute paths, Xcode SDK 27.2, Vulkan SDK
1.4.363.1, Mesa build-rt3 and the arm64 object cache are local to this Mac.

For Studio, enable Vulkan in the matching macOS runtime and link Vulkan
entry points to the loader instead of static MoltenVK. Select the ICD per
process and verify the actual selected driver. The local SDK rpath and
development ICD paths are unsuitable for distribution. This recipe does
not package SDK files, change kit settings or qualify an export template.
