# Studio material input for the shared renderer graph

Run with a local Studio runtime that contains CommandDriver. Supply the renderer owner's
unchanged render_graph_v1.gd and a private, resident Angel Crossing review tree.
Use a new output folder for each run. Keep generated files outside source control.

    python3 check.py "$CES" "$ANGEL_CROSSING_1_4" "$GRAPH" "$OUTPUT" --game "$GAME" --vulkan --runtime "$VULKAN_ENGINE" --view 1

GAME points at a staged Command Godot project. Omit --game to test the imported
GLB material alone. The first program compiles and packs. If supplied, --runtime
runs both the preview and the pack. The receipt records executable hashes and
the actual renderer, driver and adapter. An unexpected graphics route fails.
Use --mobile for Mobile, otherwise Forward+. Use --view 0 through 3 for increasing
distances and a new angle. Use --metal for the Mac reference or omit both
driver options for headless checks. Visual checks freeze shader time so wind
motion cannot change the result between loading and restoring a material.
Animated playback and frame rate require separate tests.

compile_fir.gd verifies the pinned GLB and KTX2, keeps the original full image and
extracts the authored mip chain starting at level two as an RGBA8 fallback.
Quality is a relative authored rank. Costs describe file bytes and mip payload,
excluding transient decoder, driver, mesh and allocator overhead.

material_input.gd calls the shared choose_asset() and binds only its returned ID.
A hash, decoding or material mismatch sends that ID back as unavailable. The graph
decides whether to retry. Callers must supply validated format support, device
limits and remaining bytes. The test probes a known source and replays controlled
capability and budget inputs. The graph module stays external to this checkout
and is copied unchanged into the project and PCK.

check.py runs the same verifier loose and from a CommandDriver pack, checks six
decisions, prior-binding preservation on refusal and paired frame hashes. With
--game it includes Command's actual foliage_material and shader dependencies.
This scoped replay does not change the battle loader or launch a match.

The additional limits test builds a raw GSTF v1 RGBA8 stream from the same mip
tail. It validates every mip and the full promotion size before calling the
stream loader. Malformed headers, predictor compression, oversized axes and
out-of-bounds region endpoints must be rejected. The graph selects the RGBA8
fallback. Each visual test creates that texture on a local RenderingDevice and
compares the complete returned bytes. The raw stream fixture requires a kit
with StreamedTexture2D. This adapter covers the listed formats only. It does
not change global renderer allocation policy or enable streams in the Pi pack.

### Frozen image comparisons

Use `await Capture.capture(viewport, label)` from `settled_frame.gd` after
freezing the simulation, camera and any shader clock in a test. A fixed delay
can sample a generic pipeline on one device while the other already uses a
specialized shader. Even repeated identical pixels can still be provisional.
The helper records the raw image hash and renderer readiness mask after each
draw. It requires at least four draws and three consecutive matching hashes
with no pending work. It fails after 80 draws or if readiness is unavailable.
The preview and export still need exact final image equality.

The visual check uses a 1920×1080 output. Its receipt retains both timelines
and lists first-frame differences separately. This is a test readback for
stationary scenes only. Never wait on it in gameplay or infer motion fidelity
or frame rate from settled images.
