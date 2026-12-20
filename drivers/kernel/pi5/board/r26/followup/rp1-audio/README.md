# RP1 I²S clock search

This is an optional Rust experiment for the Command Pi 5 kernel. The source
of `drivers/clk/clk-rp1.c` on M5 was identical in r26 and r28,
SHA-256 `c23f3c7c1c36f5b2df94cb368ba914352a8810e5f10921d0c8a40c084c977cf5`.
Both configurations have Rust and the built-in RP1 clock driver. The new
Kconfig option defaults off. No board package, selected kernel or installed
clock settings change.

## Why the result is the same

For a positive target frequency and primary divider p, the stock search
accepts the first clock divider c in 1 through 256 for which
`target * p * c >= 16 * oscillator`. That c is exactly
`ceil(ceil(16 * oscillator / target) / p)`. Compute the inner ceiling once.
Keep the first pair with the least product. A larger primary cannot beat
that product once the primary alone has reached it. The smallest attainable
product cannot be below the inner ceiling. Both conditions permit early exit.
The original C driver still computes all 24-bit fractional rounding and
applies the strict 2.4 GHz ceiling. A pair exactly at the ceiling preserves
its divider outputs and returns zero rate as before. Requests above the
ceiling are refused before multiplication.

## Isolated reproduction

Use an empty directory containing copies of this folder's files and a
`base/drivers/clk` directory with the pinned clock source, Kconfig and
Makefile. On AArch64 Linux with Rust 1.85 and GCC 14 or compatible tools:

```sh
set -eu
echo 'c23f3c7c1c36f5b2df94cb368ba914352a8810e5f10921d0c8a40c084c977cf5  base/drivers/clk/clk-rp1.c' | sha256sum -c -
cp -R base changed
git apply --check --whitespace=error-all --directory=changed wiring.patch
git apply --whitespace=error-all --directory=changed wiring.patch
sed -n '/^static unsigned long calc_core_pll_rate(/,/^}/p' base/drivers/clk/clk-rp1.c > original.inc
sed -n '/^struct rp1_audio_dividers {/,/^command_rp1_audio_dividers.*;$/p' changed/drivers/clk/clk-rp1.c > revised.inc
sed -n '/^static unsigned long calc_core_pll_rate(/,/^}/p' changed/drivers/clk/clk-rp1.c >> revised.inc
rustc --edition=2021 --crate-type=lib -C panic=abort -O -Dwarnings --emit=obj rp1_audio.rs -o rp1_audio.o
test -z "$(nm -u rp1_audio.o)"
c++ -O2 -std=c++17 compare.cpp -o disabled
c++ -O2 -std=c++17 -DCONFIG_COMMAND_RP1_AUDIO_DIVIDERS compare.cpp rp1_audio.o -o enabled
./disabled > disabled.out
./enabled > enabled.out
cmp disabled.out enabled.out
rustc --edition=2021 --crate-type=lib -C panic=abort -C overflow-checks=on -O -Dwarnings --emit=obj rp1_audio.rs -o checked.o
test -z "$(nm -u checked.o)"
c++ -O2 -std=c++17 -DCONFIG_COMMAND_RP1_AUDIO_DIVIDERS compare.cpp checked.o -o checked
./checked > checked.out
cmp enabled.out checked.out
git apply -R --directory=changed wiring.patch
diff -r base changed
```

The C++ test substitutes the oscillator read. It checks the three integer
frequencies around the lower and upper boundary of every pair, both divider
outputs, null outputs and common sample-rate families. The 50 MHz input
comes from `bcm2712-rpi-5-b-base.dtsi`. The 40 MHz input is synthetic.

A future kernel build needs both the patch and `rp1_audio.rs` copied into
`drivers/clk/` with `CONFIG_COMMAND_RP1_AUDIO_DIVIDERS=y`. Check Kbuild,
the selected parent, measured bit clock, startup time, rate changes and
underruns on an I²S endpoint before promotion. Fewer divider candidates do
not establish lower latency or faster steady-state playback.

## M5 verification on 2026-12-20

On Linux ARM64, the unchanged, Rust-enabled and overflow-checked builds
agreed on 26,554 frequency/oscillator combinations including 16 zero-rate
results. Both Rust objects had no undefined symbols. The optimized object
contained 288 bytes of text and read-only data by GNU size. A separate
freestanding GCC build of the extracted C adapter linked with the Rust
object with no undefined symbols. The original Kconfig, Makefile and
driver file were restored byte-for-byte in a reverse-application check.

| 50 MHz oscillator, 64 bit clocks per frame | Old candidate checks | New upper bound | Selected primary and clock | Rounded core Hz |
| --- | ---: | ---: | ---: | ---: |
| 44.1 kHz | 753 | 24 | 2 × 142 | 801561600 |
| 48 kHz | 696 | 24 | 3 × 87 | 801791999 |

The comparison counts pairs in the original loop. They are not cycles.
Early object checks caught Rust panic imports for division and multiplication.
The final version uses nonzero divisors and checked products. Only the
isolated calculations and linkage ran. Kernel build, boot and audio
measurements remain outstanding.
