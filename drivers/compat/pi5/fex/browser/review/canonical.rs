// SPDX-License-Identifier: MIT
// Analyze a retained, failed observer locally. Never execute its input.
// A future reviewed manifest must check the concrete path from the observer.
// Keep both original alias checks (installed and inside the sandbox).
use std::{env, fs};
const DRIVER: &str = "libgallium-27.0.0-devel.so";
const ACTUAL: &str = "/opt/command-os/mesa-command/lib";
const ALIAS: &str = "/opt/command-os/graphics/current/lib";
const PIN: &str = "c965dfd58dbf80c29756ef300483024fe820769b866e9887f4be1d490bd8d3ff";
const INSTALLED: &str = "b41f692de1e6b3f916947253d4e9ca51a07476e362a0d89b5b2195e63d69432c";
fn only(text: &str, key: &str) -> bool {
    text.matches(key).count() == 1
}
fn proposal(s: &str) -> Option<String> {
    let candidate = format!("{PIN}  .{ACTUAL}/{DRIVER}");
    let wrong = format!("{PIN}  .{ALIAS}/{DRIVER}");
    let start = r#"(cd /proc/"$xp"/root; sha256sum -c - <<'NS'"#;
    let (before, rest) = s.split_once(start)?;
    let (manifest, _) = rest.split_once("\nNS\n)")?;
    if !only(s, start) || !only(s, &wrong) || !only(manifest, &wrong) || s.contains(&candidate) {
        return None;
    }
    for token in [
        format!("{INSTALLED}  {ALIAS}/{DRIVER}\"|sha256sum -c -"),
        format!("{PIN}  {ALIAS}/{DRIVER}\n"),
        format!("test \"$q/fixed.so\" -ef /proc/\"$xp\"/root{ACTUAL}/{DRIVER}"),
        format!("grep -Fq ' {ACTUAL}/{DRIVER} ro,' /proc/\"$xp\"/mountinfo"),
        format!("103:01 +$driver_ino +{ACTUAL}/{DRIVER}$"),
        "103:01 +165128 +/usr/lib/libexpat.so.1.11.2$".to_owned(),
    ] {
        if !only(before, &token) {
            return None;
        }
    }
    let corrected = s.replacen(&wrong, &candidate, 1);
    if corrected
        .lines()
        .zip(s.lines())
        .filter(|(a, b)| a != b)
        .count()
        != 1
    {
        return None;
    }
    if !s
        .lines()
        .filter(|l| l.starts_with("systemd-run "))
        .eq(corrected.lines().filter(|l| l.starts_with("systemd-run ")))
    {
        return None;
    }
    Some(candidate)
}
fn main() {
    let s = fs::read_to_string(env::args().nth(1).unwrap()).unwrap();
    let line = proposal(&s).unwrap();
    for item in [
        INSTALLED,
        PIN,
        ".so ro,",
        "165128",
        "-ef /proc/",
        "$driver_ino +",
        "<<'NS'",
    ] {
        assert!(proposal(&s.replace(item, "missing")).is_none());
    }
    assert!(proposal(&format!("{s}\n{PIN}  .{ALIAS}/{DRIVER}\n")).is_none());
    println!("{line}");
    eprintln!("PASS changed_outer_manifest_lines=1 workload_lines_changed=0 negative=8");
}
