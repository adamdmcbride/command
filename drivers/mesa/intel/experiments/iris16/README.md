# Iris test patches from the Intel Mac (iris57-iris66, avxi)

Diagnostic and trial patches for the Intel Haswell Iris/crocus driver, used in the iris16 hardware runs on the Intel
MacBook. Until 2026-12-19 they existed only in that machine's `~/command-hardware-test/iris16` and one gathered copy on
the M5. Copied here byte-identical (checked against the Intel Mac). Most are trace, readback and timeline probes, not
patches meant to ship; anything that proved out is in `../../gl`, `../../vulkan` or `../../shared`.
