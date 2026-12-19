# VideoCore VII half extraction

Run the host comparison from the Command OS root on macOS. It checks the
Deckard source archive by SHA-256, extracts a private copy, then tests stock
Mesa, the constant-shift guard and the additional 7.1 signed-shift fold.
The installed GPU driver and build selection stay unchanged.

```sh
mkdir -p work
rustc --edition 2021 components/mesa/videocore-vii/verify.rs -o work/verify-vc7
work/verify-vc7
```

Supply `work/mesa27/deckard-mesa-4e819fca.tar.gz`. Mesa's header generators
use the system Python with PyYAML and Mako. Set `VC7_MAKO` to the directory
containing Mako and MarkupSafe if installed separately. The verifier prints
its private work directory and restores the source after each run.

The recovered test used uniform 2 for a data word even though its interpreter
read that slot as a dynamic shift. It failed at the shared signed-input check.
Both fixtures now use the same word slot outside the 32 shift slots.
The independent expected values and mismatch counts are unchanged.

On December 19 the optimized and ASan/UBSan runs each reproduced 1,860
stock mismatches in 5,760 blocks. Both patched builds recorded zero.
The shared signed-input check covered 262,144 words per patched build.
The final survey checked 8,000 paired instructions. Six selectors remain
unresolved. These are host compiler and encoding tests. Device execution
and performance remain open.
