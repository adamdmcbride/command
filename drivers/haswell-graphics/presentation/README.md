# Shared surfaces in a macOS window

This example tracks when the producer can safely reuse each completed IOSurface in a three-slot pool. The producer and consumer must be trusted, cooperate on a single stream and share only the intended surfaces. This code grants no access to kernel resources.

## Default on XeGfx

Keep one `xe::Borrow` per slot. Use a serial receiving thread and a dedicated layer. The sender must finish GPU writes before sending a surface and cannot reuse it until the receiver acknowledges that exact sequence. Validate the slot index, expected frame order, dimensions, format and surface identity before calling the helper.

1. Pass the IOSurface, RGB space, sequence and a validation function to `Borrow::image`. The function sees the mapped pixels under a read lock. Its pointer must stay within that call. Treat a null image as a failed frame.
2. Assign the CGImage as the layer contents with implicit actions disabled. Release the caller's image reference. Keep servicing AppKit events while polling. A pool with no free slots must still service the receiver.
3. Call `retire(sequence)` for each outstanding slot. Only `Returned` permits an acknowledgement. Keep waiting on `Waiting`. Stop the stream on `Error`. A timeout never grants permission to overwrite an outstanding surface.
4. Clear the layer's contents on shutdown, flush and drain the outstanding acknowledgements. If the consumer dies or times out, discard that pool. Never recycle its memory into another stream while there may be outstanding references.

The C++ provider borrows the original locked BGRA storage. It uses [Core Graphics' release callback](https://developer.apple.com/documentation/coregraphics/cgdataproviderreleasedatacallback?language=objc) to signal the receiver. The receiver checks the sequence and unlocks before returning a slot. The callback retains the lock state independently, so tearing down a receiver cannot invalidate pixels still in use. The app creates no full-frame snapshot on this path. Core Graphics and the compositor can still make internal copies.

On the MacBookPro11,1 running Tahoe 25G342 with XeGfx 0.3.8 and XeGfxAccel 0.9.12, two 120-frame tests and a 600-frame stress run each returned every slot. All 840 full-resolution images passed the private harness's pixel checks. In the stress test each of three slots was used 200 times. The median layer update interval was 68.50 ms. A visible-window report and a successful return do not establish physical scanout or WindowServer GPU acceleration.

## Reusing a GPU readback buffer

The optional `xe::Readback` helper handles a serialized GPU producer. It is useful when a Metal provider stages IOSurface writes in thread-local storage and changing workers causes allocations. It uses a blit into one shared Metal buffer followed by a CPU copy. Keep one helper per serialized stream. Multiple in-flight commands would require independent storage and synchronization.

1. Create a private 2D BGRA8Unorm render target and a `Readback` of the same dimensions on the same device. Check `ready()`. To avoid first-use work during presentation, run an initial frame and verify it before starting the receiver.
2. Get an idle destination from the shared pool. The producer must own its exact sequence. Keep the render pass store action set to store, finish its encoder, and call `encode(command, texture)` before committing. The helper adds a texture-to-buffer blit to that same command.
3. Commit and wait for the command to complete. Call `publish(command, surface)` on the same serial stream. It checks command identity, completion, format, bounds and use count, then copies under the IOSurface write lock. Only send the slot after success. Treat an error as a failed frame. Stop and discard the stream on GPU or transfer failure.
4. Once the copy finishes the producer can reuse the private texture and buffer for the next frame. Each destination IOSurface still belongs to the receiver until its matching acknowledgement.

The separate `test-readback` executable exercises aligned and unaligned row widths, incomplete and mismatched commands, duplicate use, a busy destination and a wrong-sized surface. Run it after `bash "$SRC/test-build"` on a Mac with a Metal device. The `--window` test suite includes it.

On a MacBookPro11,1 running Tahoe 25G342 with the private XeGfx provider and Mesa HasVK, two 600-frame window tests used one private texture and three distinct shared surfaces. In the second run the producer spent a median 16.14 ms and a maximum 28.44 ms encoding, committing, waiting and copying. Setup included a 207 ms buffer allocation and a 358 ms initial draw and copy. The median interval between window submissions was 49.60 ms. The tests checked all source pixels and matched the video renderer's surface for every frame. This helper only affects applications using it.

## Direct IOSurface presentation

Use `./test-window --video` for a dedicated AVSampleBufferDisplayLayer. The Objective-C++ helper requires ARC and the macOS 15 or later build target used in the example. The test uses the same three surfaces throughout.

1. Keep one `xe::VideoSlot` per distinct BGRA surface. Validate the incoming index, sequence, dimensions, stride and storage before submitting. Keep the surfaces alive and use the main thread for every call.
2. Wait for renderer readiness. Call `enqueue(renderer, surface, sequence)` once, after the GPU finishes writing. The helper wraps the original storage in a CVPixelBuffer. Each sequence must fit a nonnegative signed 64-bit timestamp.
3. Pump events and poll `selected(renderer, sequence)` until the renderer reports the matching IOSurface ID. Only then submit the next image. Track the current slot separately. This observation does not measure panel scanout.
4. For superseded slots, poll `retire(surface, sequence)`. Return the exact sequence once this succeeds. This requires a prior selection, the release of the pixel buffer attachment and an idle IOSurface. A timer or refresh callback alone cannot release a slot.
5. After the final selection, wait for readiness and call `finishVideo` once with the same dimensions and the next sequence. This replaces the last shared frame with a private black frame. Keep pumping events and draining the pool. On renderer failure, a rejected submission, timeout or shutdown with outstanding leases, abandon the stream and its pool.

The receiver checks the original surface identity. The renderer or compositor may still copy internally. This is an application presentation path. System-wide Metal composition needs separate validation.

With XeGfx 0.3.8 and XeGfxAccel 0.9.12 on the MacBookPro11,1, two tests using the private HasVK producer each verified 600 full-resolution frames and returned all 600 sequences. The 2560 × 1600 source surfaces were displayed in a 560 × 350 point test window at 2×. Each slot was used 200 times per run. Median submission intervals were 50.23 and 49.56 ms, with individual leases as long as 1.61 s. The test checked every source pixel before enqueue and matched the renderer's surface ID for each frame. A separate CPU-only test timed out with raw CALayer attachment and passed with the Core Graphics callback.

## Experimental raw IOSurface attachment

This path stalled on XeGfx even with a two-frame limit and with layer replacement. Keep it for comparisons with other display stacks.

- Allocate one distinct surface per slot. Keep the pool alive until every slot has returned. Stop writing before publishing a slot and wait for GPU completion first.
- Pass a slot index and a unique sequence number to the receiving thread. The receiver must check the expected sequence, geometry and identity before calling `xePublish` on the main thread. Reject a busy slot.
- Call `xeCanReturn` on the same thread. A slot must have been observed in use, be superseded or detached, and be idle. Only acknowledge the exact sequence once. If the consumer stops responding, abandon the pool and report a timeout. Never treat a timeout as permission to reuse a slot.
- Clear the last image with `xeSetImage(layer, NULL)`, then drain outstanding slots.

[Apple's usage query](https://developer.apple.com/documentation/iosurface/iosurfaceisinuse(_:)) reflects system-wide use. The [Chromium discussion of port lifetimes](https://codereview.chromium.org/1529683002) explains why imported Mach ports must be closed promptly. Observed use and release establish storage lifetime only. A window's visibility flag is also insufficient to confirm every refresh. For a Metal drawable, check GPU completion, destination pixels and a positive advancing presented time separately.

## When direct reuse stalls

Use `xeAvailable` to select any returned slot, starting at the next index. It resolves out-of-order returns. If every slot is held, stop and drain. A caller must never clear an outstanding lease to force progress. Prefer the callback path for a fresh stream. A bounded immutable copy is available if a consumer requires independent pixels.

The C++ `xeImage` helper takes a locked single-plane BGRA IOSurface and an RGB color space. Rust copies only the active pixels into immutable storage, using checked dimension arithmetic and a process-wide 128 MiB quota. Treat a null result as backpressure or invalid input. After a successful copy and unlock the caller can return the source slot. Set the dedicated layer's contents to the CGImage with implicit actions disabled and release the caller's image reference. The provider releases the allocation when Core Graphics drops its last reference. The limit covers retained pixel data only.

On a MacBookPro11,1 with XeGfx, direct three-slot reuse stalled in all four trials, including two that permitted out-of-order returns. Two new streams with immutable copies each verified 120 frames, reported a visible application window and drained to zero live snapshot bytes. Peak live bytes were 32,768,000 per trial. These tests did not establish physical scanout for each frame or GPU composition by WindowServer.

## Optional linear Metal target

Use `xe::LinearTarget` only for a single-sample BGRA8 pass that writes every pixel and channel. Disable blending and avoid partial viewports, discard, depth rejection and other operations that leave holes. Keep the existing render path for passes that need previous pixels or for devices without a compatible buffer texture. A shared buffer texture removes the extra texture-to-buffer blit. Publishing still copies pixels into the leased IOSurface.

1. Create one target per serial producer. Check `ready()` before using it. Acquire a free destination slot through the normal lease protocol.
2. Call `attach(command, pass)` before creating the encoder. Encode a full draw, commit and wait for successful completion. The first eight published draws use a clear. Later draws use `DontCare`. Eight is an empirical warmup for the tested Haswell workload. Verify the output when changing devices or shaders.
3. Call `publish(command, surface, method)` with the same completed command. Only send the frame on success. On a failed command stop the stream and recreate the target. Retain the slot until the receiver releases the exact frame. A surface use count alone cannot establish ownership.

`Standard` uses memcpy. `Streaming` uses fenced AVX2 stores on supported, aligned x86 buffers. `Parallel` splits contiguous transfers of at least 8 MiB across two workers and waits for both before unlocking. Padded surfaces use a row copy that leaves padding alone.

### Full-frame compute

For a kernel that produces four adjacent BGRA pixels at a time, opt into `xe::LinearTarget::Pass::PackedCompute` at construction. The output is a shared buffer viewed as an RGBA32Uint texture with one texel per four pixels. Width must be a multiple of 256 pixels. Fall back to the render path when the width or kernel is incompatible. Keep the render path for blending, partial updates and inputs that depend on prior contents.

Call `encodePacked(command, pipeline, frame)` instead of `attach`. The helper binds two textures and dispatches groups of 64 threads. Each invocation must write one complete uint4 at its grid position in texture 0. Each word contains one BGRA pixel in little-endian byte order. Read the 32-bit frame parameter from the first texel of texture 1. This avoids GPU pointer arguments on Haswell. The parameter texture uses a full 256-byte row so the physical row stride matches its descriptor. See the `four` kernel in `test-linear.hpp`.

When several independent outputs are already available, encode each one into a separate target on the same command buffer. Commit once and wait for completion before publishing. Every target owns its parameter storage. A busy destination can be retried after the other targets have been published. The readback test exercises two groups of four in different output slots and checks out-of-order publication. For interactive windows, submit available work immediately. Waiting to accumulate future frames increases latency.

Wait for completion and call `publish` under the same lease rules as the render path. Use distinct targets for concurrent work. A completed command does not establish that a new kernel produced correct pixels. Verify each kernel and device before enabling it.

## Tests

From a fresh output directory run `bash "$SRC/test-build"` with SRC pointing here. The C++ lease test exercises 120,000 cycles across three slots, including sequence numbers beyond 32 bits, stale and duplicate returns, busy surfaces and late observations. Other tests exercise slot selection, delayed release from a second thread, abandoned receivers, sequence mismatches and Rust copy bounds. Build with Clang, a native Rust toolchain and the macOS SDK. The Objective-C++ window test links the native Rust library.

Use `bash "$SRC/test-build" --window` in a signed-in desktop session to run the readback tests and check that a snapshot survives source overwrite. The window tests display 60 CPU-generated frames per path with the callback and video helpers, then 60 GPU-generated frames with `./test-window --linear-video`. They check release of every slot. Run `./test-window --surface` for raw attachment. These tests do not install a driver, change system settings or measure desktop acceleration.

The suite also runs `./test-window --packed-video` for 60 compute-generated frames. The readback test rejects incomplete threadgroups and checks packed pixels, duplicate submissions, early publication, a mismatched command and a busy surface.

## Direct GPU writes into imported storage

Use one [ImportLease](import-lease.hpp) per allocation on a serialized stream. Keep the underlying IOSurface and its GPU mapping alive. Call `attach` with the allocation identity, mapped address, byte length, row stride and row count. Before each write, recheck the backing and current use under the producer lock and call `begin` with an increasing 64-bit ticket. Signal `complete` only after a successful GPU fence. Unlock before handing the frame to the consumer.

Wait for the corresponding consumer acknowledgement and verify the surface is idle before calling `release`. A cached second wrapper can refer to the same allocation. A fence alone cannot retire that consumer. On a timeout or uncertain submission, stop the stream and retain the backing until its users are known to have finished. Only detach an idle slot. Tickets remain monotonic across remapping. The helper tracks ordering and identity. Its caller owns the references, locking and synchronization.

The XeGfx 0.3.10 hardware test used three 2560 × 1600 BGRA surfaces and a separate reader alternating between two wrappers per surface. Two runs verified every pixel in 1,216 images including warmups. The reader acknowledged processing the images. Physical display completion requires a separate check.

### Ordered reads while the next frame renders

For a direct target, pass a locked, idle, single-plane BGRA IOSurface as the last argument to [LinearTarget](linear-target.hpp). It must have a page-aligned base and byte length, with rows rounded to 256 bytes. Check `ready()` after construction. Keep each backing stable and use a separate lease for each slot.

1. Before reusing a slot, call [FrameReader](frame-reader.hpp) `wait(slot, ticket)` for its previous submission. Check for external use and release the previous lease.
2. Lock the surface, begin the next lease and encode the command. After GPU completion, pass `finishDirect(cmd)` to the lease's completion check. A direct target already contains the result. The copy-based `publish` method rejects it.
3. Unlock, then call `submit(slot, ticket)` in order with increasing nonzero 64-bit tickets. The callback runs on a worker thread. Return true only when it has finished reading. Wait on every outstanding ticket before detaching slots. On failure, stop submitting and join the worker before destroying any callback state. Resolve outstanding GPU and external users separately.

The worker has four slots and a single producer. Use it for sustained processing. In the 2560 × 1600 XeGfx 0.3.11 offscreen test with two commands in flight, the mean interval between fully checked outputs fell from 3.11 to 2.74 ms. Median time from submission through validation increased from 6.01 to 10.47 ms. Keep interactive work on the immediate path until display latency is measured.

The headless tests include 24,000 ordered handoffs. Run `./test-readback` on a Metal device for direct writes, busy and mismatched surfaces, early completion, wrong commands, duplicate returns and pixel comparisons.

The optional final argument to `encodePacked` selects a two-dimensional Metal threadgroup. It must cover the packed grid exactly, stay within the pipeline limit and have depth one. The default remains 64 × 1. On Iris 5100 with the XeGfx provider, 32 × 2 and 16 × 4 were both slower at the same 2560 × 1600 resolution. Test group shapes with a kernel that computes the same output for each grid position independently of group shape. The direct readback tests exercise four valid shapes and check rejection of empty, oversized, partial and three-dimensional groups.
