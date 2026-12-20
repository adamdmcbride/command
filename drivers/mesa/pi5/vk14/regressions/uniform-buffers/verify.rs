// SPDX-License-Identifier: MIT
use std::{env, fs, path::Path};

fn read(root: &Path, arm: &str, mode: &str, slots: usize) -> Vec<String> {
    let name = root.join(format!("{arm}.{mode}.{slots}.err"));
    let text = fs::read_to_string(&name).unwrap();
    let mut rows = Vec::new();
    for line in text.lines() {
        if line == "MESA: error: Unknown DRM_IOCTL_V3D_GET_PARAM 4096" {
            continue;
        }
        let mut fields = line.split_ascii_whitespace();
        assert_eq!(fields.next(), Some("JOB"), "{name:?}");
        let n: usize = fields.next().unwrap().parse().unwrap();
        let expected = match mode {
            "alias" => slots.min(2),
            "images" => slots + 1, // one descriptor state BO
            "shared" => 4,         // destination, shared buffer, image, descriptor state
            "unique" => slots,
            _ => unreachable!(),
        };
        assert_eq!(n, expected + 2, "{name:?}");
        let mut prev = None;
        for _ in 0..n {
            let id: u32 = fields.next().unwrap().parse().unwrap();
            assert!(prev.map_or(true, |p| p < id));
            prev = Some(id);
        }
        assert_eq!(fields.next(), Some("WORDS"));
        let count: usize = fields.next().unwrap().parse().unwrap();
        let sampled = matches!(mode, "images" | "shared");
        assert_eq!(count, slots + 1 + if sampled { 8 } else { 0 }, "{name:?}");
        // In this fixture only the push index can be below a page.
        let mut index = None;
        for _ in 0..count {
            let word = fields.next().unwrap();
            assert_eq!(word.len(), 8);
            let value = u32::from_str_radix(word, 16).unwrap();
            if value < 4096 {
                assert!(index.replace(value).is_none(), "{name:?}");
            }
        }
        assert!(fields.next().is_none());
        assert_eq!(index, Some((rows.len() % 64) as u32), "{name:?}");
        rows.push(line.to_owned());
    }
    assert_eq!(rows.len(), 2 * 64, "{name:?}");
    let expected = format!("RECORDED mode={mode} count=64 resets=2 submissions=0\n");
    assert_eq!(
        fs::read_to_string(name.with_extension("out")).unwrap(),
        expected
    );
    rows
}
fn main() {
    let root = env::args_os().nth(1).unwrap();
    let path = Path::new(&root);
    let mut verified = 0;
    for slots in [1, 2, 4, 8, 16] {
        for mode in ["alias", "unique", "images", "shared"] {
            if matches!(mode, "images" | "shared") && slots != 16 {
                continue;
            }
            let prior = read(path, "prior", mode, slots);
            for arm in ["fixed", "reverted", "repeat"] {
                let other = read(path, arm, mode, slots);
                for (i, (a, b)) in prior.iter().zip(&other).enumerate() {
                    assert_eq!(a, b, "{arm} {mode} {slots} row {i}");
                    verified += 1;
                }
            }
        }
    }
    println!("UNIFORMS_OK comparisons={verified}");
}
