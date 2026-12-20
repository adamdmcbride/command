// SPDX-License-Identifier: GPL-2.0
//! Bounded divisor search for the RP1 I2S PLL. Only the search changes.
#![no_std]

const PRIMARY: [u8; 24] = [
    2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 15, 16, 18, 20, 21, 24, 25, 28, 30, 35, 36, 42, 49,
];

/// Zeroes mean no valid pair. The driver keeps its original default divisors.
#[repr(C)]
pub struct Dividers {
    primary: u32,
    clock: u32,
}

/// Select the first minimum-product pair within the PLL's limits, in Hz.
#[unsafe(no_mangle)]
pub extern "C" fn command_rp1_audio_dividers(target: u64, minimum: u64, maximum: u64) -> Dividers {
    let mut best = Dividers {
        primary: 0,
        clock: 0,
    };
    if target > maximum || minimum == 0 || minimum > maximum || maximum > u32::MAX as u64 {
        return best;
    }

    // For a given primary the first feasible clock is ceil(min / (target * primary)).
    // Round up in two stages to divide by the variable 64-bit target only once.
    let Some(denominator) = core::num::NonZeroU64::new(target) else {
        return best;
    };
    let need_minus_one = ((minimum - 1) / denominator) as u32;
    let mut lowest = 49 * 256 + 1;
    for primary in PRIMARY {
        let primary = u32::from(primary);
        if primary >= lowest {
            break;
        }
        let Some(divisor) = core::num::NonZeroU32::new(primary) else {
            continue;
        };
        let clock_minus_one = need_minus_one / divisor;
        if clock_minus_one >= 256 {
            continue;
        }
        let clock = clock_minus_one + 1;
        let Some(product) = primary.checked_mul(clock) else {
            continue;
        };
        if product < lowest {
            best = Dividers { primary, clock };
            lowest = product;
            if u64::from(product) == u64::from(need_minus_one) + 1 {
                break;
            }
        }
    }
    // Preserve the original equal-to-maximum divider outputs. The C driver
    // still owns the strict upper bound for emitting the rounded frequency.
    match target.checked_mul(u64::from(lowest)) {
        Some(rate) if rate <= maximum => best,
        _ => Dividers {
            primary: 0,
            clock: 0,
        },
    }
}
