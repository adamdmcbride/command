# Layered presentation

The picture reaches the display as layers. The 3D scene is drawn at its internal size into its own
layer, the 2D/UI picture at native size into another. The display hardware or the platform compositor
scales and blends the layers, so no full-resolution GPU pass upscales, tonemaps or copies the scene.

## Interface (`servers/rendering/present_layers.h`)

`PresentBackend` (one per platform): `layer_create(config)`, `layer_set_source_size`,
`layer_set_dest_rect`, `layer_acquire` (a rendering-device texture to copy the layer's picture into),
`present()` (hand all finished layers to the platform at once). `PresentLayers` is the engine-side
singleton. The renderer (`RendererViewport`, `RendererCompositorRD`) splits a viewport shown on the main
window at a 3D scale below 1 into a scene render target (internal size, transparent-free) and the
viewport's own 2D target (native size, transparent), copies both into layer buffers and calls `present()`
after the frame was submitted. Nothing in the engine names a game; settings come from outside
(`GODOT_PRESENT_KMS_DEVICE`, `GODOT_PRESENT_DUMP_DIR`, the requested resolution picks the output mode).

## Backends

* **KMS kiosk** (`platform/linuxbsd/kms`, done): see the header comment of `present_backend_kms.h`.
  The VK_KHR_display route was measured and rejected on V3DV: its planes are opaque-only and have a
  source extent fixed to the mode size. The backend allocates dumb buffers on the display device, imports
  them as linear dma-buf images, and commits one KMS plane per layer with atomic commits (SRC/CRTC rects
  give the scaling, premultiplied alpha the blend).
* **Wayland** (not built): scene layer = `wl_subsurface` of the UI surface (`set_position`, placed below
  with `place_below`), its `wl_buffer`s from `zwp_linux_dmabuf_v1` (Vulkan images exported with
  `VK_EXT_external_memory_dma_buf` and a modifier from the compositor's dmabuf feedback) and
  `wp_viewport.set_destination(dest size)` for the scaling. The UI layer is the toplevel surface with a
  normal swapchain (alpha). `present()` = `wl_surface.commit` of the subsurface, then the parent
  (`wl_subsurface.set_desynchronized` off, so both apply atomically). A compositor with plane offloading
  (weston, kwin, labwc/wlroots) promotes the scaled subsurface to a hardware plane; otherwise it
  composites it, still scaling once instead of twice.
* **Apple (CAMetalLayer / Core Animation)**: scene layer = a `CAMetalLayer` of the internal drawableSize
  placed as a sublayer below the UI `CAMetalLayer`; `contentsGravity = resize` (or
  `magnificationFilter`) lets Core Animation scale it, the UI layer is `isOpaque = NO`. The backend's
  `layer_acquire` returns the layer's next drawable texture; `present()` presents both drawables inside one
  `CATransaction` so they appear together.
* **Windows**: DirectComposition visual tree on the window: a `IDXGISwapChain1` created with
  `CreateSwapChainForComposition` per layer (scene at internal size with `DXGI_SCALING_STRETCH`, the
  visual's transform/clip sets the destination; UI swap chain with `DXGI_ALPHA_MODE_PREMULTIPLIED`).
  DWM promotes them to hardware overlay planes where `CheckOverlaySupport` allows; `Present1` of both,
  then `IDCompositionDevice::Commit`.
* **Browser**: two stacked `<canvas>` elements (scene canvas of internal pixel size stretched with CSS
  `width/height` and `image-rendering`, UI canvas above it with `premultipliedAlpha`); the browser
  compositor scales. `layer_acquire` is the canvas' WebGL/WebGPU current texture; `present()` is the end
  of the animation frame (both canvases update in the same frame).

Everything above `layer_acquire`/`present` is shared: a backend only needs buffers the platform can show
and one atomic "show these" call.
