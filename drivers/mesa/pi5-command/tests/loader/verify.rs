// Pin the expected failure as a regression observation, never an installer pass.
use std::{env, fs};
fn matches(input: &str, providers: &str, xml: bool) -> bool {
    let names: Vec<_> = providers
        .lines()
        .map(|l| l.split('\t').next().unwrap())
        .collect();
    if names.len() != 26 {
        return false;
    }
    let mut lines = input.lines().skip_while(|l| !l.starts_with("BEGIN "));
    let keys = ["ByteIndex", "ColumnNumber", "LineNumber"];
    for mode in ["trace", "lazy", "eager"] {
        for (id, dir) in [
            ("stable", "/control/lib"),
            ("command", "/opt/command-os/mesa-command/lib"),
        ] {
            let driver = format!("{dir}/libvulkan_broadcom.so");
            let mut expected = vec![];
            let mut actual = vec![];
            let fail = id == "command" && mode == "eager";
            if lines.next() != Some(&format!("BEGIN {id} {mode}")[..]) {
                return false;
            }
            if mode == "trace" {
                expected.push("linux-vdso.so.1".to_owned());
                for name in &names {
                    let base = if *name == "libdisplay-info.so.2" {
                        dir
                    } else {
                        "/usr/lib"
                    };
                    expected.push(if *name == "ld-linux-aarch64.so.1" {
                        format!("{base}/{name}")
                    } else {
                        format!("{name} => {base}/{name}")
                    });
                }
                if id == "command" {
                    for k in keys {
                        expected.push(format!("undefined symbol: XML_GetCurrent{k}64\t({driver})"));
                    }
                }
            } else if fail {
                expected.push(format!(
                    "DLOPEN_REFUSED {driver}: undefined symbol: XML_GetCurrentByteIndex64"
                ));
            } else {
                expected.push(format!("EXPORT vk_icdGetInstanceProcAddr {driver}"));
                expected.push("EXPORT XML_ParserCreate /usr/lib/libexpat.so.1".to_owned());
                for k in keys {
                    expected.push(format!("EXPORT XML_GetCurrent{k} /usr/lib/libexpat.so.1"));
                    expected.push(format!("EXPORT XML_GetCurrent{k}64 ABSENT"));
                }
                expected.push("DLOPEN_OK".to_owned());
            }
            let end = format!("END {id} {mode} status={}", if fail { 10752 } else { 0 });
            loop {
                let Some(line) = lines.next() else {
                    return false;
                };
                if line == end {
                    break;
                }
                let l = line.trim();
                let obs = if mode == "trace" && !l.starts_with("undefined ") {
                    let Some((entry, addr)) = l.rsplit_once(" (0x") else {
                        return false;
                    };
                    if u64::from_str_radix(addr.strip_suffix(')').unwrap_or(""), 16).is_err() {
                        return false;
                    }
                    entry
                } else {
                    l
                };
                actual.push(obs.to_owned());
            }
            actual.sort();
            expected.sort();
            if actual != expected {
                return false;
            }
        }
    }
    if xml {
        for row in [
            "BEGIN xml eager",
            "EXPAT_RUNTIME expat_2.7.4 line=2 column=2 index=6 error=7",
            "END xml eager status=0",
        ] {
            if lines.next() != Some(row) {
                return false;
            }
        }
    }
    lines.next() == Some("LOADER_SERIES_END")
        && lines
            .next()
            .is_some_and(|l| l.ends_with("reboot: Power down"))
        && lines.next().is_none()
}
fn main() {
    let providers = fs::read_to_string(env::args().nth(1).unwrap()).unwrap();
    let mut n = 0;
    for path in env::args().skip(2) {
        let xml = path != "loader1.log";
        let log = fs::read_to_string(path).unwrap();
        assert!(matches(&log, &providers, xml));
        for bad in [
            "=> /usr/lib/libexpat.so.1",
            "status=10752",
            "undefined symbol: XML_GetCurrentLineNumber64",
            "DLOPEN_OK",
            "LOADER_SERIES_END",
            "=> /control/lib/libdisplay-info.so.2",
        ] {
            assert!(!matches(&log.replacen(bad, "DRIFT", 1), &providers, xml));
        }
        n += 1;
    }
    assert!(n > 0);
    println!("OBSERVATIONS_MATCH runs={n} providers=26 stable=eager_ok command=eager_refused missing=3 drift_rejected={} install=HOLD",6*n);
}
