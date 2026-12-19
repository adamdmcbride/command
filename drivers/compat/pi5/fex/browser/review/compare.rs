// SPDX-License-Identifier: MIT
// Offline comparison only, never interprets or runs input as commands.
// Check the two complete bwrap lines, not just presence of required arguments.
// Other admission, trust, live mapping and recovery checks remain independent.
use std::{env, fs};
const EXPAT: &str = "adb60e8a9114b83c48605ed54d522daa13ad082aa5abf7198f524bd4493d2e22";
const OLD: &str = "b41f692de1e6b3f916947253d4e9ca51a07476e362a0d89b5b2195e63d69432c";
const NEW: &str = "c965dfd58dbf80c29756ef300483024fe820769b866e9887f4be1d490bd8d3ff";
const BIND: &str =
    " --ro-bind \"$q/fixed.so\" /opt/command-os/mesa-command/lib/libgallium-27.0.0-devel.so";
const GUARD: &str = " --ro-bind \"$q\" /amd";
const FILE: &str = "/opt/command-os/graphics/current/lib/libgallium-27.0.0-devel.so";
fn scoped(s: &str) -> Vec<&str> {
    s.lines()
        .filter(|l| l.starts_with("/usr/bin/bwrap ") || l.starts_with("systemd-run "))
        .collect()
}
fn compare(base: &str, other: &str) -> bool {
    let left = scoped(base);
    let right = scoped(other);
    if left.len() != 2
        || right.len() != 2
        || !left[0].starts_with("/usr/bin/bwrap ")
        || !left[1].starts_with("systemd-run ")
    {
        return false;
    }
    if !left.iter().zip(right.iter()).all(|(a, b)| {
        a.matches(GUARD).count() == 1
            && a.contains(" --unshare-all ")
            && !a.contains(BIND)
            && a.replace(GUARD, &format!("{BIND}{GUARD}")).trim() == *b
    }) {
        return false;
    }
    let wanted = [
        format!("{OLD}  {FILE}\"|sha256sum -c -"),
        format!("{NEW}  {FILE}"),
        format!("{EXPAT}  /usr/lib/libexpat.so.1"),
        format!("{NEW}  .{FILE}"),
        format!("{EXPAT}  ./usr/lib/libexpat.so.1"),
    ];
    other
        .lines()
        .filter(|l| {
            l.starts_with(EXPAT) || (l.contains(FILE) && (l.starts_with(OLD) || l.starts_with(NEW)))
        })
        .eq(wanted.iter().map(String::as_str))
}
fn main() {
    let mut args = env::args().skip(1);
    let base = fs::read_to_string(args.next().unwrap()).unwrap();
    if let Some(path) = args.next() {
        assert!(args.next().is_none());
        assert!(compare(&base, &fs::read_to_string(path).unwrap()));
        println!("PASS scoped_command_lines=2 digest_lines=5");
        return;
    }
    let mut fixture = String::new();
    for (i, l) in base.lines().enumerate() {
        let mut s = l.to_string();
        if i == 246 || i == 267 {
            s = s.replace(GUARD, &format!("{BIND}{GUARD}"));
        }
        if i == 249 || i == 292 {
            s = s.replace(OLD, NEW);
            let p = if i == 249 { "" } else { "." };
            s += &format!("\n{EXPAT}  {p}/usr/lib/libexpat.so.1");
        }
        fixture.push_str(&s);
        fixture.push('\n');
    }
    assert!(compare(&base, &fixture));
    assert!(!compare(&base, &base));
    for (a, b) in [
        (EXPAT, OLD),
        (BIND, ""),
        (GUARD, ""),
        (" --unshare-all ", " "),
        (" --die-with-parent ", " "),
        (" /game/PA", " /game/other"),
        (OLD, NEW),
        (NEW, OLD),
        ("LimitCORE=0", "LimitCORE=1"),
        (" --ro-bind \"$q/fixed.so\"", " --bind \"$q/fixed.so\""),
    ] {
        assert!(!compare(&base, &fixture.replace(a, b)), "{a}");
    }
    println!("PASS offline_synthetic=1 negative=11 lines_checked=2 digests_checked=5");
}
