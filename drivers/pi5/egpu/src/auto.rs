// Select once per process. Failure leaves the validated desktop environment intact.
use super::*;
use sha2::{Digest, Sha256};
use std::{io, time::Duration};
use wait_timeout::ChildExt;

fn candidate(root: &Path) -> Result<Option<Card>> {
    let mut found = None;
    for entry in fs::read_dir(root).map_err(|e| e.to_string())? {
        let entry = entry.map_err(|e| e.to_string())?;
        let Ok(card) = Card::read(root, &entry.file_name().to_string_lossy()) else {
            continue;
        };
        if card.provider().is_err() {
            continue;
        }
        if found.is_some() {
            return Err("multiple supported GPUs, select a PCI address explicitly".into());
        }
        found = Some(card);
    }
    Ok(found)
}

fn pinned(prefix: &Path, relative: &str) -> Result<()> {
    let expected = include_str!("../auto.sha256")
        .lines()
        .filter_map(|s| s.split_once("  "))
        .find(|(_, name)| *name == relative)
        .ok_or("unknown automatic provider file")?
        .0;
    let path = prefix.join(relative);
    let mut file = fs::File::open(&path).map_err(|e| format!("{}: {e}", path.display()))?;
    let mut hash = Sha256::new();
    io::copy(&mut file, &mut hash).map_err(|e| e.to_string())?;
    if format!("{:x}", hash.finalize()) != expected {
        return Err(format!("provider digest mismatch: {}", path.display()));
    }
    Ok(())
}

fn preflight(cmd: &mut Command, limit: Duration) -> Result<()> {
    let mut child = cmd.spawn().map_err(|e| e.to_string())?;
    match child.wait_timeout(limit) {
        Ok(Some(s)) if s.success() => Ok(()),
        Ok(Some(s)) => Err(format!("GPU check failed ({s})")),
        result => {
            let _ = child.kill();
            let _ = child.wait();
            Err(result
                .err()
                .map_or_else(|| "GPU check timed out".into(), |e| e.to_string()))
        }
    }
}

fn choose(root: &Path, prefix: &Path, x11: bool) -> Result<Option<Card>> {
    let Some(card) = candidate(root)? else {
        return Ok(None);
    };
    let provider = card.provider()?.0;
    // The separately installed NVIDIA stack has no Command Mesa build pin.
    if provider != "nvidia" {
        pinned(
            prefix,
            &format!("share/vulkan/icd.d/{provider}_icd.aarch64.json"),
        )?;
        pinned(prefix, &format!("lib/libvulkan_{provider}.so"))?;
        pinned(prefix, "lib/libdisplay-info.so.2")?;
    }
    let mut check = Command::new(env::current_exe().map_err(|e| e.to_string())?);
    card.configure(&mut check, prefix, None)?;
    check
        .arg(if x11 { "--check-x11" } else { "--check" })
        .arg(&card.address);
    preflight(&mut check, Duration::from_secs(10))?;
    if candidate(root)?.as_ref() != Some(&card) {
        return Err("PCI selection changed during verification".into());
    }
    Ok(Some(card))
}

pub fn launch(root: &Path, x11: bool, exe: &OsString, rest: &[OsString]) -> Result<()> {
    let mut command = Command::new(exe);
    let prefix = Path::new(PREFIX);
    let attempt = choose(root, prefix, x11).and_then(|selected| {
        if let Some(card) = selected {
            let mut external = Command::new(exe);
            card.configure(&mut external, prefix, None)?;
            if let Some(mut cache) =
                env::var_os("MESA_SHADER_CACHE_DIR").map(std::path::PathBuf::from)
            {
                cache.push(format!(
                    "pci-{:04x}-{:04x}-{}",
                    card.vendor, card.device, card.driver
                ));
                external.env("MESA_SHADER_CACHE_DIR", cache);
            }
            command = external;
        }
        Ok(())
    });
    if let Err(error) = attempt {
        eprintln!("command-egpu: {error}. Keeping the original graphics driver.");
    }
    Err(command.args(rest).exec().to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::os::unix::fs::symlink;

    #[test]
    fn no_device_then_one_then_ambiguous() {
        let root = env::temp_dir().join(format!("auto-pci-{}", std::process::id()));
        fs::create_dir(&root).unwrap();
        assert!(candidate(&root).unwrap().is_none());
        for (n, driver) in ["vfio-pci", "amdgpu", "amdgpu"].iter().enumerate() {
            let dir = root.join(format!("0001:0{n}:00.0"));
            fs::create_dir(&dir).unwrap();
            for (key, val) in [
                ("class", "0x030000"),
                ("vendor", "0x1002"),
                ("device", "0x73bf"),
            ] {
                fs::write(dir.join(key), val).unwrap();
            }
            symlink(driver, dir.join("driver")).unwrap();
            match n {
                0 => assert!(candidate(&root).unwrap().is_none()),
                1 => assert_eq!(candidate(&root).unwrap().unwrap().address, "0001:01:00.0"),
                _ => assert!(candidate(&root).is_err()),
            }
        }
        fs::remove_dir_all(root).unwrap();
    }
    #[test]
    fn failed_or_stalled_preflight() {
        assert!(preflight(&mut Command::new("false"), Duration::from_secs(1)).is_err());
        assert!(
            preflight(Command::new("sleep").arg("3"), Duration::from_millis(30))
                .unwrap_err()
                .contains("timed out")
        );
    }
}
