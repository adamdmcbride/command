mod air;
mod los;
mod mesh;
mod paths;
mod pieces;
mod weapons;

use serde::de::DeserializeOwned;
use std::fs::File;
use std::io::{BufRead, BufReader};
use std::process::ExitCode;

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;
type Frame = i64;

const HELP: &str = "compare air NATIVE ORACLE [--shift N] [--verbose]
compare los NATIVE ORACLE [--shift N] [--show N] [--json]
compare pieces NATIVE ORACLE [--shift N] [--threshold N] [--json]
compare paths NATIVE ORACLE [REQUESTS]
compare smooth_mesh DIRECTORY
compare stockpile WEAPON_DEFS TABLE [--write]
compare shields DATA_DIR TABLE [--write]";

fn read<T: DeserializeOwned>(path: &str, mut visit: impl FnMut(T) -> Result<()>) -> Result<()> {
    let mut reader = BufReader::new(File::open(path).map_err(|e| format!("{path}: {e}"))?);
    let mut line = String::new();
    for number in 1.. {
        line.clear();
        if reader.read_line(&mut line)? == 0 {
            break;
        }
        if !line.trim().is_empty() {
            serde_json::from_str(&line)
                .map_err(Into::into)
                .and_then(&mut visit)
                .map_err(|e| format!("{path}:{number}: {e}"))?;
        }
    }
    Ok(())
}

// Match the significant digits in previous text reports, also for small errors.
fn significant(x: f64, digits: usize) -> String {
    if x == 0.0 || !x.is_finite() {
        return x.to_string();
    }
    let sci = format!("{x:.p$e}", p = digits - 1);
    let (mantissa, exponent) = sci.split_once('e').unwrap();
    let exp: i32 = exponent.parse().unwrap();
    fn trim(s: &str) -> &str {
        if s.contains('.') {
            s.trim_end_matches('0').trim_end_matches('.')
        } else {
            s
        }
    }
    if exp < -4 || exp >= digits as i32 {
        format!("{}e{exp:+03}", trim(mantissa))
    } else {
        trim(&format!("{x:.p$}", p = (digits as i32 - 1 - exp) as usize)).to_owned()
    }
}

fn run() -> Result<bool> {
    let mut args = std::env::args().skip(1);
    let command = args.next().ok_or(HELP)?;
    if matches!(command.as_str(), "-h" | "--help") {
        println!("{HELP}");
        return Ok(true);
    }
    let mut files = vec![];
    let (mut shift, mut threshold, mut show) = (None, 1e-3_f64, 6);
    let (mut json, mut verbose) = (false, false);
    let mut write = false;
    while let Some(arg) = args.next() {
        let (option, value) = arg
            .split_once('=')
            .map_or((arg.as_str(), None), |(k, v)| (k, Some(v)));
        let mut next = || value.map(str::to_owned).or_else(|| args.next()).ok_or(HELP);
        match (command.as_str(), option) {
            ("air" | "los" | "pieces", "--shift") => shift = Some(next()?.parse::<Frame>()?),
            ("los", "--show") => show = next()?.parse()?,
            ("pieces", "--threshold") => threshold = next()?.parse()?,
            ("los" | "pieces", "--json") if value.is_none() => json = true,
            ("air", "--verbose") if value.is_none() => verbose = true,
            ("stockpile" | "shields", "--write") if value.is_none() => write = true,
            (_, "--") => {
                files.extend(args);
                break;
            }
            (_, flag) if flag.starts_with('-') => return Err(HELP.into()),
            _ => files.push(arg),
        }
    }
    if !threshold.is_finite() || threshold < 0.0 {
        return Err("threshold must be finite and nonnegative".into());
    }
    match (command.as_str(), files.as_slice()) {
        ("air", [n, o]) => air::compare(n, o, shift.unwrap_or(1), verbose),
        ("pieces", [n, o]) => pieces::compare(n, o, shift, threshold, json),
        ("los", [n, o]) => los::compare(n, o, shift, show, json),
        ("paths", [n, o]) => paths::compare(n, o, None),
        ("paths", [n, o, r]) => paths::compare(n, o, Some(r)),
        ("smooth_mesh", [dir]) => mesh::compare(dir),
        ("stockpile" | "shields", [input, output]) => {
            weapons::compare(&command, input, output, write)
        }
        _ => Err(HELP.into()),
    }
}

fn main() -> ExitCode {
    match run() {
        Ok(true) => ExitCode::SUCCESS,
        Ok(false) => ExitCode::FAILURE,
        Err(e) => {
            eprintln!("{e}");
            ExitCode::from(2)
        }
    }
}
