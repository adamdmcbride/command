// SPDX-License-Identifier: MIT
// Extract the pinned Mesa internal version requirements, never set a version.
// The arm from ab249 was a compatibility-context probe, not a core limits query.
use std::{
    collections::{BTreeMap, BTreeSet},
    fs,
};
#[derive(Debug, PartialEq, Eq, PartialOrd, Ord)]
struct Row<'a> {
    family: &'a str,
    version: &'a str,
    item: &'a str,
    limit: Option<u32>,
    line: usize,
}
fn read<'a>(source: &'a str, family: &'a str, start: usize, end: usize) -> Option<Vec<Row<'a>>> {
    let mut prev = "3_1";
    let mut active = None;
    let mut rows = vec![];
    let mut used = BTreeSet::new();
    for (i, raw) in source.lines().enumerate().take(end).skip(start - 1) {
        let line = i + 1;
        if raw.trim().is_empty() || matches!(line, 323 | 535..=537) {
            continue;
        }
        let text = raw.trim();
        if let Some(h) = text.strip_prefix("const bool ver_") {
            let (v, from) = h.split_once(" = (ver_")?;
            if active.is_some() || from.strip_suffix(" &&")? != prev || !used.insert(v) {
                return None;
            }
            active = Some(v);
            continue;
        }
        let version = active?;
        let term = if let Some(t) = text.strip_suffix(");") {
            active = None;
            prev = version;
            t
        } else {
            text.strip_suffix(" &&")?
        };
        let (item, limit) = if let Some(field) = term.strip_prefix("extensions->") {
            if field.is_empty()
                || !field
                    .bytes()
                    .all(|c| c.is_ascii_alphanumeric() || c == b'_')
            {
                return None;
            }
            (field, None)
        } else {
            let (field, n) = term.strip_prefix("consts->")?.split_once(" >= ")?;
            (field, Some(n.parse().ok()?))
        };
        if rows
            .iter()
            .any(|r: &Row| r.version == version && r.item == item)
        {
            return None;
        }
        rows.push(Row {
            family,
            version,
            item,
            limit,
            line,
        });
    }
    if active.is_some() || prev != if family == "GL" { "4_6" } else { "3_2" } {
        return None;
    }
    Some(rows)
}
fn main() {
    let [_, version] = std::env::args_os()
        .collect::<Vec<_>>()
        .try_into()
        .expect("usage: requirements path/to/mesa/main/version.c");
    let src = fs::read_to_string(version).expect("cannot read Mesa version.c");
    let log = include_str!("compatibility.txt");
    assert!(log.lines().any(|l|l=="GL renderer=V3D 7.1.10.2 version=3.1 Mesa 27.0.0-devel (git-5040b58efe) glsl=1.40 direct=1 max2D=4096 cube=4096"));
    let probe = log
        .lines()
        .filter_map(|l| l.strip_prefix("GL_")?.split_once('='))
        .collect::<BTreeMap<_, _>>();
    assert_eq!(probe.len(), 6);
    let gl = read(&src, "GL", 303, 406).unwrap();
    let es = read(&src, "ES", 534, 556).unwrap();
    let names = |v: &Vec<Row<'_>>| {
        v.iter()
            .filter(|r| r.limit.is_none())
            .map(|r| r.item.to_string())
            .collect::<BTreeSet<_>>()
    };
    let g = names(&gl);
    let e = names(&es);
    let both = g.intersection(&e).cloned().collect::<BTreeSet<_>>();
    assert!(both.contains("ARB_tessellation_shader"));
    assert!(probe.keys().all(|k| g.contains(*k)));
    assert!(gl
        .iter()
        .any(|r| r.item == "MaxTextureSize" && r.limit == Some(16384)));
    assert!(gl
        .iter()
        .any(|r| r.item == "MaxCubeTextureLevels" && r.limit == Some(15)));
    assert_eq!(es.len(), 19);
    for (a, b) in [
        (
            "extensions->ARB_seamless_cube_map &&",
            "extensions->ARB_seamless_cube_map ||",
        ),
        ("ver_4_6 = (ver_4_5", "ver_4_6 = (ver_4_0"),
        ("MaxTextureSize >= 16384", "MaxTextureSize > 16384"),
    ] {
        assert!(read(&src.replace(a, b), "GL", 303, 406).is_none());
    }
    eprintln!(
        "gl_flags={} gl_numeric={} es_flags={} shared_flags={} malformed_rejected=3",
        g.len(),
        gl.len() - g.len(),
        e.len(),
        both.len()
    );
    println!("family\tfirst_required_after_3.1\tline\tinternal_field\tminimum\tshared_flag\tolder_compatibility_observation_ab249");
    for r in gl.iter().chain(&es) {
        let obs = match (r.family, r.item) {
            ("GL", "MaxTextureSize") => "4096",
            ("GL", "MaxCubeTextureLevels") => "4096px=13_levels",
            ("GL", name) => probe.get(name).copied().unwrap_or("-"),
            _ => "-",
        };
        println!(
            "{}\t{}\t{}\t{}\t{}\t{}\t{}",
            r.family,
            r.version.replace('_', "."),
            r.line,
            r.item,
            r.limit.map_or("true".into(), |n| n.to_string()),
            both.contains(r.item),
            obs
        );
    }
}
