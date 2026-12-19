# Bounded V3DV image copies

Apply [0008](../../patches/0008-v3dv-transfer-windows.patch) after 0003 through 0007 on the Mesa 5040b58efe source used in [the preceding test](secondary.md). The Pi supports a larger texture dimension than its renderable framebuffer dimension. A shader copy into a narrow R8 plane uses up to two windows with local destination coordinates. Move the source only by the amount already copied. Keep the original raster pitch or advance in whole linear tiles. The separate binding offset correction counts the linear source memory base once. Preserve the existing diagnostics for unrelated large jobs.

## ARM64 replay

[Input](copy-windows.tsv) is a numeric fixture for the 16 four-by-8192 cases in [Khronos YCbCr copy tests](https://github.com/KhronosGroup/VK-GL-CTS/blob/bd3cef040530c66b56a7ad0dbb4d853e44588d5b/external/vulkancts/modules/vulkan/ycbcr/vktYCbCrCopyTests.cpp). Ordinal is one-based within fraction 1. Copy index is zero-based. Ten of 160 destination rectangles exceeded 7680 by offset plus extent. Only one raw extent did. All ten were in plane zero.

Use the exact patched v3dv_meta_copy.c with SHA-256 ad84a1608f6666685e3bbdb99c8706bb09090aef2c9f7daf4221080a4b7ddaf1. Extract lines 1931–2090 inclusive to window.inc and 2969–2978 to failure.inc in a private include directory. Check their SHA-256 values f70f3bf6077b3e348c8d989916cfdaa73b4735f78c0133de164003930b8fc0ac and 4d6229204d45463e6db4f2db98dd9afabb5ff78b790bf9b373fc6c3d7f9057d0. Build [copy-windows.cpp](copy-windows.cpp) in GNU C++20 using the same defines and include paths as that C object. Link with the V3DV objects and libraries from the same driver build, omitting shared output, soname and the version script. Run with the TSV path as the only argument.

The test uses real image layout, object registration and EndCommandBuffer. It replaces GPU draw recording with source and destination address checks, including untouched neighbors. Repeated runs must produce 560 ownership schedules, both render-pass lifetimes checked, 103205 replayed texels, 2320 total cases including 240 injected failures and a maximum end of 4096. The standalone counts do not measure device speed.

## Hardware result

The [127 selectors](copy-windows.txt) include all 63 previous cases and 64 YCbCr transfers in four orientations and sizes. With the private 68413d19 build, all 127 passed VK-GL-CTS 1.4.7.2 on Pi 5 V3D 7.1.10.2. Client stderr was empty. The prior ten size diagnostics disappeared. Test report SHA-256 58e85a003ba486cf7da66e0bef7c2b181bd39d4dc5e686a6b4b53fb56b4f60c5. These cases establish focused regression coverage only. Restart complete group accounting for this binary.
