// SPDX-License-Identifier: MIT
use std::{collections::BTreeSet, env, fs};

fn parse(text: &str, strict: bool, stale: bool) -> [[usize; 4]; 4] {
    let mut lines = text.lines();
    let mut missing = [[0; 4]; 4];
    for (kind, counts) in missing.iter_mut().enumerate() {
        for slot in [0, 2] {
            for (mode, flags) in [0, 1, 4, 5].iter().enumerate() {
                assert_eq!(lines.next().unwrap(), format!("MUTABLE kind={kind} slot={slot} flags={flags}"));
                let ids: [u32; 3] = std::array::from_fn(|_| {
                    lines.next().unwrap().strip_prefix("RES_ALLOC ").unwrap()
                        .strip_suffix(" address=0").unwrap().parse().unwrap()
                });
                assert!(!ids.contains(&0) && BTreeSet::from(ids).len() == 3);
                for source in 0..=mode % 2 {
                    let mut handles = BTreeSet::new();
                    let list = lines.next().unwrap().strip_prefix("RES_CSD ").unwrap();
                    for raw in list.split(' ') {
                        let n: u32 = raw.parse().unwrap();
                        assert!(n > 0 && handles.insert(n));
                    }
                    assert!(handles.contains(&ids[2]), "missing result");
                    assert_eq!(handles.contains(&ids[1 - source]), stale && mode >= 2,
                               "unexpected allocation set");
                    if !handles.contains(&ids[source]) {
                        assert!(!strict, "missing input");
                        counts[mode] += 1;
                    }
                }
                assert_eq!(lines.next(), Some("MUTABLE_END"));
            }
        }
    }
    assert_eq!(lines.next(), Some("MUTABLE_END pipelines=32 submissions=48"));
    assert!(lines.next().is_none());
    missing
}

fn main() {
    let args: Vec<_> = env::args().collect();
    assert_eq!(args.len(), 4);
    let original = parse(&fs::read_to_string(&args[1]).unwrap(), false, false);
    println!("CONTROL missing={original:?}");
    assert_eq!(original, [[2, 4, 2, 4], [2, 4, 2, 4], [2, 4, 2, 4], [0, 4, 2, 4]]);
    let retained = fs::read_to_string(&args[2]).unwrap();
    assert_eq!(parse(&retained, true, true), [[0; 4]; 4]);
    println!("INTERMEDIATE stale_direct=16 stale_template=8");
    let log = fs::read_to_string(&args[3]).unwrap();
    assert_eq!(parse(&log, true, false), [[0; 4]; 4]);
    let rows: Vec<_> = log.lines().collect();
    let mut refused = 0;
    std::panic::set_hook(Box::new(|_| {}));
    for (i, row) in rows.iter().enumerate() {
        if let Some(list) = row.strip_prefix("RES_CSD ") {
            let n = usize::from(rows[i-1].starts_with("RES_CSD "));
            let id = |index: usize| rows[i - n - 3 + index].split(' ').nth(1).unwrap();
            let omit = |key| format!("RES_CSD {}", list.split(' ')
                .filter(|v| *v != key).collect::<Vec<_>>().join(" "));
            for bad in [omit(id(n)), omit(id(2)), format!("{row} {}", id(1-n)),
                        format!("{row} {}", id(n)), format!("{row} 0"), String::new()] {
                let mut trial = rows.clone();
                trial[i] = &bad;
                assert!(std::panic::catch_unwind(|| parse(&trial.join("\n"), true, false)).is_err());
                refused += 1;
            }
        }
    }
    assert_eq!(refused, 288);
    println!("MUTABLE_PASS jobs=48 negative={refused}");
}
