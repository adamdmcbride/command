# Host memory imports on Haswell

This helper uses the Vulkan headers and C++17. It has no Vulkan loader dependency. Use it with one private provider in a process. Only the kernel knows the global page budget.

```sh
cmake -S . -B build -DVULKAN_HEADERS=/path/to/Vulkan-Headers/include
cmake --build build
ctest --test-dir build --output-on-failure
```

1. Query the optional host extension with `xeHostAlignment`. Enable it at device creation only if supported. Resolve the entry point and check host pointer memory types, writability, requested length and alignment before binding. Check the image with `xeLinearImage`, then confirm actual row pitch, offset, allocation size and memory type before aliasing the buffer. This helper covers one linear 2D image with one sample, layer and mip level.
2. Start a synchronous request with `xeRequest` while holding the IOSurface lock. The four-slot admission check limits each allocation to 4,096 4 KiB pages. Any overlap, fifth concurrent request, or nested request is refused. An application may defer the frame or use its normal staging path. An individual driver can still refuse a reservation.
3. The provider checks `xeMatches` on the creating thread. Only after a successful bind should it call `xeImported`. Pair each successful request with exactly one `xeFinish` even if creation fails. Failure rolls back an unbound reservation. A copied buffer cannot satisfy a direct-write benchmark.
4. Keep the original backing alive. Use [ImportLease](../import-lease.hpp) for fence and consumer acknowledgements. Call `xeRetire` exactly once from the owning allocation's destruction path after releasing GPU memory. Do not use a late consumer callback to retire an address, since addresses may be reused.

On a MacBookPro11,1 with XeGfx 0.3.10, eight full-size imports originally failed on first use of the fifth target. Each 2560 × 1600 BGRA surface uses 4,000 pages, and the test kernel allows 16,384 pages total. With admission control two runs each rejected the extra request before submission and verified all 1,472 images across four targets. This was an offscreen Metal test. The separate CMake tests also cover empty dimensions and do not require a GPU.
