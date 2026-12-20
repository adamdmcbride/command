// SPDX-License-Identifier: MIT
//! Check the complete observer stream and compare all four binding modes.
use std::{env, fs, path::Path};

fn trace(after: bool, sampled: bool) -> String {
    let empty = "STATIC_MAP slots=0 elements=0\n";

    let mut s = empty.repeat(4);
    s.push_str("PARTIAL_BEGIN\n");
    for i in 0..8 {
        let full = match (sampled, i % 2) {
            (false, _) => "STATIC_MAP slots=3 elements=7\n",
            (true, 0) => "STATIC_MAP slots=1 elements=1\n",
            (true, _) => "STATIC_MAP slots=1 elements=4\n",
        };
        for row in [full, empty, if after { empty } else { full }, empty] {
            s.push_str(row);
        }
    }
    let kind = if sampled { "sample" } else { "partial" };
    let mode = if after { "after" } else { "before" };
    s.push_str(&format!("PARTIAL_PASS mode={kind}-{mode} pipelines=32 comparisons=8 submissions=0\nOFFLINE_COMPILE_OK\n"));
    s
}

fn programs(data: &str) -> Vec<&str> {
    let body = data
        .strip_prefix("MESA: error: Unknown DRM_IOCTL_V3D_GET_PARAM 4096\n")
        .unwrap_or(data);
    if !body.ends_with("---\n") {
        return vec![];
    }
    body.split_terminator("---\n").collect()
}

fn split_trace(after: bool, change_image: bool) -> String {
    let mut s = "SPLIT_MAP image=0 sampler=0\n".repeat(4);
    s.push_str("SPLIT_BEGIN\n");
    for image in [1, 4] {
        for sampler in [1, 4] {
            let slots = |m, change| [m, 0, if after && change { 0 } else { m }, 0];
            for a in slots(image, change_image) {
                for b in slots(sampler, true) {
                    s.push_str(&format!("SPLIT_MAP image={a} sampler={b}\n"));
                }
            }
        }
    }
    s.push_str("SPLIT_PASS pipelines=64 submissions=0\nOFFLINE_COMPILE_OK\n");
    s
}

fn split_compare(before: &str, after: &str, change_image: bool) -> bool {
    let a = programs(before);
    let b = programs(after);
    if a.len() != 64 || b.len() != 64 {
        return false;
    }
    // Compare every mode with the unmodified driver's four independent controls.
    a.chunks_exact(16).zip(b.chunks_exact(16)).all(|(x, y)| {
        let refs = [x[0], x[1], x[4], x[5]];
        refs.iter().enumerate().all(|(i, p)| {
            p.contains("tmu") && !p.contains("MESA:") && !refs[..i].contains(p)
        }) && (0..16).all(|i| {
            let image = i / 4;
            let sampler = i % 4;
            let old = 2 * (image % 2) + sampler % 2;
            let img = if change_image { usize::from(image != 0) } else { image % 2 };
            let new = 2 * img + usize::from(sampler != 0);
            x[i] == refs[old] && y[i] == refs[new]
        })
    })
}

fn compare(before: &str, after: &str) -> bool {
    let a = programs(before);
    let b = programs(after);
    if a.len() != 32 || b.len() != 32 {
        return false;
    }
    a.chunks_exact(4).zip(b.chunks_exact(4)).all(|(x, y)| {
        x[0] != x[1]
            && x[..2]
                .iter()
                .all(|s| s.contains("tmu") && !s.contains("MESA:"))
            && x[2] == x[0]
            && x[3] == x[1]
            && y == [x[0], x[1], x[1], x[1]]
    })
}

fn main() {
    let dir = env::args_os().nth(1).expect("usage: maps RESULT_DIR");
    let read = |name: &str| fs::read_to_string(Path::new(&dir).join(name)).expect(name);
    let (sampled, separate, experimental) = match env::args().nth(2).as_deref() {
        Some("sample") => (true, false, false),
        Some("split") => (false, true, false),
        Some("experimental") => (false, true, true),
        None => (false, false, false),
        _ => panic!("usage: maps RESULT_DIR [sample|split|experimental]"),
    };
    let base = read("baseline.code");
    let fixed = read("clean.code");
    if separate {
        assert_eq!(read("recorded.map"), split_trace(false, experimental));
        assert_eq!(read("revised.map"), split_trace(true, experimental));
        assert!(split_compare(&base, &fixed, experimental));
    } else {
        assert_eq!(read("recorded.map"), trace(false, sampled));
        assert_eq!(read("revised.map"), trace(true, sampled));
        assert!(compare(&base, &fixed));
    }
    for name in ["recorded.code", "reverse.code"] {
        assert!(read(name) == base, "{name}");
    }
    for name in ["revised.code", "repeated.code"] {
        assert!(read(name) == fixed, "{name}");
    }
    let (changed, unchanged) = if experimental { (28, 36) } else if separate { (16, 48) } else { (8, 24) };
    println!("MAPS_PASS startup_per_capture=4 changed={changed} unchanged={unchanged} reverse=1 repeat=1 submissions=0");
}

#[test]
fn reject_any_changed_candidate_program() {
    let before = "tmu1---\ntmu2---\ntmu1---\ntmu2---\n".repeat(8);
    let after = "tmu1---\ntmu2---\ntmu2---\ntmu2---\n".repeat(8);
    assert!(compare(&before, &after));
    assert!(!compare(&before, &before));
    assert!(!compare(&before, after.trim_end()));
    for i in 0..32 {
        let mut bad = after.clone();
        bad.insert(i * 8, '!');
        assert!(!compare(&before, &bad));
    }
}

#[test]
fn reject_split_program_mixups() {
    let make = |keys: &[u8]| -> String {
        keys.iter()
            .map(|k| format!("tmu{k}---\n"))
            .collect::<String>()
            .repeat(4)
    };
    let before = make(&[0, 1, 0, 1, 2, 3, 2, 3, 0, 1, 0, 1, 2, 3, 2, 3]);
    let after = make(&[0, 1, 1, 1, 2, 3, 3, 3, 2, 3, 3, 3, 2, 3, 3, 3]);
    let sampler = make(&[0, 1, 1, 1, 2, 3, 3, 3, 0, 1, 1, 1, 2, 3, 3, 3]);
    assert!(split_compare(&before, &sampler, false));
    assert!(!split_compare(&before, &sampler, true));
    assert!(!split_compare(&before, &after, false));
    assert!(split_compare(&before, &after, true));
    assert!(!split_compare(&before, &before, true));
    assert!(!split_compare(&before, after.trim_end(), true));
    assert!(!split_compare(&before.replace("tmu2", "tmu1"), &after.replace("tmu2", "tmu1"), true));
    for i in 0..64 {
        let mut bad = after.clone();
        bad.insert(i * 8, '!');
        assert!(!split_compare(&before, &bad, true));
        let mut bad = before.clone();
        bad.insert(i * 8, '!');
        assert!(!split_compare(&bad, &after, true));
    }
}
