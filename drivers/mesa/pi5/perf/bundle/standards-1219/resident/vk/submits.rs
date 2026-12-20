// SPDX-License-Identifier: MIT
//! Read the isolated submission observer's stdout. No command submissions by this reader.
use std::{collections::BTreeSet, env, fs};

fn alloc(line: &str) -> u32 {
    let number = line.strip_prefix("RES_ALLOC ").unwrap().strip_suffix(" address=0").unwrap();
    let handle = number.parse().unwrap();
    assert_ne!(handle, 0);
    handle
}

fn check(text: &str, prefix: &str, summary: &str) {
    let mut lines = text.lines();
    assert_eq!(lines.next(), Some("SPLIT_BEGIN"));
    for _ in 0..4 {
        for image in [1, 5] {
            for sampler in [0, 4] {
                let expected = format!("RES_BEGIN image={image} sampler={sampler}");
                assert_eq!(lines.next().unwrap(), expected);
                let first = alloc(lines.next().unwrap());
                let second = alloc(lines.next().unwrap());
                let output = alloc(lines.next().unwrap());
                assert_eq!(BTreeSet::from([first, second, output]).len(), 3);
                for (current, stale) in [(second, first), (first, second)] {
                    let mut handles = BTreeSet::new();
                    let list = lines.next().unwrap().strip_prefix(prefix).unwrap();
                    for token in list.split(' ') {
                        let value: u32 = token.parse().unwrap();
                        assert!(value != 0 && handles.insert(value), "invalid handle");
                    }
                    assert!(handles.contains(&output));
                    assert!(handles.contains(&current));
                    assert!(!handles.contains(&stale));
                }
                assert_eq!(lines.next(), Some("RES_END"));
            }
        }
    }
    assert_eq!(lines.next(), Some(summary));
    assert_eq!(lines.next(), Some("OFFLINE_COMPILE_OK"));
    assert_eq!(lines.next(), None);
}

fn main() {
    let mut args = env::args().skip(1);
    let (prefix, summary) = match args.next().as_deref() {
        Some("draw") => ("RES_DRAW ", "DRAW_PASS pipelines=16 mock_submissions=32"),
        Some("compute") => ("RES_CSD ", "RES_PASS pipelines=64 mock_submissions=32"),
        _ => panic!("expected draw or compute and a trace file"),
    };
    let text = fs::read_to_string(args.next().unwrap()).unwrap();
    assert!(args.next().is_none());
    check(&text, prefix, summary);
    let lines: Vec<_> = text.lines().collect();
    let mut refused = 0;
    std::panic::set_hook(Box::new(|_| {}));
    for (i, row) in lines.iter().enumerate() {
        if let Some(list) = row.strip_prefix(prefix) {
            let second = usize::from(lines[i - 1].starts_with(prefix));
            let start = i - second;
            let stale = alloc(lines[start - 3 + second]);
            let current = alloc(lines[start - 2 - second]);
            let output = alloc(lines[start - 1]);
            let drop_handle = |value: u32| {
                let left = list.split(' ').filter(|t| t.parse::<u32>().unwrap() != value)
                    .collect::<Vec<_>>().join(" ");
                format!("{prefix}{left}")
            };
            for bad in [
                drop_handle(current),
                drop_handle(output),
                format!("{row} {stale}"),
                format!("{row} {current}"),
                format!("{row} 0"),
                String::new(),
            ] {
                let mut mutated = lines.clone();
                mutated[i] = &bad;
                assert!(std::panic::catch_unwind(|| check(&mutated.join("\n"), prefix, summary)).is_err());
                refused += 1;
            }
        }
    }
    assert_eq!(refused, 192);
    println!("REPLACEMENT_PASS kind={} submits=32 negative={refused}", prefix.trim_end());
}
