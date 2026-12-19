// Exercise the same selector and profile admission code used in a build.
// No player runs in this fixture.
#![allow(dead_code)]
include!("../../launch.rs");
mod desktop {
    use super::{select, sibling, v3};
    use crate::cpu_import::{self as cpu, Spec};
    use std::{
        fs,
        os::unix::fs::{symlink, PermissionsExt},
        path::{Path, PathBuf},
    };
    const ROWS: [(&str, &[&str]); 6] = [
        ("mac", &["portable", "m3", "m5"]),
        ("mac-intel", &["portable", "avx2"]),
        ("windows", &["portable", "avx2"]),
        ("pi", &["portable", "a76"]),
        ("linux", &["portable", "avx2"]),
        ("linux-arm", &["portable", "a76"]),
    ];
    fn sample(target: &str) -> Vec<u8> {
        let mut b = vec![0u8; 64];
        match target {
            "mac" | "mac-intel" => {
                b[..4].copy_from_slice(&[0xcf, 0xfa, 0xed, 0xfe]);
                b[4] = if target == "mac" { 12 } else { 7 };
                b[7] = 1;
                b[8] = if target == "mac" { 0 } else { 3 };
                b[12] = 2;
            }
            "windows" => {
                b.resize(108, 0);
                b[..2].copy_from_slice(b"MZ");
                b[60] = 64;
                b[64..70].copy_from_slice(b"PE\0\0d\x86");
                b[86] = 2;
                b[88] = 11;
                b[89] = 2;
                b[104] = 1;
            }
            "pi" | "linux-arm" | "linux" => {
                let arm = target != "linux";
                let loader: &[u8] = if arm {
                    b"/lib/ld-linux-aarch64.so.1\0"
                } else {
                    b"/lib64/ld-linux-x86-64.so.2\0"
                };
                b.resize(120, 0);
                b[..6].copy_from_slice(b"\x7fELF\x02\x01");
                b[16] = 3;
                b[18] = if arm { 183 } else { 62 };
                b[24] = 1;
                b[32] = 64;
                b[54] = 56;
                b[56] = 1;
                b[64] = 3;
                b[72] = 120;
                b[96] = loader.len() as u8;
                b.extend_from_slice(loader);
            }
            _ => panic!("unexpected target"),
        }
        b
    }

    fn sha(bytes: &[u8]) -> String {
        use sha2::Digest;
        format!("{:x}", sha2::Sha256::digest(bytes))
    }
    fn admit(target: &str, file: &Path, pin: &str, abi: &str) -> bool {
        cpu::imported(
            target,
            Spec {
                profile: "portable",
                path: file,
                sha256: pin,
                abi,
            },
            "6935",
        )
        .is_ok()
    }
    fn scratch(label: &str) -> PathBuf {
        let dir =
            std::env::temp_dir().join(format!("studio-matrix-{label}-{}", std::process::id()));
        fs::create_dir(&dir).unwrap();
        dir
    }
    fn put(path: &Path, bytes: &[u8], mode: u32) {
        use std::io::Write;
        let mut f = fs::OpenOptions::new()
            .create_new(true)
            .write(true)
            .open(path)
            .unwrap();
        f.write_all(bytes).unwrap();
        f.set_permissions(fs::Permissions::from_mode(mode)).unwrap();
    }

    #[test]
    fn cpu_and_fallback() {
        let e = scratch("cpu").join("two words");
        assert!(select(&e, Some("avx2"), false, |_, _| true).is_err());
        let base = sibling(&e, "portable");
        let tuned = sibling(&e, "avx2");
        put(&base, b"baseline", 0o755);
        put(&tuned, b"optimized", 0o755);
        for mask in 0u32..(1 << 18) {
            let bits = std::array::from_fn(|i| (mask & (1u32 << i)) != 0);
            assert_eq!(v3(&bits), mask == (1 << 18) - 1);
        }
        for missing in 0..=18 {
            let bits = std::array::from_fn(|i| i != missing);
            let found = select(&e, v3(&bits).then_some("avx2"), false, |_, _| true).unwrap();
            assert_eq!(&found, if missing == 18 { &tuned } else { &base });
        }
        assert!(select(&e, Some("avx2"), false, |_, _| false).is_err());
        assert!(select(&e, Some("avx2"), true, |_, p| p != "portable").is_err());

        fs::remove_dir_all(e.parent().unwrap()).unwrap();
    }
    #[test]
    fn desktop_pairs() {
        let root = scratch("pairs");
        for (target, roles) in ROWS {
            let source = sample(target);
            assert_eq!(cpu::profiles(target), roles);
            for &role in &roles[1..] {
                for case in [
                    "valid",
                    "disabled",
                    "absent",
                    "empty",
                    "nonexecutable",
                    "link",
                    "wrong-format",
                    "wrong-architecture",
                    "wrong-abi",
                    "wrong-digest",
                    "changed",
                ] {
                    let e = root.join(format!("{target}-{role}-{case}"));
                    let base = sibling(&e, "portable");
                    let opt = sibling(&e, role);
                    put(&base, &source, 0o755);
                    let mut bytes = match case {
                        "empty" => Vec::new(),
                        "wrong-format" => vec![0; source.len()],
                        "wrong-architecture" => match target {
                            "mac" => sample("mac-intel"),
                            "mac-intel" => sample("mac"),
                            "linux" => sample("pi"),
                            "windows" => {
                                let mut b = source.clone();
                                b[68] = 100;
                                b[69] = 170;
                                b
                            }
                            _ => sample("linux"),
                        },
                        _ => source.clone(),
                    };
                    let pin = if case == "wrong-digest" {
                        "0".repeat(64)
                    } else {
                        sha(&bytes)
                    };
                    if case == "changed" {
                        bytes[20] ^= 1;
                    }
                    match case {
                        "absent" => (),
                        "link" => symlink(&base, &opt).unwrap(),
                        _ => put(
                            &opt,
                            &bytes,
                            if case == "nonexecutable" {
                                0o644
                            } else {
                                0o755
                            },
                        ),
                    }
                    let abi = if case == "wrong-abi" { "bad" } else { "6935" };
                    let admitted = admit(target, &opt, &pin, abi);
                    // Windows import has no Unix executable-bit check. The
                    // Unix selector itself still rejects the inert 0644 file.
                    assert_eq!(
                        admitted,
                        matches!(case, "valid" | "disabled")
                            || (target == "windows" && case == "nonexecutable"),
                        "{target} {role} {case}"
                    );
                    let found = select(&e, Some(role), case == "disabled", |path, p| {
                        if p == "portable" {
                            admit(target, path, &sha(&source), "6935")
                        } else {
                            p == role && admitted
                        }
                    })
                    .unwrap();
                    assert_eq!(
                        found,
                        if case == "valid" { opt } else { base },
                        "{target} {role} {case}"
                    );
                }
            }
        }

        fs::remove_dir_all(root).unwrap();
    }
    #[test]
    fn external_matrix() {
        let Some(path) = std::env::var_os("CES_SELECTOR_CASES") else {
            return;
        };
        const FEATURES: [&str; 18] = [
            "avx",
            "avx2",
            "bmi1",
            "bmi2",
            "cmpxchg16b",
            "f16c",
            "fma",
            "fxsr",
            "lzcnt",
            "movbe",
            "popcnt",
            "sse",
            "sse2",
            "sse3",
            "sse4.1",
            "sse4.2",
            "ssse3",
            "xsave",
        ];

        let input: serde_json::Value =
            serde_json::from_reader(fs::File::open(path).unwrap()).unwrap();
        let cases = input["cases"].as_array().unwrap();
        assert!(!cases.is_empty());
        let root = scratch("external");
        for (i, c) in cases.iter().enumerate() {
            let role = c["profile"].as_str().unwrap_or("avx2");
            let target = match role {
                "avx2" => "linux",
                "m3" | "m5" => "mac",
                "a76" => "pi",
                _ => panic!("unknown profile"),
            };
            let e = root.join(i.to_string());
            let base = sibling(&e, "portable");
            let opt = sibling(&e, role);
            let source = sample(target);
            put(&base, &source, 0o755);
            let condition = c["condition"].as_str().unwrap_or("");
            let bytes = match condition {
                "wrong-format" => vec![0; source.len()],
                "wrong-architecture" => sample(match target {
                    "mac" => "mac-intel",
                    "linux" => "pi",
                    _ => "linux",
                }),
                "empty" => vec![],
                "" | "nonexecutable" | "wrong-digest" | "absent" | "disabled" | "wrong-abi" => {
                    source.clone()
                }
                _ => panic!("unknown condition {condition}"),
            };
            if condition != "absent" {
                put(
                    &opt,
                    &bytes,
                    if condition == "nonexecutable" {
                        0o644
                    } else {
                        0o755
                    },
                );
            }
            let pin = if condition == "wrong-digest" {
                "0".repeat(64)
            } else {
                sha(&bytes)
            };
            let abi = if condition == "wrong-abi" {
                "bad"
            } else {
                "6935"
            };
            let bits = FEATURES.map(|f| {
                c["features"]
                    .as_array()
                    .is_some_and(|items| items.iter().any(|item| item == f))
            });
            let cpu = if condition.is_empty() {
                v3(&bits).then_some("avx2")
            } else {
                Some(role)
            };
            let chosen = select(&e, cpu, condition == "disabled", |p, name| {
                name == "portable" || admit(target, p, &pin, abi)
            })
            .unwrap();
            assert_eq!(
                chosen,
                sibling(&e, c["expected"].as_str().unwrap()),
                "case {i}"
            );
        }
        fs::remove_dir_all(root).unwrap();
    }
}
