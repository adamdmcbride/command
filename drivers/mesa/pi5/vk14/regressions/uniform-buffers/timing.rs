// SPDX-License-Identifier: MIT
use std::{env, fs, path::Path};
fn median(mut values: Vec<f64>) -> f64 {
    values.sort_by(f64::total_cmp);
    let n = values.len();
    (values[(n - 1) / 2] + values[n / 2]) / 2.
}
fn sample(path: &Path, mode: &str) -> f64 {
    let text = fs::read_to_string(path).unwrap();
    let mut lines = text.lines();
    let mut values = Vec::new();
    for round in 4..35 {
        let mut fields = lines.next().unwrap().split_ascii_whitespace();
        assert_eq!(fields.next(), Some("TIME"));
        assert_eq!(fields.next().unwrap().parse::<u32>().unwrap(), round);
        let ns = fields.next().unwrap().parse::<u64>().unwrap();
        assert!(ns > 0 && fields.next().is_none());
        values.push(ns as f64 / 128.);
    }
    assert_eq!(
        lines.next().unwrap(),
        format!("RECORDED mode={mode} count=128 resets=35 submissions=0")
    );
    assert!(lines.next().is_none());
    median(values)
}
fn main() {
    let dir = env::args_os().nth(1).unwrap();
    for slots in [1, 4, 16] {
        for mode in ["unique", "alias", "images", "shared"] {
            if matches!(mode, "images" | "shared") && slots != 16 {
                continue;
            }
            if slots == 1 && mode == "alias" {
                continue;
            }
            for control in ["prior", "default"] {
                let mut baseline = Vec::new();
                let mut revised = Vec::new();
                let mut ratios = Vec::new();
                for pair in 1..=12 {
                    let get = |arm: &str| {
                        sample(
                            &Path::new(&dir).join(format!("time.{slots}.{mode}.{pair}.{arm}")),
                            mode,
                        )
                    };
                    let a = get(control);
                    let b = get("fixed");
                    baseline.push(a);
                    revised.push(b);
                    ratios.push(b / a);
                }
                let wins = ratios.iter().filter(|&&x| x < 1.).count();
                println!("TIMING slots={slots} mode={mode} control={control} baseline_ns={:.1} fixed_ns={:.1} median_change_pct={:.2} wins={wins}/12",
                     median(baseline),median(revised),100.*(median(ratios)-1.));
            }
        }
    }
}
