// SPDX-License-Identifier: MIT
// Trace-only verifier. The shader binds both views on every dispatch.
// TABLE 1 is an instrumentation marker, not a BO identity.
use std::{collections::BTreeSet, env, fs};
const HEADER: &str = "DEVICE name=V3D 7.1.10.2 vendor=14e4 api=1.4.370 driver=109457507";
fn handle(s: &str) -> Option<u32> {
    let value = s.parse::<u32>().ok()?;
    (value > 0 && value.to_string() == s).then_some(value)
}
fn verify(text: &str) -> Option<usize> {
    if !text.ends_with('\n') {
        return None;
    }
    let mut lines = text.split_terminator('\n').peekable();
    if lines.next()? != HEADER {
        return None;
    }
    let mut buffers = BTreeSet::new();
    for _ in 0..3 {
        let id = handle(
            lines
                .next()?
                .strip_prefix("RES_ALLOC ")?
                .strip_suffix(" address=0")?,
        )?;
        if !buffers.insert(id) {
            return None;
        }
    }
    let mut total = 0;
    for _ in 0..10 {
        let mut tables = 0;
        while lines.peek() == Some(&"TABLE 1") {
            lines.next();
            tables += 1;
        }
        if tables == 0 || tables % 16 != 0 || (total > 0 && tables * 10 != total) {
            return None;
        }
        total = tables * 10;
        for _ in 0..16 {
            let mut seen = BTreeSet::new();
            for id in lines.next()?.strip_prefix("RES_CSD ")?.split(' ') {
                if !seen.insert(handle(id)?) {
                    return None;
                }
            }
            if !buffers.is_subset(&seen) || seen.len() != 6 {
                return None;
            }
        }
    }
    (lines.next()? == "SHIM_RECORD_ONLY" && lines.next().is_none()).then_some(total)
}
fn main() {
    let text = fs::read_to_string(env::args_os().nth(1).unwrap()).unwrap();
    let tables = verify(&text).expect("dynamic texel trace refused");
    println!("HANDLES_OK jobs=160 inputs=2 output=1 table_reads={tables}");
}
#[test]
fn faults() {
    let mut txt =
        format!("{HEADER}\nRES_ALLOC 8 address=0\nRES_ALLOC 9 address=0\nRES_ALLOC 10 address=0\n");
    for _ in 0..10 {
        txt.push_str(&"TABLE 1\n".repeat(16));
        for id in 13..29 {
            txt.push_str(&format!("RES_CSD 8 9 10 11 12 {id}\n"));
        }
    }
    txt.push_str("SHIM_RECORD_ONLY\n");
    assert_eq!(verify(&txt), Some(160));
    for s in ["8", "9", "10"] {
        let record = "RES_CSD 8 9 10 11 12 13";
        assert_eq!(
            verify(&txt.replacen(record, &record.replacen(s, "41", 1), 1)),
            None
        );
    }
    for (a, b) in [
        ("8 9", "8 8"),
        ("TABLE 1\n", ""),
        ("RES_CSD", "RES_CSD 1"),
        ("SHIM_RECORD_ONLY", "TEXEL_PASS"),
    ] {
        assert!(verify(&txt.replacen(a, b, 1)).is_none());
    }
}
