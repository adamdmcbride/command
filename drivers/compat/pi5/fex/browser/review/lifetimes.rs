// SPDX-License-Identifier: MIT
// Read only operator 02's *filtered* menu records. Do not conflate sampled
// task state with exit status, a transport with a reporter, or names with PIDs.
use std::collections::{BTreeMap, BTreeSet};
use std::{env, fs};
#[derive(Clone, Debug, PartialEq, Ord, PartialOrd, Eq)]
struct Id {
    host: u32,
    ticks: u64,
    ns: u32,
    parent: u32,
}
#[derive(Default)]
struct Sample<'a> {
    lines: BTreeSet<&'a str>,
    engines: BTreeMap<&'a str, u64>,
}
fn num(s: &str) -> Option<u32> {
    s.parse::<u32>().ok().filter(|v| *v > 0)
}
fn check<'a>(s: &'a str) -> Option<String> {
    let mut it = s.lines().peekable();
    let mut map = BTreeMap::<Id, Vec<Sample<'a>>>::new();
    let mut events = BTreeMap::<u32, Vec<&str>>::new();
    let mut aliases = BTreeMap::new();
    while let Some(line) = it.next() {
        if line.starts_with("PROC ") {
            let fields = line.split_ascii_whitespace().collect::<Vec<_>>();
            let ["PROC", host, _name, _state, "PPID", parent, "START", ticks, "WAIT", _wait] =
                fields.as_slice()
            else {
                return None;
            };
            let ids = it.next()?.split_ascii_whitespace().collect::<Vec<_>>();
            let ["NSpid:", same, ns] = ids.as_slice() else {
                return None;
            };
            if host != same {
                return None;
            }
            let id = Id {
                host: num(host)?,
                parent: num(parent)?,
                ticks: ticks.parse().ok()?,
                ns: num(ns)?,
            };
            if aliases
                .insert(id.ns, id.clone())
                .is_some_and(|old| old != id)
            {
                return None;
            }
            let mut sample = Sample::default();
            while let Some(&v) = it.peek() {
                if v.starts_with("PROC ") || v.starts_with("CmaTotal:") {
                    break;
                }
                if let Some(d) = v.strip_prefix("drm-engine-") {
                    let (e, n) = d.split_once(':')?;
                    let n = n.trim().strip_suffix(" ns")?.parse().ok()?;
                    let current = sample.engines.entry(e).or_insert(0);
                    *current = (*current).max(n);
                }
                sample.lines.insert(it.next()?);
            }
            map.entry(id).or_default().push(sample);
        } else if let Some((i, ev)) = line.split_once(':') {
            if let Some(n) = num(i) {
                events.entry(n).or_default().push(ev);
            }
        }
    }
    let main = aliases.get(&10)?;
    let samples = &map[main];
    let max = samples
        .iter()
        .filter_map(|x| x.engines.get("render"))
        .max()?;
    if *max == 0
        || !samples
            .iter()
            .any(|x| x.engines.get("render") == Some(&0) && x.lines.contains("drm-driver:\tv3d"))
        || !events
            .values()
            .flatten()
            .any(|v| *v == "INFO OpenGL Renderer: V3D 7.1.10.2")
    {
        return None;
    }
    let mut msg = format!(
        "Main pid={} ns=10 ticks={} max_sampled_render_ns={max}\n",
        main.host, main.ticks
    );
    let mut seen = BTreeSet::new();
    let mut pending = None;
    let mut ended = false;
    let mut exits = 0;
    for (row, ev) in events {
        let reporter = || -> Option<u32> { num(ev.first()?.strip_prefix('[')?.split_once(':')?.0) };
        for v in &ev {
            if *v == "eglInitialize OpenGL failed with error EGL_NOT_INITIALIZED" {
                if pending.is_some() || !ev.contains(&"gl_display.cc:638]") {
                    return None;
                }
                let id = aliases.get(&reporter()?)?;
                if !seen.insert(id.host) || id.ns == main.ns {
                    return None;
                }
                let samples = &map[id];
                for x in samples {
                    for m in ["103:01 3071191 /game/cef/libcef.so","103:01 3071192 /game/cef/libEGL.so","103:01 3071193 /game/cef/libGLESv2.so","103:01 1184088 /opt/command-os/mesa-command/lib/libgallium-27.0.0-devel.so","103:01 2808419 /tool/usr/lib/aarch64-linux-gnu/fex-emu/HostThunks/libGL-host.so","103:01 2808420 /guest/usr/lib/libGL.so.1.7.0","103:01 3071277 /game/PAWebViewHelper","drm-driver:\tv3d"]{
                        if !x.lines.contains(m){return None}
                    }
                    for k in ["bin", "cache_clean", "cpu", "csd", "render", "tfu"] {
                        if *x.engines.get(k)? != 0 {
                            return None;
                        }
                    }
                }
                msg+=&format!("Helper pid={} ns={} parent={} ticks={} samples={} all_six_engine_counters_zero desktop_rejected_line={row}",id.host,id.ns,id.parent,id.ticks,samples.len());
                pending = Some(id.host);
            }
            if let Some(p)=v.strip_prefix("Process ").and_then(|s|s.strip_suffix(" (PAWebViewHelper) of user 1000 terminated abnormally without generating a coredump")){
                if ended||pending!=Some(num(p)?){return None}
                ended=true;msg+=&format!(" abnormal_line={row}");
            }
            if let Some(code) = v.strip_prefix("GPU process exited unexpectedly: exit_code=") {
                if code != "139"
                    || !ended
                    || reporter()? != main.ns
                    || !ev.contains(&"gpu_process_host.cc:1089]")
                {
                    return None;
                }
                exits += 1;
                pending = None;
                ended = false;
                msg += &format!(" subsequent_parent_exit139_line={row}\n");
            }
        }
    }
    if exits != 3 || pending.is_some() || ended {
        return None;
    }
    Some(msg)
}
fn handback(log: &str, net: &str, end: &str, post: &str) -> bool {
    let ordered = |text: &str, keys: &[&str]| {
        let mut lines = text.lines();
        keys.iter().all(|k| lines.any(|l| l == *k))
    };
    let boot = "d2bca374-52e7-4404-8aee-83bca8ca686c";
    let ns = "867:PA_X_END pid=10 status=0";
    let stop = "866:INFO CEF webview backend shut down";
    let mut cma = 0;
    for l in post.lines() {
        if let Some(v) = l.strip_prefix("CmaFree:") {
            if v.trim() != "25304 kB" {
                return false;
            }
            cma += 1;
        }
        if (l.starts_with("cma_alloc_fail ") && l != "cma_alloc_fail 0")
            || (l.starts_with("KERNEL_FAULT_ROWS ") && l != "KERNEL_FAULT_ROWS 0")
        {
            return false;
        }
    }
    cma >= 2
        && ordered(
            log,
            &[
                boot,
                "BOTH_LOCKED",
                "SESSION 56437 56439 56449 56448 56454 56460",
                "InvocationID=f0842cd2e1b84a27907424a80f1036d6",
            ],
        )
        && ordered(net, &[boot, "PRIVATE_LOOPBACK_ONLY"])
        && ordered(
            end,
            &[boot, "CLOSE_REQUEST_SENT", "ActiveState=inactive", stop, ns],
        )
        && ordered(
            post,
            &[
                boot,
                "BOTH_LOCKED",
                "IDLE_PEERS_MATCH",
                "DESKTOP_GUARD_OK",
                "CMA_BASELINE_MATCH",
                "CEF_PAIR_OK",
                "OWN_STAGE_GONE",
                "SERVER_CLIENT_GONE",
                stop,
                ns,
                "KERNEL_FAULT_ROWS 0",
                "cma_alloc_fail 0",
                "RELEASED",
                "FREE_POST",
            ],
        )
}
fn main() {
    let dir = env::args().nth(1).unwrap();
    let log = |i| fs::read_to_string(format!("{dir}/abi{i}.log")).unwrap();
    for i in 410..=419 {
        assert_eq!(
            fs::read_to_string(format!("{dir}/abi{i}.rc"))
                .unwrap()
                .trim(),
            "0"
        );
    }
    let s = log(412);
    let (net, end, post) = (log(417), log(418), log(419));
    assert!(handback(&s, &net, &end, &post));
    for x in [
        "25304",
        "cma_alloc_fail 0",
        "OWN_STAGE_GONE",
        "SERVER_CLIENT_GONE",
        "KERNEL_FAULT_ROWS 0",
        "FREE_POST",
    ] {
        assert!(!handback(&s, &net, &end, &post.replace(x, "changed")));
    }
    assert!(!handback(
        &s,
        &net.replace("PRIVATE_LOOPBACK_ONLY", ""),
        &end,
        &post
    ));
    assert!(!handback(
        &s,
        &net,
        &end.replace("pid=10 status=0", "pid=10 status=3"),
        &post
    ));
    let report = check(&s).expect("changed trial or incomplete attribution");
    for (a, b) in [
        ("drm-engine-render: \t0 ns", "drm-engine-render: \t3 ns"),
        ("103:01 3071192 /game/cef/libEGL.so", "omitted"),
        ("56512\t45", "56512\t10"),
        ("Process 56512", "Process 57238"),
        ("[145:145:", "[10:145:"),
        ("exit_code=139", "exit_code=0"),
        ("gpu_process_host.cc:1089]", "unknown"),
    ] {
        let changed = s.replace(a, b);
        assert!(s != changed, "no fixture for {a}");
        assert!(check(&changed).is_none(), "{a}");
    }
    print!("{report}PASS ordered_sequences=3 handback=1 mutation_checks=15\n");
}
