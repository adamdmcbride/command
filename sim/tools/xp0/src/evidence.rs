//! Verify the producer formats rather than searching stdout for a hash.
use crate::{
    check, digest, file_hash,
    inputs::{hex, Contract, Item, Job},
    json_file, regular, Result,
};
use serde_json::{json, Value};
use std::{fs, path::Path};

pub struct Sample {
    pub frame: u32,
    pub ms: f64,
    pub reference: Option<(f64, f64)>, // CPU, Sim block
}

fn digits(text: &str) -> Result<u64> {
    check(
        !text.is_empty() && text.bytes().all(|b| b.is_ascii_digit()),
        "invalid unsigned number",
    )?;
    Ok(text.parse()?)
}

fn fixed(text: &str, precision: usize) -> Result<u128> {
    let (a, b) = text.split_once('.').ok_or("expected decimal")?;
    check(b.len() == precision, "wrong decimal precision")?;
    Ok(digits(a)? as u128 * 10u128.pow(precision as u32) + digits(b)? as u128)
}

fn field<'a>(word: &'a str, key: &str) -> Result<&'a str> {
    word.strip_prefix(key)
        .ok_or_else(|| format!("expected {key}").into())
}

fn complete_text(path: &Path) -> Result<String> {
    let s = fs::read_to_string(path)?;
    check(s.ends_with('\n'), "truncated evidence")?;
    Ok(s)
}

pub fn binding(dir: &Path, frames: u32) -> Result<(String, bool, Vec<Sample>)> {
    let log = complete_text(&dir.join("run.log"))?;
    let mut markers = log.lines().filter(|s| {
        s.trim_start().starts_with("XP0_BINDING") && !s.starts_with("XP0_BINDING notices ")
    });
    let line = markers.next().ok_or("missing XP0_BINDING")?;
    let parts: Vec<_> = line.split(' ').collect();
    check(
        markers.next().is_none()
            && parts.len() == 8
            && parts[0] == "XP0_BINDING"
            && parts[1] == format!("frames={frames}"),
        "conflicting or malformed binding result",
    )?;
    let total = fixed(field(parts[2], "step_ms_total=")?, 1)?;
    let mean = fixed(field(parts[3], "ms_per_frame=")?, 4)?;
    let wall = fixed(field(parts[4], "loop_wall_ms=")?, 1)?;
    digits(field(parts[5], "units=")?)?;
    let hash = field(parts[6], "hash=")?;
    check(hex(hash, 16), "invalid binding hash")?;
    let lua: bool = field(parts[7], "lua=")?.parse()?;
    // binding_bench.gd requests both SimpleAI teams and every Lua gadget.
    // The adapter can report success after falling back to stand-ins.
    check(lua, "XP0 binding requires lua=true and exported game data")?;
    let mut us: u128 = 0;
    let mut rows = Vec::new();
    for (index, line) in complete_text(&dir.join("frames.txt"))?.lines().enumerate() {
        let (n, t) = line.split_once(' ').ok_or("invalid timing")?;
        check(n == index.to_string(), "binding frame sequence")?;
        let micros = digits(t)?;
        us += u128::from(micros);
        rows.push(Sample {
            frame: index.try_into()?,
            ms: micros as f64 / 1000.,
            reference: None,
        });
    }
    // Published total and mean round to 100 us and 0.1 us. Accept either
    // nearest value at exact ties. Bound all arithmetic with u32 frame counts.
    let n = u128::from(frames);
    check(
        rows.len() == frames as usize
            && (total * 100).abs_diff(us) <= 50
            && (mean * n).abs_diff(us * 10) * 2 <= n
            && wall >= total
            && wall * 100 + 50 >= us,
        "binding time or frame count mismatch",
    )?;
    Ok((hash.to_owned(), lua, rows))
}

pub fn native(dir: &Path, frames: u32) -> Result<Vec<Sample>> {
    let mut rows = Vec::new();
    for line in complete_text(&dir.join("run.log"))?.lines() {
        if !line.trim_start().starts_with("BARSIM_PERF_BLOCK") {
            continue;
        }
        let frame: u32 = rows.len().try_into()?;
        let rest = field(line, &format!("BARSIM_PERF_BLOCK frames {frame}-{frame}: "))?;
        let (avg, worst) = rest
            .split_once(" ms, worst ")
            .ok_or("invalid native block")?;
        check(avg == worst, "unexpected multi-frame block")?;
        rows.push(Sample {
            frame,
            ms: fixed(avg, 3)? as f64 / 1000.,
            reference: None,
        });
    }
    check(rows.len() == frames as usize, "incomplete native timings")?;
    Ok(rows)
}

pub fn reference(dir: &Path, frames: u32) -> Result<Vec<Sample>> {
    let done = complete_text(&dir.join("done.txt"))?;
    let mut words = done.trim_end().split(' ');
    check(words.next() == Some("ok"), "invalid reference marker")?;
    let first: u32 = words.next().ok_or("missing first frame")?.parse()?;
    let last: u32 = words.next().ok_or("missing last frame")?.parse()?;
    check(
        words.next().is_none() && last.checked_sub(first) == Some(frames),
        "reference marker mismatch",
    )?;
    let mut rows = Vec::new();
    for line in complete_text(&dir.join("frames.txt"))?.lines() {
        let mut fields = line.split(' ');
        let frame = digits(fields.next().ok_or("missing frame")?)?;
        check(
            frame == first as u64 + 1 + rows.len() as u64,
            "reference frame sequence",
        )?;
        let mut time = || -> Result<f64> {
            Ok(fixed(fields.next().ok_or("missing time")?, 4)? as f64 / 10000.)
        };
        let ms = time()?;
        let reference = Some((time()?, time()?));
        check(fields.next().is_none(), "extra reference columns")?;
        rows.push(Sample {
            frame: frame.try_into()?,
            ms,
            reference,
        });
    }
    check(
        rows.len() == frames as usize,
        "incomplete reference timings",
    )?;
    Ok(rows)
}

pub fn collect(d: &Path, item: &Item, id: &Contract, row: &mut Value) -> Result<()> {
    match &item.job {
        Job::Native { expect_sha, .. } => {
            let trace = d.join("trace.jsonl");
            check(
                regular(&trace)? && trace.metadata()?.len() > 0,
                "missing or empty native trace",
            )?;
            let hash = file_hash(&trace)?;
            if let Some(want) = expect_sha {
                row["sha_ok"] = json!(want == &hash);
            }
            row["trace_sha256"] = json!(hash);
        }
        Job::Godot { .. } => {
            let (hash, lua, _) = binding(d, id.frames)?;
            row["player_sha256"] = json!(id.player_sha256);
            row["hash"] = json!(hash);
            row["lua"] = json!(lua);
        }
        Job::Recoil { .. } => {
            let result = json_file(&d.join("result.json"))?.0;
            let loads = result["loads"].as_array().ok_or("missing oracle loads")?;
            let mut values = Vec::new();
            for pair in loads {
                let v = pair[1].as_f64().ok_or("invalid load")?;
                check(v >= 0., "negative load")?;
                values.push(v);
            }
            row["load_start"] = json!(values.first().ok_or("empty oracle loads")?);
            row["loads"] = json!(values);
            row["ok"] = result["ok"].clone();
            let driver = fs::read_to_string(d.join("driver.log"))?;
            let last: Vec<_> = driver.trim().chars().rev().take(400).collect();
            row["driver"] = json!(last.into_iter().rev().collect::<String>());
        }
    }
    Ok(())
}

// Self-consistency check for privately held receipts, not authentication.
pub fn inspect(
    dir: &Path,
    item: &Item,
    id: &Contract,
    row: &Value,
    resume: bool,
) -> Result<String> {
    let files: &[&str] = match &item.job {
        Job::Native { expect_sha, .. } => {
            check(!resume || !id.lua, "Lua needs a fresh output directory")?;
            native(dir, id.frames)?;
            let hash = row["trace_sha256"].as_str().ok_or("missing trace digest")?;
            check(
                hex(hash, 64)
                    && match expect_sha {
                        Some(want) => want == hash && row["sha_ok"] == true,
                        None => row.get("sha_ok").is_none(),
                    },
                "trace digest mismatch",
            )?;
            &["run.log"]
        }
        Job::Godot { .. } => {
            // The binding can read additional catalog and VFS inputs.
            check(!resume, "binding needs a fresh output directory")?;
            let (hash, lua, _) = binding(dir, id.frames)?;
            check(
                row["hash"] == hash
                    && row["lua"] == lua
                    && row["player_sha256"].as_str() == id.player_sha256.as_deref(),
                "binding receipt mismatch",
            )?;
            &["run.log", "frames.txt"]
        }
        Job::Recoil { demo, .. } => {
            let result = json_file(&dir.join("result.json"))?.0;
            check(
                row["ok"] == true
                    && result["ok"] == true
                    && result["engine_exit"].as_i64() == Some(0),
                "oracle requires a completion marker and integer engine_exit=0",
            )?;
            reference(dir, id.frames)?;
            if *demo {
                &[
                    "result.json",
                    "frames.txt",
                    "done.txt",
                    "time.txt",
                    "driver.log",
                    "recording.sdfz",
                ]
            } else {
                &[
                    "result.json",
                    "frames.txt",
                    "done.txt",
                    "time.txt",
                    "driver.log",
                ]
            }
        }
    };
    let mut hashes = Vec::new();
    for name in files {
        let path = dir.join(name);
        check(
            regular(&path)? && path.metadata()?.len() > 0,
            "missing evidence file",
        )?;
        hashes.push((*name, file_hash(&path)?));
    }
    let mut data = row.as_object().ok_or("invalid result object")?.clone();
    data.remove("evidence");
    digest(&(data, hashes))
}
