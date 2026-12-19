// Run on an unpacked, private all.config build. No module is loaded.
// OpenSSL must find the signer in the public certificate from this build.
use std::{
    collections::BTreeSet,
    env, fs, io,
    path::{Path, PathBuf},
    process::Command,
};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

fn output(cmd: &mut Command) -> Result<String> {
    let out = cmd.output()?;
    if !out.status.success() {
        return Err(format!("{cmd:?}: {}", String::from_utf8_lossy(&out.stderr)).into());
    }
    Ok(String::from_utf8(out.stdout)?)
}

fn files(root: &Path, out: &mut BTreeSet<PathBuf>) -> io::Result<()> {
    for item in fs::read_dir(root)? {
        let item = item?;
        if item.file_type()?.is_dir() {
            files(&item.path(), out)?;
        } else if item.path().extension().is_some_and(|e| e == "ko") {
            if !item.file_type()?.is_file() {
                return Err(io::Error::other("expected a regular module"));
            }
            out.insert(item.path());
        }
    }
    Ok(())
}

fn signature(data: &[u8]) -> Result<(&[u8], &[u8])> {
    let framed = data
        .strip_suffix(b"~Module signature appended~\n")
        .ok_or("unsigned")?;
    let off = framed
        .len()
        .checked_sub(12)
        .ok_or("short signature header")?;
    let (body, hdr) = framed.split_at(off);
    if hdr[..8] != [0, 0, 2, 0, 0, 0, 0, 0] {
        return Err("expected a PKCS#7 signature".into());
    }
    let size = u32::from_be_bytes(hdr[8..].try_into()?) as usize;
    let split = body.len().checked_sub(size).ok_or("truncated signature")?;
    if split < 20
        || size == 0
        || !body.starts_with(b"\x7fELF\x02\x01\x01")
        || body[16..20] != [1, 0, 183, 0]
    {
        return Err("invalid ARM64 module".into());
    }
    Ok(body.split_at(split))
}

fn main() -> Result<()> {
    let args: Vec<_> = env::args_os().skip(1).map(PathBuf::from).collect();
    let [directory, cert, firmware, work] = args.as_slice() else {
        return Err(
            "usage: check-modules MODULE_RELEASE_DIR PUBLIC_CERT_PEM FIRMWARE NEW_OUTPUT".into(),
        );
    };
    let root = directory.canonicalize()?;
    let firmware = firmware.canonicalize()?;
    let cert = cert.canonicalize()?;
    if root.file_name().unwrap_or_default() != "7.4.0-rc6-command-pi5-r26-egpu-test" {
        return Err("unexpected module release".into());
    }
    fs::create_dir(work)?;
    let work = work.canonicalize()?;
    let mut found = BTreeSet::new();
    files(&root, &mut found)?;
    let mut indexed = BTreeSet::new();
    for line in fs::read_to_string(root.join("modules.dep"))?.lines() {
        let (name, deps) = line.split_once(':').ok_or("invalid modules.dep")?;
        if !indexed.insert(root.join(name))
            || deps
                .split_whitespace()
                .any(|d| !found.contains(&root.join(d)))
        {
            return Err(format!("invalid dependency chain for {name}").into());
        }
    }
    if indexed != found {
        return Err("module index differs from staged tree".into());
    }
    let mut drivers = BTreeSet::from(["amdgpu", "radeon", "nouveau", "xe"]);
    let mut names = BTreeSet::new();
    let mut missing = BTreeSet::new();
    for path in &found {
        let bytes = fs::read(path)?;
        let (body, sig) = signature(&bytes).map_err(|e| format!("{}: {e}", path.display()))?;
        fs::write(work.join("body"), body)?;
        fs::write(work.join("sig"), sig)?;
        output(
            Command::new("openssl")
                .current_dir(&work)
                .args([
                    "cms",
                    "-verify",
                    "-binary",
                    "-inform",
                    "DER",
                    "-in",
                    "sig",
                    "-content",
                    "body",
                    "-nointern",
                    "-certfile",
                ])
                .arg(&cert)
                .args(["-noverify", "-out", "/dev/null"]),
        )?;
        let info = output(Command::new("modinfo").arg(path))?;
        let fields = |key: &str| {
            info.lines()
                .filter_map(move |line| {
                    let (k, v) = line.split_once(':')?;
                    (k == key).then_some(v.trim())
                })
                .collect::<Vec<_>>()
        };
        if !fields("vermagic")
            .first()
            .is_some_and(|s| s.starts_with("7.4.0-rc6-command-pi5-r26-egpu-test "))
            || fields("sig_hashalgo") != ["sha512"]
        {
            return Err(format!("wrong version or signature hash: {}", path.display()).into());
        }
        let name = path.file_stem().unwrap().to_str().unwrap();
        if !drivers.remove(name) {
            continue;
        }
        let aliases = fields("alias")
            .iter()
            .filter(|s| s.starts_with("pci:"))
            .count();
        if aliases == 0 {
            return Err(format!("no PCI aliases for {name}").into());
        }
        for f in fields("firmware") {
            names.insert(f.to_owned());
            let file = firmware.join(f);
            if !file.is_file()
                || !file.canonicalize()?.starts_with(&firmware)
                || file.metadata()?.len() == 0
            {
                missing.insert(f.to_owned());
            }
        }
        println!(
            "EGPU_DRIVER {name} pci_aliases={aliases} firmware_records={}",
            fields("firmware").len()
        );
    }
    if !drivers.is_empty() {
        return Err(format!("missing drivers {drivers:?}").into());
    }
    for file in ["body", "sig"] {
        fs::remove_file(work.join(file))?;
    }
    for (file, rows) in [("requested", &names), ("missing", &missing)] {
        fs::write(
            work.join(file),
            rows.iter().map(|n| format!("{n}\n")).collect::<String>(),
        )?;
    }
    println!(
        "EGPU_MODULES_OK signatures={} firmware_names={} missing={}",
        found.len(),
        names.len(),
        missing.len()
    );
    if !missing.is_empty() {
        return Err("review missing firmware".into());
    }
    Ok(())
}
