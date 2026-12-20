// SPDX-License-Identifier: MIT
//! Read the isolated CSD observer's stdout. No command submissions by this reader.
use std::{collections::BTreeSet, env, fs};

fn alloc(line: &str) -> u32 {
    let number = line.strip_prefix("RES_ALLOC ").unwrap().strip_suffix(" address=0").unwrap();
    let handle = number.parse().unwrap();
    assert_ne!(handle, 0);
    handle
}

fn measure(text: &str) -> [usize; 4] {
    let mut lines = text.lines();
    assert_eq!(lines.next(), Some("SPLIT_BEGIN"));
    let mut misses = [0; 4];
    for _ in 0..4 {
        // VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT is 4.
        for image in 0..2 {
            for sampler in 0..2 {
                let expected = format!("RES_BEGIN image={} sampler={}", image * 4, sampler * 4);
                assert_eq!(lines.next().unwrap(), expected);
                let pixels = alloc(lines.next().unwrap());
                let output = alloc(lines.next().unwrap());
                assert_ne!(pixels, output);
                let mut handles = BTreeSet::new();
                let list = lines.next().unwrap().strip_prefix("RES_CSD ").unwrap();
                for token in list.split(' ') {
                    let value = token.parse::<u32>().unwrap();
                    assert!(value != 0 && handles.insert(value), "invalid handle list");
                }
                assert!(handles.contains(&output), "missing output buffer");
                if !handles.contains(&pixels) {
                    misses[2 * image + sampler] += 1;
                }
                assert_eq!(lines.next(), Some("RES_END"));
            }
        }
    }
    assert_eq!(lines.next(), Some("RES_PASS pipelines=64 mock_submissions=16"));
    assert_eq!(lines.next(), Some("OFFLINE_COMPILE_OK"));
    assert_eq!(lines.next(), None);
    misses
}

fn main() {
    let mut failed = false;
    for path in env::args().skip(1) {
        let missing = measure(&fs::read_to_string(&path).unwrap());
        println!("{path} missing_image ordinary={} sampler={} image={} both={} output=0 jobs=16",
                 missing[0], missing[1], missing[2], missing[3]);
        failed |= missing != [0; 4];
    }
    if failed || env::args().len() < 2 {
        std::process::exit(1);
    }
}
