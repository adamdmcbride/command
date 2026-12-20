// Offline only. rustc --edition=2021 reset.rs -o reset-check && ./reset-check
// Run alongside full-run.orig.sh, full-run.sh and the unmodified summary.py.
use std::{
    env, fs,
    io::{self, Write},
    os::unix::fs::symlink,
    path::{Path, PathBuf},
    process::{self, Command},
};

fn read(path: &str) -> String {
    fs::read_to_string(path).unwrap_or_default()
}
fn write(path: &str, value: &str) {
    fs::write(path, value).unwrap();
}
fn append(path: &str, value: &str) {
    fs::OpenOptions::new().create(true).append(true).open(path)
        .unwrap().write_all(value.as_bytes()).unwrap();
}

// Called through private symlinks. Each fake runs in a disposable run folder.
// No slice.sh, fan, compositor, GPU job, hardware sensor or real journal is used.
fn fake(tool: &str, args: &[String]) -> i32 {
    let mode = env::var("SCENARIO").unwrap();
    match tool {
        "cat" => {
            if args[0] == "/sys/class/thermal/thermal_zone0/temp" {
                println!("{}", if mode == "cooling" && !Path::new("slept").exists() {80000} else {45000});
            } else {
                match fs::read(&args[0]) {
                    Ok(data) => io::stdout().write_all(&data).unwrap(),
                    Err(_) => return 1,
                }
            }
        }
        "journalctl" => {
            assert_eq!(args, ["-k", "-b", "--no-pager"]);
            if mode == "journal-error" && Path::new("calls").exists() { return 1; }
            print!("{}", read("kernel"));
        }
        "df" => {
            println!("Filesystem 1K-blocks Used Available\nfake 9999999 0 {}",
                if mode == "disk" {1999999} else {2000000});
        }
        "sleep" => {
            assert_eq!(args, ["60"]);
            write("slept", "");
            write("STOP", "stopped in cooling\n");
        }
        "flock" | "fake-turn" => {
            if tool == "flock" {
                let f = env::current_dir().unwrap();
                let root = f.to_str().unwrap();
                assert_eq!(args[0], format!("{root}/claude-gpu.lock"));
                assert_eq!(&args[1..14], ["command-fan-max", "--", "env", "-u", "DISPLAY",
                    "-u", "WAYLAND_DISPLAY", "-u", "LD_PRELOAD", "timeout", "-k", "10", "1140"]);
                assert!(args[14].ends_with("/slice.sh"));
                assert_eq!(args[15], root);
                assert_eq!(args[16], "vk-a");
            }
            append("calls", "slice\n");
            let crash = "items/vk-a/crashes.tsv";
            match mode.as_str() {
                "timeout" => return 124,
                "outer-reset" => {
                    append("kernel", "v3d Resetting GPU\n");
                    return 137;
                }
                "fresh" => append(crash, "8\tCrash(rc=139)\tcurrent.case\n"),
                "missing" => append(crash, "8\tMissing\tmissing.case\n"),
                "wrong-part" => append(crash, "7\tCrash(rc=139)\twrong.case\n"),
                "multiple" => append(crash, "8\tTimeout\tcase1\n8\tTimeout\tcase2\n"),
                "operator" | "both" => write("STOP", "preserve operator reason\n"),
                _ => {}
            }
            match mode.as_str() {
                "clean" | "operator" | "journal-error" => {}
                "mixed" => append("kernel", "v3d rESETTing gpu\nv3d RESETTING GPU\n"),
                _ => append("kernel", "v3d Resetting GPU\n"),
            }
            if tool == "flock" && mode != "unfinished" { write("items/vk-a/DONE", ""); }
        }
        _ => unreachable!(),
    }
    0
}

fn exercise(script: &Path, bin: &Path, dir: &Path, mode: &str, original: bool) {
    fs::create_dir(dir).unwrap();
    env::set_current_dir(dir).unwrap();
    fs::create_dir_all("items/vk-a").unwrap();
    write("plan.tsv", "vk-a\n");
    write("items/vk-a/kind", "deqp\n");
    write("items/vk-a/next", "8\n");
    write("items/vk-a/crashes.tsv", "7\tCrash(rc=139)\tstale.case\n");
    write("kernel", "v3d Resetting GPU\n");
    match mode {
        "restart" | "resume" => {
            write("items/vk-a/DONE", "");
            write("STOP", "original hold\n");
            if mode == "resume" { fs::remove_file("items/vk-a/DONE").unwrap(); }
        }
        "between" => {
            write("resets0", "1\n");
            append("kernel", "v3d resetting GPU\n");
        }
        "lost-count" => write("resets0", "2\n"),
        "outer-reset" => write("items/vk-a/outer", "2\n"),
        "selflock" => {
            write("items/vk-a/kind", "selflock\n");
            write("items/vk-a/cwd", dir.to_str().unwrap());
            write("items/vk-a/cmd", "fake-turn\n");
            fs::create_dir("items/vk-a/out").unwrap();
            write("items/vk-a/out/parts.txt", "PART1 rc=0\n");
        }
        "duplicate" => write("plan.tsv", "vk-a\nvk-a\n"),
        _ => {}
    }
    let out = Command::new("/bin/bash").arg(script).arg(dir)
        .env_clear().env("HOME", dir).env("SCENARIO", mode)
        .env("PATH", format!("{}:/usr/bin:/bin", bin.display()))
        .output().unwrap();
    let ok = original || matches!(mode, "clean" | "timeout");
    let status = read("STATUS");
    let log = read("progress.log");
    let stop = read("STOP");
    let records = read("resets.tsv");
    let calls = read("calls").lines().count();
    println!("{} {mode}: rc={:?} calls={calls} reset={:?} {}", script.file_name().unwrap().to_string_lossy(),
        out.status.code(), records.trim(), status.lines().next().unwrap_or("-"));
    assert_eq!(out.status.code(), Some(if ok { 0 } else { 3 }), "{out:?}");
    if mode == "duplicate" {
        assert!(status.is_empty() && calls == 0 && stop.is_empty());
        assert!(String::from_utf8_lossy(&out.stderr).contains("duplicate items"));
        return;
    }
    assert!(out.stderr.is_empty(), "{out:?}");
    assert!(status.lines().next().unwrap().ends_with(if ok {"state=FINISHED"} else {"state=STOPPED"}));
    assert_eq!(log.contains("all items done"), ok);
    assert_eq!(stop.is_empty(), ok && !original);
    assert!(read("SUMMARY.txt").contains("items pending:"));
    let expected = match mode {
        "restart" | "resume" | "between" | "disk" | "cooling" | "lost-count" => 0,
        "timeout" => 3,
        _ => 1,
    };
    assert_eq!(calls, expected);
    match mode {
        "restart" | "resume" => assert_eq!(stop, "original hold\n"),
        "operator" | "both" => assert_eq!(stop, "preserve operator reason\n"),
        "outer-reset" | "timeout" => assert!(read("items/vk-a/result").contains("outer timeout x3")),
        "disk" => assert!(stop.contains("disk free")),
        "cooling" => assert_eq!(stop, "stopped in cooling\n"),
        "journal-error" => assert!(stop.contains("unavailable")),
        "lost-count" => assert!(stop.contains("decreased")),
        _ => {}
    }
    match mode {
        "clean" | "timeout" | "restart" | "resume" | "disk" | "cooling" | "operator" | "journal-error" | "lost-count" =>
            assert!(records.is_empty()),
        _ => {
            assert_eq!(records.lines().count(), 1);
            let item = if mode == "between" { "?" } else { "vk-a" };
            let count = if mode == "mixed" { "2" } else { "1" };
            let case = if original { "stale.case" } else if mode == "fresh" { "current.case" } else { "?" };
            assert_eq!(records.trim_end().split('\t').skip(1).collect::<Vec<_>>(), [item, count, case]);
            if !original { assert!(!stop.contains("stale.case")); }
            assert!(status.contains(&format!("v3d_resets_since_start={count}")));
        }
    }
}

fn main() {
    let args: Vec<_> = env::args().collect();
    let tool = Path::new(&args[0]).file_name().unwrap().to_str().unwrap();
    if matches!(tool, "cat" | "journalctl" | "df" | "sleep" | "flock" | "fake-turn") {
        process::exit(fake(tool, &args[1..]));
    }
    let source = env::current_dir().unwrap();
    let temp: PathBuf = env::temp_dir().canonicalize().unwrap().join(format!("command-run-test-{}", process::id()));
    fs::create_dir(&temp).unwrap();
    let bin = temp.join("bin");
    fs::create_dir(&bin).unwrap();
    for name in ["cat", "journalctl", "df", "sleep", "flock", "fake-turn"] {
        symlink(env::current_exe().unwrap(), bin.join(name)).unwrap();
    }
    for mode in ["stale", "restart"] {
        exercise(&source.join("full-run.orig.sh"), &bin, &temp.join(format!("old-{mode}")), mode, true);
    }
    let modes = ["clean", "timeout", "stale", "mixed", "fresh", "missing", "wrong-part", "multiple",
        "unfinished", "restart", "resume", "between", "outer-reset", "operator", "both", "selflock",
        "cooling", "disk", "journal-error", "lost-count", "duplicate"];
    for mode in modes {
        exercise(&source.join("full-run.sh"), &bin, &temp.join(mode), mode, false);
    }
    env::set_current_dir(source).unwrap();
    fs::remove_dir_all(&temp).unwrap();
    println!("PASS: 2 original failures reproduced, {} regression cases", modes.len());
}
