// SPDX-License-Identifier: MIT
// rustc --edition=2021 --test receipt.rs -o cases && ./cases
// rustc --edition=2021 receipt.rs -o receipt
// receipt stdout stderr rc submitting_drm_id lower_mono_us upper_mono_us
// Candidate only. Verify external identities, reset/CSD and words.bin separately.
#[cfg(test)]
use std::fmt::Write;
use std::{env, fs};
fn n(x: &str) -> Option<u64> {
    let v = x.parse::<u64>().ok()?;
    (v.to_string() == x).then_some(v)
}
fn verify(out: &str, err: &str, rc: &str, id: u64, lo: u64, hi: u64) -> Option<()> {
    if rc != "0\n" || id == 0 || lo == 0 || hi <= lo || !out.ends_with('\n') || !err.ends_with('\n')
    {
        return None;
    }
    let mut lines = out.split_terminator('\n');
    let mut resets = err.split_terminator('\n');
    if lines.next()? != "DEVICE name=V3D 7.1.10.2 vendor=14e4 api=1.4.370 driver=109457507"
        || lines.next()? != "CLEAR_READY"
    {
        return None;
    }
    let mut last = lo;
    let mut checkpoint = |stamp: usize, stage: &str, min: u64, max: u64| -> Option<u64> {
        let line = resets.next()?;
        let tag = format!(
            "RESET_CHECK stamp={stamp} phase={stage} id={id} global=0 client=0 global2=0 mono_us="
        );
        let (a, b) = line
            .strip_prefix(&tag)?
            .strip_suffix(" ok=1")?
            .split_once(',')?;
        let (a, b) = (n(a)?, n(b)?);
        if a < last || a < min || b < a || b > hi || b > max {
            return None;
        }
        last = b;
        Some(b)
    };
    let mut previous = lo;
    for (i, texel) in "0101100101".chars().enumerate() {
        let line = lines.next()?;
        let tag = format!("CASE {i} texel={texel} words=288 dispatches=16 ");
        let mut fields = line
            .strip_prefix(&tag)?
            .strip_suffix(" fence=ok")?
            .split(' ');
        let mut field = |key: &str| n(fields.next()?.strip_prefix(key)?);
        let start = field("begin_ns=")?;
        let recorded = start.checked_add(field("record_ns=")?)?;
        let submit = field("submit_ns=")?;
        let end = field("end_ns=")?;
        let elapsed = field("submit_wait_ns=")?;
        if fields.next().is_some()
            || start / 1000 < previous
            || recorded > submit
            || submit.checked_add(elapsed)? != end
        {
            return None;
        }
        checkpoint(i + 1, "before", recorded / 1000, submit / 1000)?;
        checkpoint(i + 1, "finished", end / 1000, hi)?;
        previous = checkpoint(i + 1, "readback", end / 1000, hi)?;
    }
    checkpoint(10, "final_finish", previous, hi)?;
    (resets.next().is_none()
        && lines.next()? == "CLEAR_OBSERVE"
        && lines.next()? == "TEXEL_PASS"
        && lines.next().is_none())
    .then_some(())
}
fn main() {
    let a: Vec<_> = env::args().collect();
    assert_eq!(a.len(), 7);
    let load = |i: usize| {
        assert!(fs::metadata(&a[i]).unwrap().len() <= 49152);
        fs::read_to_string(&a[i]).unwrap()
    };
    verify(
        &load(1),
        &load(2),
        &load(3),
        n(&a[4]).unwrap(),
        n(&a[5]).unwrap(),
        n(&a[6]).unwrap(),
    )
    .expect("Vulkan receipt refused");
    println!(
        "VULKAN_TRANSCRIPT cases=10 resets=31 submitting_id={}",
        a[4]
    );
}
#[test]
fn controls() {
    let mut out = String::from(
        "DEVICE name=V3D 7.1.10.2 vendor=14e4 api=1.4.370 driver=109457507\nCLEAR_READY\n",
    );
    let mut err = String::new();
    for (i, u) in [0, 1, 0, 1, 1, 0, 0, 1, 0, 1].into_iter().enumerate() {
        let t = 10 + i * 10;
        writeln!(out,"CASE {i} texel={u} words=288 dispatches=16 begin_ns={} record_ns=1000 submit_ns={} end_ns={} submit_wait_ns=1000 fence=ok",1000*t,1000*(t+4),1000*(t+5)).unwrap();
        for (phase, offset) in [
            ("before", 2),
            ("finished", 6),
            ("readback", 7),
            ("final_finish", 8),
        ] {
            if i < 9 && offset == 8 {
                continue;
            }
            writeln!(err,"RESET_CHECK stamp={} phase={phase} id=18 global=0 client=0 global2=0 mono_us={},{} ok=1",i+1,t+offset,t+offset+1).unwrap();
        }
    }
    out.push_str("CLEAR_OBSERVE\nTEXEL_PASS\n");
    let valid = |a: &str, b: &str| verify(a, b, "0\n", 18, 5, 110).is_some();
    assert!(valid(&out, &err));
    for (from, to) in [
        ("texel=1", "texel=0"),
        ("submit_ns=14000", "submit_ns=9000"),
        ("1.4.370", "1.4.309"),
        ("TEXEL_PASS", ""),
        ("record_ns=1000", "record_ns=4000"),
    ] {
        assert!(!valid(&out.replacen(from, to, 1), &err));
    }
    for (from, to) in [
        ("id=18", "id=17"),
        ("client=0", "client=1"),
        ("global2=0", "global2=1"),
        ("12,13", "9,10"),
        ("final_finish", "readback"),
    ] {
        assert!(!valid(&out, &err.replacen(from, to, 1)));
    }
    assert!(verify(&out, &err, "1\n", 18, 5, 110).is_none());
    assert!(verify(&out, &err, "0\n", 18, 5, 108).is_none());
}
