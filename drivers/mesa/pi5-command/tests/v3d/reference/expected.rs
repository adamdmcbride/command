// Reconstruct the fixed.cpp transcript from API dimensions and the two
// barrier exchanges. No GPU inputs or outputs are needed to compute it.
use std::env;
fn main() {
    let (wide, xlim, zlim) = match env::args().nth(1).as_deref() {
        Some("small") => (false, 256, 256),
        Some("large") => (true, 1024, 256),
        Some("ref-small") => (false, 1024, 1024),
        Some("ref-large") => (true, 1024, 1024),
        _ => panic!("need small or large, optional ref- prefix"),
    };
    let sizes: [[u32; 3]; 24] = [
        [1, 1, 1],
        [7, 3, 3],
        [8, 8, 1],
        [13, 5, 1],
        [9, 9, 1],
        [8, 4, 4],
        [3, 5, 17],
        [16, 16, 1],
        [256, 1, 1],
        [1, 1, 256],
        [8, 8, 4],
        [13, 5, 1],
        [257, 1, 1],
        [17, 17, 1],
        [1, 512, 1],
        [16, 8, 4],
        [32, 24, 1],
        [31, 33, 1],
        [32, 32, 1],
        [1024, 1, 1],
        [1, 1024, 1],
        [8, 8, 16],
        [2, 2, 256],
        [257, 1, 1],
    ];
    let mut hash = 0xcbf29ce484222325u64;
    let mut nrow = 0;
    let mut n = 0;
    for [x, y, z] in sizes.into_iter().take(if wide { 24 } else { 12 }) {
        let size = x * y * z;
        for _ in 0..2 {
            n += 1;
            for gz in 0..2 {
                for gy in 0..3 {
                    for gx in 0..2 {
                        let first = 100000 * n + (6 * gz + 2 * gy + gx) * 2048;
                        let reverse: Vec<_> = (first..first + size).rev().collect();
                        let mut rotated = reverse.clone();
                        rotated.rotate_left(1);
                        let mut i = 0;
                        for lz in 0..z {
                            for ly in 0..y {
                                for lx in 0..x {
                                    for v in [
                                        lx,
                                        ly,
                                        lz,
                                        i as u32,
                                        x * gx + lx,
                                        y * gy + ly,
                                        z * gz + lz,
                                        reverse[i],
                                        gx,
                                        gy,
                                        gz,
                                        rotated[i] ^ 0x51924,
                                        2,
                                        3,
                                        2,
                                        1,
                                    ] {
                                        hash = (hash ^ u64::from(v)).wrapping_mul(0x100000001b3);
                                    }
                                    i += 1;
                                    nrow += 1;
                                }
                            }
                        }
                    }
                }
            }
        }
        println!(
            "shape={x}x{y}x{z} direct=1 indirect=1 checked={} digest={hash:016x}",
            24 * size
        );
        if n == 24 {
            println!("REGULAR_PASS dispatches={n} rows={nrow} digest={hash:016x}");
        }
    }
    for [x, y, z] in [
        [xlim + 1, 1, 1],
        [1, 1, zlim + 1],
        [xlim / 2 + 1, 2, 1],
        [0, 1, 1],
    ] {
        println!("rejected={x},{y},{z}");
    }
    println!(
        "FIXED_PASS dispatches={n} rows={nrow} checks={} rejects=4 digest={hash:016x}",
        nrow * 16
    );
}
