// SPDX-License-Identifier: MIT
// Count the diagnostic window only. Index lists do not identify the
// writer, validate intermediate lookup names or establish EGL success.
use std::{collections::BTreeSet, env, fs};
type Set = BTreeSet<u32>;
fn list(s: &str, key: &str) -> Option<Set> {
    let mut it = s.lines();
    if s.lines().filter(|l| *l == key).count() != 1 {
        return None;
    }
    it.find(|x| *x == key)?;
    let l = it.next()?;
    let mut out = Set::new();
    if !l.is_empty() {
        let mut prev = 0;
        for n in l.split(',') {
            let v: u32 = n.parse().ok()?;
            if v <= prev || v > 100000 {
                return None;
            }
            prev = v;
            out.insert(v);
        }
    }
    Some(out)
}
fn evidence(s: &str) -> Option<String> {
    let all = list(s, "LOOKUP_LINE_INDICES")?;
    let start = list(s, "FIRST_MARKER_INDICES")?;
    let end = list(s, "LAST_MARKER_INDICES")?;
    if !start.is_subset(&all)
        || !end.is_subset(&all)
        || !start.is_disjoint(&end)
        || !s.contains("\nLOOKUP_END\n")
    {
        return None;
    }
    let mut open = None;
    let mut included = 0;
    let mut message = String::new();
    let mut total = 0;
    let mut prev = 0;
    for row in s.lines() {
        let Some((key, value)) = row.split_once(':') else {
            continue;
        };
        if value == "eglInitialize OpenGL failed with error EGL_NOT_INITIALIZED" {
            let line = key.parse::<u32>().ok()?;
            if open.is_some() || line <= prev {
                return None;
            }
            open = Some(line);
        }
        if value.starts_with("Process ")
            && value.contains(" (PAWebViewHelper) of user 1000 terminated abnormally")
        {
            let a = open.take()?;
            let b = key.parse::<u32>().ok()?;
            if b <= a {
                return None;
            }
            let hits = all.range(a + 1..b).copied().collect::<Vec<_>>();
            let count = hits.len();
            included += count;
            let first = hits.first().is_some_and(|x| start.contains(x));
            let last = hits.last().is_some_and(|x| end.contains(x));
            let consecutive = count > 0 && hits.windows(2).all(|w| w[1] == w[0] + 1);
            message+=&format!("egl_line={a} abnormal_line={b} warnings={count} first_marker={first} last_marker={last} consecutive={consecutive} length_134={}\n",count==134);
            prev = b;
            total += 1;
        }
    }
    if open.is_some() {
        return None;
    }
    Some(
        message
            + &format!(
                "closed_intervals={total} all_unit_warnings={} outside_intervals={}\n",
                all.len(),
                all.len() - included
            ),
    )
}
fn main() {
    let s="1:eglInitialize OpenGL failed with error EGL_NOT_INITIALIZED\n5:Process 777 (PAWebViewHelper) of user 1000 terminated abnormally without generating a coredump\nLOOKUP_LINE_INDICES\n2,3,4,8\nFIRST_MARKER_INDICES\n2\nLAST_MARKER_INDICES\n4\nLOOKUP_END\n";
    assert!(evidence(s)
        .unwrap()
        .ends_with("all_unit_warnings=4 outside_intervals=1\n"));
    for change in ["2,2,4", "4,3,2", "2,3,8", "0,2,4", "2,x,4", ""] {
        assert!(evidence(&s.replace("2,3,4,8", change)).is_none());
    }
    assert!(evidence(&s.replace("2,3,4,8", "2,4"))
        .unwrap()
        .contains("consecutive=false"));
    assert!(evidence(&s.replace("5:Process", "1:Process")).is_none());
    assert!(evidence(&s.replace("LOOKUP_END", "")).is_none());
    assert!(evidence(&s.replace("5:Process", "5:Lost")).is_none());
    assert!(evidence(
        &s.replace(
            "2,3,4,8",
            &(2..=135)
                .map(|n| n.to_string())
                .collect::<Vec<_>>()
                .join(",")
        )
        .replace("5:Process", "136:Process")
        .replace("INDICES\n4\n", "INDICES\n135\n")
    )
    .unwrap()
    .contains("last_marker=true consecutive=true length_134=true"));
    if let Some(path) = env::args().nth(1) {
        print!(
            "{}",
            evidence(&fs::read_to_string(path).unwrap()).expect("invalid or ambiguous stream")
        );
    } else {
        println!("PASS representative=3 invalid=9");
    }
}
