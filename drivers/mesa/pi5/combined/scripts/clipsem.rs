// SPDX-License-Identifier: MIT
use std::fs;
fn main() {
    let run = std::env::var("TRACE").unwrap();
    let load = |s: &str| fs::read_to_string(format!("{run}/{s}")).unwrap();
    let one = load("finalbuild-clip.1.out");
    assert!(load("finalbuild-clip.2.out") == one);
    let mut lines = one.lines();
    let mut records = 0;
    for folded in [0, 1] {
        for start in 0..8 {
            for width in [1, 3, 17, 32] {
                for patch in 0..4 {
                    for v in 0..width {
                        let raw = lines.next().unwrap();
                        let key = format!("CLIP {folded} {start} {width} {patch} {v} ");
                        let words: Vec<usize> = raw
                            .strip_prefix(&key)
                            .unwrap()
                            .split_whitespace()
                            .map(|x| x.parse().unwrap())
                            .collect();
                        assert_eq!(words.len(), 6);
                        let mut memory = (0..4)
                            .flat_map(|_| {
                                let fixed = vec![None; 12];
                                let vertices = (0..width).flat_map(|p| {
                                    (0..16).map(move |n| {
                                        if (4..12).contains(&n) {
                                            Some((p, n - 4))
                                        } else {
                                            None
                                        }
                                    })
                                });
                                fixed.into_iter().chain(vertices)
                            })
                            .collect::<Vec<_>>();
                        // Check independent array ordering, including the highest component.
                        for (j, delta) in [0, 3, 6].into_iter().enumerate() {
                            let channel = (start + delta) % 8;
                            let count = memory.len() / 4;
                            for address in [words[j], words[j + 3]] {
                                assert_eq!(address % 4, 0);
                                let at = address / 4;
                                assert_eq!(at / count, patch);
                                assert_eq!(memory[at], Some((v, channel)));
                            }
                            assert_eq!(words[j], words[j + 3]);
                            memory[words[j] / 4] = None;
                        }
                        records += 1;
                    }
                }
            }
        }
    }
    assert_eq!(records, 3392);
    assert_eq!(lines.next(), Some("END rows=3392 rejects=256 hardware=0"));
    assert_eq!(lines.next(), None);
    for n in [1, 2] {
        assert!(load(&format!("finalbuild-clip.{n}.err")).is_empty());
    }
    println!("CLIP_SEMANTICS_PASS records={records}");
}
