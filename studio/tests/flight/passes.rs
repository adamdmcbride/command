// Profile intervals are averaged by the engine. Never use these for FPS.
use std::{env, fs};

const PASSES: [&str; 4] = [
    "Render Opaque Pass",
    "Render Depth Pre-Pass",
    "Resolve Depth Pre-Pass (MSAA)",
    "Render Directional/SpotLight Shadows",
];

fn duration(line: &str, prefix: &str) -> Option<f64> {
    let t = line
        .trim()
        .strip_prefix(prefix)?
        .split_once("ms")?
        .0
        .parse::<f64>()
        .ok()?;
    (t.is_finite() && t > 0.).then_some(t)
}

fn report(block: &str) -> Option<[f64; 4]> {
    let mut lines = block.lines();
    let total = duration(lines.next()?, "")?;
    let mut times = [0.; 4];
    for (i, name) in PASSES.iter().enumerate() {
        let prefix = format!("-{name}: ");
        let mut found = lines
            .clone()
            .take_while(|l| l.starts_with('\t'))
            .filter(|l| l.trim_start().starts_with(&prefix));
        times[i] = duration(found.next()?, &prefix)?;
        if found.next().is_some() || times[i] > total {
            return None;
        }
    }
    Some(times)
}

#[test]
fn reject_broken_timestamp() {
    let valid = String::from("256ms): \n") + &PASSES.map(|p| format!("\t-{p}: 20ms\n")).concat();
    assert_eq!(report(&valid), Some([20.; 4]));
    for bad in ["4611684433920.0", "NaN", "inf", "-1"] {
        assert!(report(&valid.replacen("20ms", &format!("{bad}ms"), 1)).is_none());
    }
    assert!(report(&valid.replace("Render Opaque", "other")).is_none());
}

fn main() {
    println!("run\tvalid\trejected\topaque_ms\tdepth_ms\tresolve_ms\tshadows_ms");
    for name in env::args().skip(1) {
        let log = fs::read_to_string(format!("{name}.engine.log")).unwrap();
        assert!(!log.contains("ERROR:"));
        let mut sums = [0.; 4];
        let (mut n, mut bad) = (0, 0);
        for (i, block) in log.split("GPU PROFILE (total ").skip(1).enumerate() {
            if let Some(times) = report(block) {
                for (sum, t) in sums.iter_mut().zip(times) {
                    *sum += t;
                }
                n += 1;
            } else {
                eprintln!("{name} rejected report {}", i + 1);
                bad += 1;
            }
        }
        assert!(n > 0);
        let [opaque, depth, resolve, shadows] = sums.map(|t| t / n as f64);
        println!("{name}\t{n}\t{bad}\t{opaque:.2}\t{depth:.2}\t{resolve:.2}\t{shadows:.2}");
    }
}
