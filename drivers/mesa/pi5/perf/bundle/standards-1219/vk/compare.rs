// SPDX-License-Identifier: MIT
//! Compare the exact QPU text from runtime.cpp. No dispatches or image readback.
use std::{env, fs, path::Path};

fn read(path: &Path, tag: &str) -> Vec<String> {
    let bytes = fs::read_to_string(path.join(format!("{tag}.qpu"))).expect("QPU capture");
    let body = bytes
        .strip_prefix("MESA: error: Unknown DRM_IOCTL_V3D_GET_PARAM 4096\n")
        .unwrap_or(&bytes);
    assert!(body.ends_with("---\n"), "truncated {tag}");
    let code: Vec<_> = body.split_terminator("---\n").map(str::to_owned).collect();
    assert_eq!(code.len(), 16, "{tag}");
    assert!(
        code.iter()
            .all(|s| s.contains("tmu") && !s.contains("MESA:")),
        "{tag}"
    );
    code
}

fn verify(base: &[String], after: &[String]) {
    for i in (0..16).step_by(2) {
        assert!(
            base[i + 1] == after[i + 1],
            "sized control changed in pair {}",
            i / 2
        );
        assert!(
            after[i] == after[i + 1],
            "array length changed code in pair {}",
            i / 2
        );
        if i < 8 {
            assert!(base[i] == base[0], "unexpected original variant {}", i / 2);
            assert!(
                base[i].matches("tmu").count() < after[i].matches("tmu").count(),
                "missing memory operations were not reproduced in pair {}",
                i / 2
            );
        } else {
            assert!(
                base[i] == after[i],
                "update-after-bind regression in pair {}",
                i / 2
            );
        }
    }
}

fn main() {
    let dir = env::args_os().nth(1).expect("usage: compare DIR");
    let root = Path::new(&dir);
    let original = read(root, "original");
    let corrected = read(root, "corrected");
    verify(&original, &corrected);
    assert!(original == read(root, "revert"), "reversal changed code");
    for name in ["check", "all"] {
        assert!(corrected == read(root, name), "different code in {name}");
    }
    println!("QPU_PASS fixed=4 sized_unchanged=8 update_after_bind_unchanged=4 exact_repeat=1 exact_reverse=1 integrated=1");
}

#[test]
fn rejects_any_changed_candidate() {
    let mut before = vec!["tmu tmu".to_owned(); 16];
    let after = before.clone();
    for i in [0, 2, 4, 6] {
        before[i] = "tmu".to_owned();
    }
    verify(&before, &after);
    for i in 0..16 {
        let mut bad = after.clone();
        bad[i].push('!');
        assert!(std::panic::catch_unwind(|| verify(&before, &bad)).is_err());
    }
}
