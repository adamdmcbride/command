// Run next to the other Flight checks. --flight-bench holds audio through
// warmup, so this two-frame headless check never starts live playback.
use std::{env, process::Command};

fn main() {
    let mut args = env::args_os().skip(1);
    let output = Command::new(args.next().expect("Studio executable"))
        .arg("--path")
        .arg(args.next().expect("project containing reuse.tscn"))
        .args([
            "--headless",
            "--quit-after",
            "2",
            "res://reuse.tscn",
            "--",
            "--flight-bench",
        ])
        .output()
        .expect("launch Studio");
    let log = format!(
        "{}\n{}",
        String::from_utf8_lossy(&output.stdout),
        String::from_utf8_lossy(&output.stderr)
    );
    assert!(
        output.status.success() && !log.contains("ERROR:") && !log.contains("leaked"),
        "{log}"
    );
    let markers: Vec<_> = log
        .lines()
        .filter(|s| s.starts_with("FLIGHT_CASTERS ") || s.starts_with("FLIGHT_SHADER "))
        .collect();
    assert_eq!(
        markers,
        [
            "FLIGHT_CASTERS reused=false",
            "FLIGHT_SHADER reused=ground",
            "FLIGHT_SHADER reused=grass",
            "FLIGHT_CASTERS reused=true",
            "FLIGHT_SHADER reused=ground",
            "FLIGHT_SHADER reused=grass",
            "FLIGHT_CASTERS reused=false",
        ],
        "{log}"
    );
    assert_eq!(
        log.matches("FLIGHT_MATERIAL terrain=true grass=true")
            .count(),
        3
    );
    let states: Vec<_> = log
        .lines()
        .filter_map(|s| s.strip_prefix("FLIGHT_PLACEMENT "))
        .collect();
    assert_eq!(states.len(), 3);
    assert_eq!(states[0], states[1], "seed 38 diverged after a cache hit");
    assert_ne!(states[0], states[2], "seed 39 did not change placements");
    println!("Flight shader reuse and caster seed invalidation passed");
}
