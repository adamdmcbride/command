# Gamescope RGB rendering candidate for Pi 5

Valve ships Gamescope 3.16.30-4 in this SteamOS release. Its package pins `ad2763da1c48860f649abfe842a087188dcb6e20`. The original compute layout declares 16 RGB textures, 16 NV12 textures and four color lookup textures. The physical Pi exposes 16 sampled textures and 24 samplers per shader stage. Both upstream linear and FSR1 trials selected V3D and failed to allocate descriptor sets. [Valve source package](https://holo-packages.steamos.cloud/archlinux-deckard-hotfixes/source/gamescope-3.16.30-4.src.tar.gz) · [Native failures](../../receipts/graphics/README.md)

The experimental build has 11 RGB textures and four lookup textures. Eight normal layers, one blur scratch texture and two NIS coefficient textures fit. It omits NV12 import and its sampler layout and refuses requests to allocate native NV12 textures. Both the shader declarations and Vulkan pool and writes use the smaller layout. The first candidate passed descriptor allocation in both physical tests on Valve kernel 7.2. It then failed allocating a flat texture because the headless backend requested display-controller memory. A second candidate limits the private scanout-memory flag to physical sessions. [Candidate diff](0001-pi-rgb-descriptors.patch)

To rebuild, verify the Valve archive SHA-256 `da02127f92965de4d385220df3e267eb8c0c6f38742bfba85d1cbb2a1b84d0dd`, extract it, prepare the pinned repositories and apply the patch. In the native SteamOS ARM 0.5.11 development root run the following. The laboratory build used GCC 15.2.1.

```sh
python3 prepare-source.py "$unpacked/gamescope" "$new_source"
patch -p1 -d "$new_source" < 0001-pi-rgb-descriptors.patch
patch -p1 -d "$new_source" < 0002-use-scanout-memory-only-on-physical-seat.patch
meson setup "$new_source/build" "$new_source" --prefix=/usr --buildtype=release --wrap-mode=nodownload -Denable_tests=false -Denable_zenity=false -Denable_openvr_support=false
ninja -C "$new_source/build" src/gamescope
cc -O2 presentation-client.c -lX11 -o presentation-client
```

Place the private binary as `gamescope-pi-rgb` beside `presentation-client` and `test-present.sh`. Run `test-present.sh /absolute/path/to/new-result` on Command Pi under an ordinary user. Repeat with `FILTER=fsr` and a fresh directory. The private test holds a 320×240 colored X11 surface at a requested 60 updates/s and asks for the compositor's own 640×480 screen-buffer PNG. A captured file must pass `check-capture.py composed.png`. A successful framebuffer readback in the client alone cannot establish presentation. The headless backend can verify composed pixels and timing. Physical HDMI content requires independent scanout or capture evidence.

The second build ran both filters on the real Pi and reached Xwayland presentation. Both compositor captures failed color-position checks with ordinary DMA-BUF transport and shared-memory transport. The second build remains experimental. [Physical results](../../receipts/graphics/README.md)
