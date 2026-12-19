use super::*;
use std::io::Cursor;

const X: &[u8] = b"/lib64/ld-linux-x86-64.so.2\0";
const A: &[u8] = b"/lib/ld-linux-aarch64.so.1\0";
fn elf(machine: u8, loader: &[u8]) -> Vec<u8> {
    let mut b = vec![0; 120];
    b[..6].copy_from_slice(b"\x7fELF\x02\x01");
    b[16] = 3;
    b[18] = machine;
    b[24] = 1;
    b[32] = 64;
    b[54] = 56;
    b[56] = 1;
    b[64] = 3;
    b[72] = 120;
    b[96] = loader.len() as u8;
    b.extend_from_slice(loader);
    b
}
fn pe() -> Vec<u8> {
    let mut b = vec![0; 108];
    b[..2].copy_from_slice(b"MZ");
    b[60] = 64;
    b[64..70].copy_from_slice(b"PE\0\0\x64\x86");
    b[86] = 2;
    b[88..90].copy_from_slice(&[11, 2]);
    b[104] = 1;
    b
}
fn ok(target: &str, b: &[u8]) -> bool {
    header(&mut Cursor::new(b), target).is_ok()
}

#[test]
fn windows_machine_executable_flags_entry_and_bounds() {
    let good = pe();
    assert!(ok("windows", &good));
    for i in 0..good.len() {
        assert!(!ok("windows", &good[..i]));
    }
    for (i, v) in [
        (0, 0),
        (60, 255),
        (64, 0),
        (68, 0x64u8.wrapping_add(1)),
        (86, 0),
        (87, 32),
        (89, 1),
        (104, 0),
    ] {
        let mut b = good.clone();
        b[i] = v;
        assert!(!ok("windows", &b), "offset {i}");
    }
    assert!(!ok("linux", &good));
    assert!(!ok("windows", &elf(62, X)));
}

#[test]
fn linux_loader_is_unique_bounded_and_exact() {
    let x = elf(62, X);
    assert!(ok("linux", &x));
    let mut exec = elf(62, b"/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2\0");
    exec[16] = 2;
    assert!(ok("linux", &exec));
    for (target, machine, loader) in [("linux", 62, X), ("pi", 183, A), ("linux-arm", 183, A)] {
        let good = elf(machine, loader);
        assert!(ok(target, &good));
        for n in 0..good.len() {
            assert!(!ok(target, &good[..n]));
        }
        for (i, v) in [
            (4, 1),
            (5, 2),
            (16, 1),
            (18, 0),
            (24, 0),
            (39, 255),
            (54, 0),
            (56, 0),
            (57, 1),
            (64, 1),
            (79, 255),
            (96, 0),
            (103, 255),
            (121, 32),
        ] {
            let mut b = good.clone();
            b[i] = v;
            assert!(!ok(target, &b), "{target} offset {i}");
        }
        assert!(!ok(target, &elf(machine, b"/lib/ld-musl-x86_64.so.1\0")));
        assert!(!ok(
            target,
            &elf(machine, if machine == 62 { A } else { X })
        ));
        let mut twice = good;
        twice[56] = 2;
        twice[72] = 176;
        let second = twice[64..120].to_vec();
        twice.splice(120..120, second);
        assert!(!ok(target, &twice));
    }
    assert!(!ok("linux", &elf(183, A)));
    assert!(!ok("linux-arm", &x));
}

#[test]
fn mac_subtype_and_cpu_contract() {
    for (target, cpu, sub) in [("mac", 12, 0), ("mac-intel", 7, 3)] {
        let mut b = [0; 64];
        b[..16].copy_from_slice(&[207, 250, 237, 254, cpu, 0, 0, 1, sub, 0, 0, 0, 2, 0, 0, 0]);
        assert!(ok(target, &b));
        b[8] = 32;
        assert!(!ok(target, &b));
    }
    assert_eq!(
        flags("windows", "avx2"),
        Some(("-march=x86-64-v3", "-C target-cpu=x86-64-v3"))
    );
    assert_eq!(
        flags("pi", "a76"),
        Some((
            "-mcpu=cortex-a76",
            "-C target-cpu=cortex-a76 -C target-feature=-dpb"
        ))
    );
    assert_eq!(flags("mac", "portable"), Some(("", "")));
    for (t, p) in [
        ("linux", "a76"),
        ("windows", "m3"),
        ("linux-arm", "avx2"),
        ("pi", "native"),
        ("page", "portable"),
    ] {
        assert_eq!(flags(t, p), None);
    }
}

#[test]
fn import_metadata_and_missing_file() {
    let s = Spec {
        profile: "portable",
        path: Path::new(""),
        abi: "6935",
        sha256: "50004ca6a4222b2ff155ac943a68462d6c30166024346ce8c6799ceb790f8fce",
    };
    assert!(validate("windows", s, "6935").is_ok());
    assert!(validate("windows", s, "other").is_err());
    assert!(validate("windows", Spec { abi: "", ..s }, "").is_err());
    assert!(validate("windows", Spec { sha256: "bad", ..s }, "6935").is_err());
    assert!(imported("windows", s, "6935").is_err());
    assert!(roster("linux", &[]).is_err());
    assert!(roster(
        "linux",
        &[Spec {
            profile: "avx2",
            ..s
        }]
    )
    .is_err());
}
