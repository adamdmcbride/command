# XeGfx display timing

Use this component to pace an application that produces frames on a rendering thread. On the MacBookPro11,1 with OCLP Iris, CoreVideo's active-displays call returned −6661 in both SSH and graphical sessions. The explicit main-display call worked in both. The cause of the aggregate call failure remains unknown.

## Renderer

Create one `xeRefreshCreateMain()` per producer. Call `xeRefreshWait()` before starting each frame. A successful wait allows work to begin. Use separate signals for GPU completion, surface ownership and presentation. Call `xeRefreshRelease()` on the same thread and recreate on wake, a mode change or a failed wait. Keep waits off the UI thread and display-link callbacks. Avoid adding a second clock to a compositor that already throttles drawables.

The explicit CoreVideo path requires no kernel plug-in. The callback signals only an armed waiter, so missed events cannot accumulate during a stall. A timeout retires that link. When CoreVideo is unavailable, even in a pre-login session with no CoreGraphics display ID, the main-display helper can use a single verified XeGfx panel. An explicit external display cannot use that fallback.

## Optional XeGfxTiming 0.1.2 service

The Lilu plug-in starts on IOResources on Darwin 25 and publishes a fixed timing profile on its own service. Its presence alone gives no evidence about attached hardware. The client checks the live HaswellPanel registry ID, built-in flag, Intel PCI parent (8086:0a2e), 1 ns timebase, pixel clock, total pixels and driver period when opening the clock. The fallback stops if either registry service leaves the IOService plane.

The 2560 × 1600 panel reports 268,500,000 Hz and 2720 × 1646 total pixels including blanking. That gives 59.972 Hz and a rounded period of 16,674,562 ns. Deadlines use the clock ratio. If a render already used more than a period, the next frame can start immediately with a new phase. This avoids sleeping through an extra refresh or issuing catch-up bursts. Software scheduling supplies no scanout feedback.

## Build and verification

Run from a fresh output folder on macOS with the Xcode command-line tools. Point SRC to this source directory. All build products stay in the output folder.

- `bash "$SRC/test-build"` builds and runs the deadline tests and a live CoreVideo test. The live test needs a display and opens no window.
- `bash "$SRC/build-display"` builds the Intel session comparison utility. It reports both CoreVideo paths and checks whether the panel service matches.
- `bash "$SRC/build"` builds the optional x86_64 XeGfxTiming.kext with an ad hoc signature. This requires Lilu.kext from the [Lilu 1.7.2 DEBUG release](https://github.com/acidanthera/Lilu/releases/tag/1.7.2) and [MacKernelSDK](https://github.com/acidanthera/MacKernelSDK/tree/3f750085caa17ec3a7880f11c11bf4f48cd6a164) next to each other in the output folder. The debug ZIP SHA-256 is e95df95d82e8b151047abf359ecd9c853755c59293e19dfcc3907da8fbd8cf89. Dependencies retain their own licenses.

## Hardware results and limits

On Tahoe build 25G342, the 0.1.1 test loaded but exposed no usable panel profile. The panel properties were valid later in the boot. The exact cause of the failed match remains unknown. Version 0.1.2 moves hardware validation to client open. The Intel build resolved 294 kernel imports and five Lilu imports. With XeGfx 0.3.8 and XeGfxAccel 0.9.12, it passed the panel identity checks and three runs of 40 fallback waits. Live sleep and wake remain unverified.

The private HasVK rendering test ran four 120-frame trials at 2560 × 1600. An unprivileged reader compared every pixel of each shared surface. The pooled median frame-start interval after warm-up fell from 33.428 ms to 17.790 ms with the updated producer. The comparison used the same loaded timing service. A separate M5 control checked 132 frames through Mesa KosmicKrisp and CoreVideo. Both tests were offscreen. WindowServer presentation through XeGfx remains unverified.
