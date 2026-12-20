// SPDX-License-Identifier: MIT
// Off-device reader. Operator observations, not numbers taken from the client,
// provide the expected client ID, CSD times and CLOCK_MONOTONIC interval.
use std::{env, fmt::Write, fs, io::Read};

#[derive(Clone, Copy)]
struct Window {
    id: u64,
    begin: u64,
    end: u64,
    first: u64,
    last: u64,
}

fn decimal(s: &str) -> Option<u64> {
    let n = s.parse::<u64>().ok()?;
    (s == n.to_string()).then_some(n)
}

fn read(path: &str, max: u64) -> Option<String> {
    let m = fs::symlink_metadata(path).ok()?;
    if !m.is_file() || m.len() > max {
        return None;
    }
    let mut s = String::new();
    fs::File::open(path)
        .ok()?
        .take(max + 1)
        .read_to_string(&mut s)
        .ok()?;
    (s.len() as u64 == m.len()).then_some(s)
}

fn expected(w: Window, words: bool) -> String {
    let mut s = String::new();
    for (flags, rc) in [(0, 0), (1, 0), (5, -36), (13, -36)] {
        for round in 0..2 {
            writeln!(
                s,
                "CL31_QUEUE flags={flags} round={round} flush={rc} finish={rc}"
            )
            .unwrap();
        }
    }
    writeln!(
        s,
        "CL31_READY rusticl=3.1 device=V3D_7.1.10.2 client={} csd_ns={}",
        w.id, w.first
    )
    .unwrap();
    for stamp in 1..=10u32 {
        if words {
            write!(s, "CL31_WORDS stamp={stamp}").unwrap();
            for j in 0..72u32 {
                let x = if (4..68).contains(&j) {
                    let i = j - 4;
                    u32::from_be_bytes([stamp as u8, 0, i as u8, (stamp + 37 * i) as u8])
                } else {
                    0xa5a5_a5a5
                };
                write!(s, " {x:08x}").unwrap();
            }
            s.push('\n');
        }
        writeln!(s, "CL31_ROW stamp={stamp} values=64 guards=8").unwrap();
    }
    writeln!(s, "CL31_OBSERVE client={} csd_ns={}", w.id, w.last).unwrap();
    s.push_str("CL31_PASS queues=4 dispatches=10 values=640 guards=80 resets=31\n");
    s
}

fn valid(out: &str, err: &str, status: &str, w: Window, words: bool) -> bool {
    if w.id == 0
        || w.begin == 0
        || w.end <= w.begin
        || w.first >= w.last
        || status != "0\n"
        || out != expected(w, words)
        || !err.ends_with('\n')
    {
        return false;
    }
    let mut time = w.begin;
    let mut it = err.split_terminator('\n');
    for n in 0..31 {
        let stamp = 10.min(1 + n / 3);
        let phase = if n == 30 {
            "final_finish"
        } else {
            ["before", "finished", "readback"][n % 3]
        };
        let prefix = format!(
            "RESET_CHECK stamp={stamp} phase={phase} id={} global=0 client=0 global2=0 mono_us=",
            w.id
        );
        let Some((a, b)) = it
            .next()
            .and_then(|s| s.strip_prefix(&prefix))
            .and_then(|s| s.strip_suffix(" ok=1"))
            .and_then(|s| s.split_once(','))
        else {
            return false;
        };
        let (Some(a), Some(b)) = (decimal(a), decimal(b)) else {
            return false;
        };
        if a < time || b < a || b > w.end {
            return false;
        }
        time = b;
    }
    it.next().is_none()
}

fn check(a: &[String]) -> Option<(Window, bool)> {
    if a.len() != 10 {
        return None;
    }
    let words = match a[1].as_str() {
        "summary" => false,
        "words" => true,
        _ => return None,
    };
    let w = Window {
        id: decimal(&a[5])?,
        begin: decimal(&a[6])?,
        end: decimal(&a[7])?,
        first: decimal(&a[8])?,
        last: decimal(&a[9])?,
    };
    valid(
        &read(&a[2], 16384)?,
        &read(&a[3], 8192)?,
        &read(&a[4], 2)?,
        w,
        words,
    )
    .then_some((w, words))
}

fn main() {
    if let Some((w, words)) = check(&env::args().collect::<Vec<_>>()) {
        println!("CL31_TRANSCRIPT_OK client={} queues=4 dispatches=10 resets=31 independently_checked_words={}",w.id,if words {720}else{0});
    } else {
        eprintln!("CL31_REFUSED expected summary|words stdout stderr rc-file drm-id begin-us end-us first-csd-ns last-csd-ns");
        std::process::exit(1);
    }
}

#[test]
fn transcripts() {
    let w = Window {
        id: 19,
        begin: 100,
        end: 201,
        first: 0,
        last: 3200,
    };
    let mut err = String::new();
    for stamp in 1..=10 {
        for (phase, delta) in [("before", 0), ("finished", 2), ("readback", 4)] {
            let t = 100 + stamp * 6 + delta;
            writeln!(err,"RESET_CHECK stamp={stamp} phase={phase} id=19 global=0 client=0 global2=0 mono_us={t},{} ok=1",t+1).unwrap();
        }
    }
    err.push_str("RESET_CHECK stamp=10 phase=final_finish id=19 global=0 client=0 global2=0 mono_us=200,201 ok=1\n");
    let sample = expected(w, true);
    assert!(sample.contains("01000001 01000126"));
    assert!(sample.contains("0a003f25 a5a5a5a5"));
    let mut corrupted = 0;
    let mut offset = 0;
    let mut bytes = sample.as_bytes().to_vec();
    for line in sample.split_inclusive('\n') {
        if line.starts_with("CL31_WORDS ") {
            for j in 0..72 {
                let p = offset + line.len() - 72 * 9 + j * 9;
                bytes[p] ^= 1;
                assert!(!valid(
                    std::str::from_utf8(&bytes).unwrap(),
                    &err,
                    "0\n",
                    w,
                    true
                ));
                bytes[p] ^= 1;
                corrupted += 1;
            }
        }
        offset += line.len();
    }
    assert_eq!(corrupted, 720);
    for words in [false, true] {
        let out = expected(w, words);
        let ok = |o: &str, e: &str| valid(o, e, "0\n", w, words);
        assert!(ok(&out, &err));
        assert!(!ok(&expected(w, !words), &err));
        assert!(!valid(&out, &err, "2\n", w, words));
        for row in out.split_inclusive('\n') {
            assert!(!ok(&out.replacen(row, "", 1), &err));
            assert!(!ok(&out.replacen(row, &row.repeat(2), 1), &err));
        }
        for row in err.split_inclusive('\n') {
            for key in [
                "global=0",
                "global2=0",
                "client=0",
                "ok=1",
                "id=19",
                "phase=",
                "stamp=",
            ] {
                assert!(!ok(&out, &err.replacen(row, &row.replace(key, "!"), 1)));
            }
            assert!(!ok(&out, &err.replacen(row, "", 1)));
            assert!(!ok(&out, &err.replacen(row, &row.repeat(2), 1)));
        }
        assert!(!ok(&out, &format!("warning\n{err}")));
        assert!(!ok(&out, &err.replace("108,109", "106,109")));
        assert!(!ok(&out, &err.replace("108,109", "109,108")));
        for bad in [
            Window { id: 0, ..w },
            Window { begin: 107, ..w },
            Window { end: 200, ..w },
            Window { first: 1, ..w },
            Window { last: 3201, ..w },
        ] {
            assert!(!valid(&out, &err, "0\n", bad, words));
        }
        let flat = Window { last: 0, ..w };
        assert!(!valid(&expected(flat, words), &err, "0\n", flat, words));
    }
}
