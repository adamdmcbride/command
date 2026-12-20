// SPDX-License-Identifier: MIT
// Reuse the reset receipt parser from voteguard-1216/receipt.rs.
// The observed DRM client ID and monotonic bounds come from outside the test.
use std::{env, fs, io::Read};
fn decimal(s: &str) -> Option<u64> {
    if s.is_empty() || s.starts_with('0') || !s.as_bytes().iter().all(|b| b.is_ascii_digit()) {
        return None;
    }
    s.parse().ok()
}
fn rows(n: usize, err: &str, id: u64, lo: u64, hi: u64) -> bool {
    if id == 0 || lo == 0 || hi <= lo || err.len() > 49152 || !err.ends_with('\n') {
        return false;
    }
    let mut it = err.split_terminator('\n');
    let mut last = lo;
    for k in 0..=3 * n {
        let draw = if k == 3 * n { n } else { k / 3 + 1 };
        let phase = if k == 3 * n {
            "final_finish"
        } else {
            ["before", "finished", "readback"][k % 3]
        };
        let prefix = format!(
            "RESET_CHECK stamp={draw} phase={phase} id={id} global=0 client=0 global2=0 mono_us="
        );
        let Some((a, b)) = it
            .next()
            .and_then(|l| l.strip_prefix(&prefix))
            .and_then(|s| s.strip_suffix(" ok=1"))
            .and_then(|s| s.split_once(','))
        else {
            return false;
        };
        let (Some(start), Some(end)) = (decimal(a), decimal(b)) else {
            return false;
        };
        if start < last || end < start || end > hi {
            return false;
        }
        last = end;
    }
    it.next().is_none()
}

// Shader expression order 15, 16, 17. The last four bytes in each row
// follow the uniform, flat varying, primitive ID and uniform controls.
fn expected() -> String {
    use std::fmt::Write;
    let refs = [
        [1, 0, 1, 0, 0, 0, 0, 1, 0, 1, 1, 0],
        [1, 0, 1, 0, 1, 1, 0, 0, 1, 0, 0, 1],
        [0, 255, 255, 0, 46, 43, 44, 225, 123, 7, 0, 123],
    ];
    let mut output = String::from("STENCIL_CONTEXT V3D 7.1.10.2 | 4.6 (Core Profile) Mesa 27.0.0-devel (git-5040b58efe) | GLSL 4.60\n");
    for i in 0..120 {
        let row = i + 1;
        let face = if i % 40 < 20 { "front" } else { "back" };
        let j = i % 20;
        let (route, green, slot) = match j {
            16..=19 => ("pass", 255, j - 8),
            _ if j % 2 == 0 => ("sfail", 0, j / 2),
            _ => ("zfail", 0, j / 2),
        };
        let byte = refs[i / 40][slot];
        writeln!(output, "STENCIL_ROW {row} face={face} route={route} ref={byte} green={green} pixels=256").unwrap();
    }
    output.push_str("STENCIL_ROW 121 face=front route=zfail ref=90 green=0 pixels=256\n");
    output.push_str("STENCIL_PASS rows=121 pixels=30976 checkpoints=364\n");
    output
}

fn valid(out: &str, err: &str, rc: &str, id: u64, begin: u64, end: u64) -> bool {
    rc == "0\n" && out == expected() && rows(121, err, id, begin, end)
}
fn read(path: &str, limit: u64) -> Option<String> {
    let f = fs::File::open(path).ok()?;
    let m = f.metadata().ok()?;
    if !m.is_file() || m.len() > limit {
        return None;
    }
    let mut data = String::new();
    f.take(limit + 1).read_to_string(&mut data).ok()?;
    (data.len() as u64 == m.len()).then_some(data)
}
fn check(args: &[String]) -> Option<u64> {
    if args.len() != 7 {
        return None;
    }
    let id = decimal(&args[4])?;
    valid(
        &read(&args[1], 32768)?,
        &read(&args[2], 49152)?,
        &read(&args[3], 2)?,
        id,
        decimal(&args[5])?,
        decimal(&args[6])?,
    )
    .then_some(id)
}
fn main() {
    match check(&env::args().collect::<Vec<_>>()) {
        Some(id) => {
            println!("STENCIL_TRANSCRIPT_OK client={id} draws=121 pixels=30976 checkpoints=364")
        }
        None => {
            eprintln!("STENCIL_REFUSED expected stdout stderr status-file drm-id begin-us end-us");
            std::process::exit(1)
        }
    }
}

#[test]
fn reject_bad_records() {
    let mut samples = Vec::new();
    for i in 0..364 {
        let stamp = 121.min(1 + i / 3);
        let phase = if i == 363 {
            "final_finish"
        } else {
            ["before", "finished", "readback"][i % 3]
        };
        samples.push(format!("RESET_CHECK stamp={stamp} phase={phase} id=28 global=0 client=0 global2=0 mono_us={},{} ok=1\n",101+2*i,102+2*i));
    }
    let clean = samples.concat();
    let text = expected();
    let expected = text.as_str();
    let accepts = |s: &str| valid(expected, s, "0\n", 28, 100, 829);
    assert!(accepts(&clean));
    let mut n = 0;
    for i in 0..364 {
        let v = &samples[i];
        for old in [
            "global=0",
            "client=0",
            "global2=0",
            "stamp=",
            "phase=",
            "id=28",
            "mono_us=",
            "ok=1",
        ] {
            let changed = v.replacen(old, "bad", 1);
            assert!(!accepts(&clean.replacen(v, &changed, 1)));
            n += 1;
        }
        assert!(!accepts(&clean.replacen(v, "", 1)));
        assert!(!accepts(&clean.replacen(v, &v.repeat(2), 1)));
        n += 2;
    }
    for v in expected.split_inclusive('\n') {
        assert!(!valid(
            &expected.replacen(v, "", 1),
            &clean,
            "0\n",
            28,
            100,
            829
        ));
        let corrupt = format!("{}X\n", v.trim_end());
        assert!(!valid(
            &expected.replacen(v, &corrupt, 1),
            &clean,
            "0\n",
            28,
            100,
            829
        ));
        n += 2;
    }
    for s in ["MESA: error: Export failed\n", "RESET_HOLD\n", "\n"] {
        assert!(!accepts(&format!("{clean}{s}")));
        n += 1;
    }
    for (rc, id, lo, hi) in [
        ("2\n", 28, 100, 829),
        ("0", 28, 100, 829),
        ("0\n", 27, 100, 829),
        ("0\n", 28, 102, 829),
        ("0\n", 28, 100, 827),
    ] {
        assert!(!valid(expected, &clean, rc, id, lo, hi));
        n += 1;
    }
    assert!(!accepts(&clean.replace("103,104", "101,104")));
    assert!(!accepts(&clean.replace("103,104", "105,104")));
    assert_eq!(n + 2, 3896);
    println!("SYNTHETIC_REFUSALS={}", n + 2);
}
