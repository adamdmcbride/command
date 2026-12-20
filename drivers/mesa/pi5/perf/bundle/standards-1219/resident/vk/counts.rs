// SPDX-License-Identifier: MIT
//! Read the isolated CSD observer's stdout. No command submissions by this reader.
use std::{collections::BTreeSet, env, fs};

fn alloc(line: &str) -> u32 {
    let number = line.strip_prefix("RES_ALLOC ").unwrap().strip_suffix(" address=0").unwrap();
    let handle = number.parse().unwrap();
    assert_ne!(handle, 0);
    handle
}

fn main() {
    let text = fs::read_to_string(env::args().nth(1).unwrap()).unwrap();
    let mut lines = text.lines();
    assert_eq!(lines.next(), Some("SPLIT_BEGIN"));
    for slot in [0, 0, 2, 2] {
        for skip in [0, 1] {
            assert_eq!(lines.next().unwrap(), format!("SLOT index={slot} skip={skip}"));
            assert_eq!(lines.next(), Some("RES_BEGIN image=13 sampler=0"));
            let a = alloc(lines.next().unwrap());
            let b = alloc(lines.next().unwrap());
            let output = alloc(lines.next().unwrap());
            let count = alloc(lines.next().unwrap());
            assert_eq!(BTreeSet::from([a, b, output, count]).len(), 4);
            assert_eq!(lines.next().unwrap(), format!("RES_OUTER {count}"));
            let mut handles = BTreeSet::new();
            let list = lines.next().unwrap().strip_prefix("RES_CSD ").unwrap();
            for token in list.split(' ') {
                let value: u32 = token.parse().unwrap();
                assert!(value != 0 && handles.insert(value));
            }
            assert!(handles.contains(&output));
            assert!(!handles.contains(&count));
            assert!(!handles.contains(&a));
            assert_eq!(handles.contains(&b), skip == 0);
            assert_eq!(lines.next(), Some("RES_END"));
        }
    }
    assert_eq!(lines.next(), Some("RES_PASS pipelines=64 mock_submissions=8"));
    assert_eq!(lines.next(), Some("OFFLINE_COMPILE_OK"));
    assert_eq!(lines.next(), None);
    println!("INDIRECT_PASS populated=4 empty=4");
}
