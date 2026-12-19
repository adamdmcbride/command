//! Check supplied profiles before staging them. The copy is checked again before pinning.
use std::fs::{self, File};
use std::io::{self, Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};
use std::process::Command;

fn invalid(why: &'static str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, why)
}

pub fn profiles(target: &str) -> &'static [&'static str] {
    match target {
        "mac" => &["portable", "m3", "m5"],
        "mac-intel" | "linux" | "windows" => &["portable", "avx2"],
        "linux-arm" | "pi" => &["portable", "a76"],
        _ => &[],
    }
}

pub fn flags(target: &str, profile: &str) -> Option<(&'static str, &'static str)> {
    if !profiles(target).contains(&profile) {
        return None;
    }
    Some(match profile {
        "portable" => ("", ""),
        "avx2" => ("-march=x86-64-v3", "-C target-cpu=x86-64-v3"),
        "a76" => (
            "-mcpu=cortex-a76",
            "-C target-cpu=cortex-a76 -C target-feature=-dpb",
        ),
        "m3" => ("-mcpu=apple-m3", "-C target-cpu=apple-m3"),
        "m5" => ("-mcpu=apple-m5", "-C target-cpu=apple-m5"),
        _ => return None,
    })
}

fn at<const N: usize>(f: &mut (impl Read + Seek), pos: u64) -> io::Result<[u8; N]> {
    let mut buf = [0; N];
    f.seek(SeekFrom::Start(pos))?;
    f.read_exact(&mut buf)?;
    Ok(buf)
}

// Fixed-size header fields only, never allocate or iterate by unbounded file values.
pub fn header(f: &mut (impl Read + Seek), target: &str) -> io::Result<()> {
    let h = at::<64>(f, 0)?;
    let arm = matches!(target, "mac" | "linux-arm" | "pi");
    match target {
        "windows" => {
            let off = u32::from_le_bytes(h[60..64].try_into().unwrap());
            if &h[..2] != b"MZ" || off < 64 {
                return Err(invalid("DOS header"));
            }
            let p = at::<44>(f, off.into())?;
            if &p[..6] != b"PE\0\0d\x86"
                || p[24..26] != [11, 2]
                || u16::from_le_bytes([p[22], p[23]]) & 0x2002 != 2
                || p[40..44] == [0; 4]
            {
                return Err(invalid("expected AMD64 PE32+ executable"));
            }
            return Ok(());
        }
        "mac" | "mac-intel" => {
            let (cpu, subtype): (u32, u32) = if arm { (0x100000c, 0) } else { (0x1000007, 3) };
            if h[..4] != [0xcf, 0xfa, 0xed, 0xfe]
                || h[4..8] != cpu.to_le_bytes()
                || h[8..12] != subtype.to_le_bytes()
                || h[12..16] != 2u32.to_le_bytes()
            {
                return Err(invalid("expected thin Mach-O executable"));
            }
            return Ok(());
        }
        "linux" | "linux-arm" | "pi" => {}
        _ => return Err(invalid("unknown desktop")),
    }
    let n = u16::from_le_bytes([h[56], h[57]]);
    let offset = u64::from_le_bytes(h[32..40].try_into().unwrap());
    let len = f.seek(SeekFrom::End(0))?;
    if &h[..6] != b"\x7fELF\x02\x01"
        || !matches!(h[16], 2 | 3)
        || h[17] != 0
        || h[18..20] != [if arm { 183 } else { 62 }, 0]
        || h[24..32] == [0; 8]
        || h[54..56] != [56, 0]
        || !(1..=256).contains(&n)
        || offset < 64
        || offset > len
        || u64::from(n) * 56 > len - offset
    {
        return Err(invalid("ELF header or program table"));
    }
    let mut found = false;
    for i in 0..u64::from(n) {
        let ph = at::<56>(f, offset + i * 56)?;
        if ph[..4] != [3, 0, 0, 0] {
            continue;
        }
        let pos = u64::from_le_bytes(ph[8..16].try_into().unwrap());
        let size = u64::from_le_bytes(ph[32..40].try_into().unwrap());
        if found || !(1..=256).contains(&size) || pos > len || size > len - pos {
            return Err(invalid("ambiguous or truncated PT_INTERP"));
        }
        let mut bytes = [0; 256];
        let loader = &mut bytes[..size as usize];
        f.seek(SeekFrom::Start(pos))?;
        f.read_exact(loader)?;
        let loader: &[u8] = loader;
        let valid = if arm {
            loader == b"/lib/ld-linux-aarch64.so.1\0"
        } else {
            loader == b"/lib64/ld-linux-x86-64.so.2\0"
                || loader == b"/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2\0"
        };
        if !valid {
            return Err(invalid("foreign ELF interpreter"));
        }
        found = true;
    }
    if !found {
        return Err(invalid("missing PT_INTERP"));
    }
    Ok(())
}

fn pin(s: &str) -> bool {
    s.len() == 64
        && s.bytes()
            .all(|x| x.is_ascii_hexdigit() && !x.is_ascii_uppercase())
}

#[derive(Clone, Copy)]
pub struct Spec<'a> {
    pub profile: &'a str,
    pub path: &'a Path,
    pub abi: &'a str,
    pub sha256: &'a str,
}

fn validate(target: &str, s: Spec<'_>, portable_abi: &str) -> io::Result<()> {
    if flags(target, s.profile).is_none()
        || portable_abi.trim().is_empty()
        || s.abi != portable_abi
        || !pin(s.sha256)
    {
        return Err(invalid("profile, ABI or SHA-256"));
    }
    Ok(())
}

pub fn imported(target: &str, s: Spec<'_>, portable_abi: &str) -> io::Result<PathBuf> {
    validate(target, s, portable_abi)?;
    let p = std::path::absolute(s.path)?;
    let meta = fs::symlink_metadata(&p)?;
    if !meta.is_file() {
        return Err(invalid("regular non-link input required"));
    }
    #[cfg(unix)]
    if target != "windows" {
        #[cfg(target_os = "macos")]
        let test = "/bin/test";
        #[cfg(target_os = "linux")]
        let test = "/usr/bin/test";
        if !Command::new(test)
            .env_clear()
            .arg("-x")
            .arg(&p)
            .status()?
            .success()
        {
            return Err(invalid("execute permission"));
        }
    }
    let mut f = File::open(&p)?;
    if !f.metadata()?.is_file() {
        return Err(invalid("not a regular file"));
    }
    header(&mut f, target)?;
    f.rewind()?;
    if crate::hash(&mut f)? != s.sha256 {
        return Err(invalid("digest mismatch"));
    }
    let after = fs::symlink_metadata(&p)?;
    if !after.is_file() || after.len() != meta.len() || after.modified()? != meta.modified()? {
        return Err(invalid("input changed"));
    }
    Ok(p)
}

// Explicitly supplied profiles only. Never silently omit an invalid declared sibling.
pub fn roster(target: &str, specs: &[Spec<'_>]) -> io::Result<Vec<PathBuf>> {
    let order = profiles(target);
    if specs.len() > order.len() || specs.first().map(|s| s.profile) != Some("portable") {
        return Err(invalid("portable must be first"));
    }
    let mut remaining = order;
    let mut paths = Vec::new();
    for &s in specs {
        let i = remaining
            .iter()
            .position(|&p| p == s.profile)
            .ok_or_else(|| invalid("unexpected or repeated profile"))?;
        remaining = &remaining[i + 1..];
        paths.push(imported(target, s, specs[0].abi)?);
    }
    Ok(paths)
}

#[cfg(test)]
#[path = "cpu_cases.rs"]
mod tests;
