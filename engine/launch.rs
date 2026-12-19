// Built separately for the target baseline. No optimized engine is mapped here.
#[cfg(any(test, target_arch = "x86_64"))]
fn v3(bits: &[bool; 18]) -> bool {
    bits.iter().all(|b| *b)
}

use std::{
    env, fs, io,
    path::{Path, PathBuf},
    process::{Command, ExitCode},
};

#[cfg(any(test, all(target_os = "macos", target_arch = "aarch64")))]
fn apple(brand: &str) -> Option<&'static str> {
    let mut words = brand.split_whitespace();
    if words.next() != Some("Apple") {
        return None;
    }
    match words.next()? {
        "M3" => Some("m3"),
        "M5" => Some("m5"),
        _ => None,
    }
}

#[cfg(any(test, all(target_os = "linux", target_arch = "aarch64")))]
fn pi(model: &[u8], info: &str) -> bool {
    if !model.starts_with(b"Raspberry Pi 5 Model B") {
        return false;
    }
    let mut cpus = 0;
    for core in info.split("\n\n") {
        let field = |k: &str| {
            core.lines()
                .filter_map(|s| s.split_once(':'))
                .find(|(name, _)| name.trim() == k)
                .map(|(_, v)| v.trim())
        };
        if field("processor").is_none() {
            continue;
        }
        cpus += 1;
        let flags = field("Features").unwrap_or("");
        if field("CPU part") != Some("0xd0b")
            || ![
                "asimddp", "asimdhp", "atomics", "crc32", "fphp", "lrcpc", "asimdrdm", "aes",
                "pmull", "sha1", "sha2",
            ]
            .iter()
            .all(|f| flags.split_whitespace().any(|v| v == *f))
        {
            return false;
        }
    }
    cpus > 0
}

fn detected() -> Option<&'static str> {
    #[cfg(all(target_os = "macos", target_arch = "aarch64"))]
    {
        let output = Command::new("/usr/sbin/sysctl")
            .args(["-n", "machdep.cpu.brand_string"])
            .output()
            .ok()?;
        return output
            .status
            .success()
            .then(|| apple(&String::from_utf8_lossy(&output.stdout)))
            .flatten();
    }
    #[cfg(all(target_os = "linux", target_arch = "aarch64"))]
    {
        return pi(
            &fs::read("/proc/device-tree/model").ok()?,
            &fs::read_to_string("/proc/cpuinfo").ok()?,
        )
        .then_some("a76");
    }
    #[cfg(target_arch = "x86_64")]
    {
        // Rust checks OSXSAVE and XCR0 as well as the processor feature bits.
        return v3(&[
            std::is_x86_feature_detected!("avx"),
            std::is_x86_feature_detected!("avx2"),
            std::is_x86_feature_detected!("bmi1"),
            std::is_x86_feature_detected!("bmi2"),
            std::is_x86_feature_detected!("cmpxchg16b"),
            std::is_x86_feature_detected!("f16c"),
            std::is_x86_feature_detected!("fma"),
            std::is_x86_feature_detected!("fxsr"),
            std::is_x86_feature_detected!("lzcnt"),
            std::is_x86_feature_detected!("movbe"),
            std::is_x86_feature_detected!("popcnt"),
            std::is_x86_feature_detected!("sse"),
            std::is_x86_feature_detected!("sse2"),
            std::is_x86_feature_detected!("sse3"),
            std::is_x86_feature_detected!("sse4.1"),
            std::is_x86_feature_detected!("sse4.2"),
            std::is_x86_feature_detected!("ssse3"),
            std::is_x86_feature_detected!("xsave"),
        ])
        .then_some("avx2");
    }
    #[allow(unreachable_code)]
    None
}

fn sibling(exe: &Path, name: &str) -> PathBuf {
    let mut file = exe.as_os_str().to_owned();
    file.push(".");
    file.push(name);
    file.push(env::consts::EXE_SUFFIX);
    file.into()
}

// Digest pins come from the build that validated the platform headers.
// Use the platform's baseline tool, never code from the candidate.
fn verified(path: &Path, variant: &str) -> bool {
    let expected = match variant {
        "portable" => option_env!("CES_SHA_PORTABLE"),
        "m3" => option_env!("CES_SHA_M3"),
        "m5" => option_env!("CES_SHA_M5"),
        "a76" => option_env!("CES_SHA_A76"),
        "avx2" => option_env!("CES_SHA_AVX2"),
        _ => None,
    };
    let Some(pin) = expected else { return false };
    if pin.len() != 64 || !pin.bytes().all(|c| c.is_ascii_hexdigit()) {
        return false;
    }
    #[cfg(target_os = "macos")]
    let result = Command::new("/usr/bin/shasum")
        .args(["-a", "256"])
        .arg(path)
        .output();
    #[cfg(target_os = "linux")]
    let result = Command::new("/usr/bin/sha256sum").arg(path).output();
    #[cfg(windows)]
    let result = Command::new(r"C:\Windows\System32\certutil.exe")
        .arg("-hashfile")
        .arg(path)
        .arg("SHA256")
        .output();
    let Ok(out) = result else { return false };
    out.status.success()
        && String::from_utf8_lossy(&out.stdout).lines().any(|line| {
            line.split_ascii_whitespace()
                .next()
                .is_some_and(|word| word.eq_ignore_ascii_case(pin))
        })
}

fn select(
    exe: &Path,
    detected: Option<&str>,
    portable: bool,
    check: impl Fn(&Path, &str) -> bool,
) -> io::Result<PathBuf> {
    let installed = |name| {
        let file = sibling(exe, name);
        let meta = fs::symlink_metadata(&file).ok()?;
        if !meta.is_file() || meta.len() == 0 {
            return None;
        }
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            if meta.permissions().mode() & 0o111 == 0 {
                return None;
            }
        }
        check(&file, name).then_some(file)
    };
    if !portable {
        if let Some(found) = detected.and_then(installed) {
            return Ok(found);
        }
    }
    installed("portable")
        .ok_or_else(|| io::Error::new(io::ErrorKind::NotFound, "compatible runtime unavailable"))
}

fn launch() -> io::Result<ExitCode> {
    let exe = env::current_exe()?;
    let mut args: Vec<_> = env::args_os().skip(1).collect();
    let forced = args.first().is_some_and(|s| s == "--command-portable");
    if forced {
        args.remove(0);
    }
    let program = select(
        &exe,
        detected(),
        forced || env::var_os("COMMAND_PORTABLE").as_deref() == Some("1".as_ref()),
        verified,
    )?;
    if env::var_os("COMMAND_SHOW_RUNTIME").is_some() {
        eprintln!("runtime {}", program.display());
    }
    let mut command = Command::new(&program);
    add_implicit_pack(&mut command, &exe, &args)?;
    command.args(args);
    #[cfg(unix)]
    {
        use std::os::unix::process::CommandExt;
        Err(command.exec())
    }
    #[cfg(windows)]
    {
        std::process::exit(command.status()?.code().unwrap_or(1))
    }
}

// With two competing defaults, only trust an explicit pack in a known
// argument position. Other options can consume "--main-pack" as their value.
#[cfg(target_os = "macos")]
fn studio_pack_selected(args: &[std::ffi::OsString]) -> bool {
    let mut options = args.iter().map(|arg| arg.to_str().unwrap_or_default());
    let path = |s: &str| {
        let s = s.trim();
        !s.is_empty() && !s.starts_with('-') && s != "++"
    };
    let first = match options.next() {
        Some("--headless" | "--windowed") => options.next(),
        Some("--path") if options.next().is_some_and(path) => options.next(),
        flag => flag,
    };
    if first != Some("--main-pack") || !options.next().is_some_and(path) {
        return false;
    }
    // A delimiter immediately after the pack starts user arguments. Farther
    // on it could be the value of another option, so refuse a second pack.
    let mut tail = options.peekable();
    matches!(tail.peek(), Some(&"--" | &"++")) || !tail.any(|arg| arg.trim() == "--main-pack")
}

fn add_implicit_pack(
    command: &mut Command,
    exe: &Path,
    args: &[std::ffi::OsString],
) -> io::Result<()> {
    // Only a Studio window with both pack names is ambiguous. Godot accepts
    // both user delimiters. Leave the legacy implicit-pack rule below intact.
    #[cfg(target_os = "macos")]
    if exe.ends_with("Contents/MacOS/Command Engine Studio") && !studio_pack_selected(args) {
        let resources = exe.parent().unwrap().parent().unwrap().join("Resources");
        let present = |name: &str| match fs::symlink_metadata(resources.join(name)) {
            Ok(_) => Ok(true),
            Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(false),
            Err(e) => Err(e),
        };
        if present("studio.pck")? && present("Command Engine Studio.pck")? {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                "conflicting Studio window and implicit game pack",
            ));
        }
    }
    if !args
        .iter()
        .take_while(|s| *s != "--")
        .any(|s| s == "--main-pack")
    {
        let folder = exe.parent().unwrap();
        #[cfg(target_os = "macos")]
        let folder = if folder.ends_with("Contents/MacOS") {
            folder.parent().unwrap().join("Resources")
        } else {
            folder.to_owned()
        };
        let mut name = if cfg!(windows) {
            exe.file_stem()
        } else {
            exe.file_name()
        }
        .unwrap()
        .to_owned();
        name.push(".pck");
        let pack = folder.join(name);
        if pack.is_file() {
            command.arg("--main-pack").arg(pack);
        }
    }
    Ok(())
}

fn main() -> io::Result<ExitCode> {
    launch()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn cpu() {
        assert_eq!(apple("Apple M3 Max\n"), Some("m3"));
        assert_eq!(apple("Apple M5 Pro"), Some("m5"));
        for other in ["Apple M30", "Apple M4", "Intel M3", ""] {
            assert_eq!(apple(other), None);
        }
        let model = b"Raspberry Pi 5 Model B Rev 1.0";
        let cpu =
            "processor : 0\nCPU part : 0xd0b\nFeatures : asimddp asimdhp atomics crc32 fphp lrcpc asimdrdm aes pmull sha1 sha2";
        assert!(pi(model, cpu));
        assert!(!pi(model, &cpu.replace("atomics", "")));
        assert!(!pi(
            model,
            &format!("{}\n\n{}", cpu, cpu.replace("0xd0b", "0xd03"))
        ));
        assert!(!pi(b"Raspberry Pi 4", cpu));
    }
    #[test]
    fn choices() {
        assert!(v3(&[true; 18]));
        for i in 0..18 {
            let mut bits = [true; 18];
            bits[i] = false;
            assert!(!v3(&bits));
        }
        let select = |path: &Path, detected: Option<&str>, portable| {
            super::select(path, detected, portable, |_, _| true)
        };
        let dir = env::temp_dir().join(format!("ces-runtime-{}", std::process::id()));
        fs::create_dir(&dir).unwrap();
        let exe = dir.join("two words");
        assert!(select(&exe, Some("m3"), false).is_err());
        let base = sibling(&exe, "portable");
        fs::hard_link(env::current_exe().unwrap(), &base).unwrap();
        assert_eq!(select(&exe, Some("m3"), false).unwrap(), base);
        for name in ["m3", "m5", "avx2", "a76"] {
            let opt = sibling(&exe, name);
            fs::hard_link(&base, &opt).unwrap();
            assert_eq!(
                super::select(&exe, Some(name), false, |_, kind| kind == "portable").unwrap(),
                base
            );
            assert_eq!(select(&exe, Some(name), false).unwrap(), opt);
            assert_eq!(select(&exe, Some(name), true).unwrap(), base);
        }
        assert_eq!(select(&exe, None, false).unwrap(), base);
        fs::remove_dir_all(dir).unwrap();
    }

    #[cfg(target_os = "macos")]
    #[test]
    fn studio_pack_boundary() {
        use std::ffi::OsString;
        use std::os::unix::fs::symlink;

        // Inspect argv only. The executable paths are deliberately absent.
        let check = |exe: &Path, args: &[&str], expected: Result<Option<&Path>, io::ErrorKind>| {
            let input: Vec<_> = args.iter().map(OsString::from).collect();
            let mut command = Command::new(exe);
            let result = add_implicit_pack(&mut command, exe, &input);
            match expected {
                Err(kind) => {
                    assert_eq!(result.unwrap_err().kind(), kind);
                    assert_eq!(command.get_args().count(), 0);
                }
                Ok(prefix) => {
                    result.unwrap();
                    command.args(&input);
                    let mut wanted = Vec::new();
                    if let Some(pack) = prefix {
                        wanted.extend([OsString::from("--main-pack"), pack.as_os_str().to_owned()]);
                    }
                    wanted.extend(input);
                    assert_eq!(command.get_args().collect::<Vec<_>>(), wanted);
                }
            }
        };

        let dir = env::temp_dir().join(format!("ces-pack-{}", std::process::id()));
        fs::create_dir(&dir).unwrap();
        let bundle = dir.join("Renamed.app/Contents");
        let resources = bundle.join("Resources");
        fs::create_dir_all(&resources).unwrap();
        let studio = bundle.join("MacOS/Command Engine Studio");
        let bootstrap = resources.join("Command Engine Studio.pck");
        let window = resources.join("studio.pck");
        fs::write(&bootstrap, b"bootstrap").unwrap();
        check(&studio, &[], Ok(Some(&bootstrap)));
        check(&studio, &["++", "--main-pack", "user"], Ok(None));
        fs::rename(&bootstrap, &window).unwrap();
        for args in [&[][..], &["--version"], &["build", "{}"]] {
            check(&studio, args, Ok(None));
        }
        fs::write(&bootstrap, b"unexpected").unwrap();
        let conflict = Err(io::ErrorKind::InvalidData);
        for args in [
            &[][..],
            &["--version"],
            &["build", "{}"],
            &["mcp"],
            &["--language", "--main-pack", "en"],
            &[" --main-pack ", "test.pck"],
            &["--headless", "--main-pack ", "test.pck"],
            &["--main-pack", "  ++ "],
            &["--main-pack", " --user "],
            &["--path", "--main-pack", "project"],
            &["--main-pack"],
            &["--main-pack", ""],
            &["--main-pack", "   "],
            &["--main-pack", "--headless"],
            &["--path", "  ", "--main-pack", "test.pck"],
            &["--main-pack", "test.pck", " --main-pack ", "other.pck"],
            &["--main-pack", "++", "user.pck"],
            &["--main-pack", "--", "user.pck"],
            &["--main-pack", "one.pck", "--main-pack", "two.pck"],
            &[
                "--main-pack",
                "one.pck",
                "--language",
                "++",
                "--main-pack",
                "two.pck",
            ],
            &[
                "--main-pack",
                "one.pck",
                "--language",
                "--",
                "--main-pack",
                "two.pck",
            ],
            &["build", "--", "--main-pack", "user.pck"],
            &["build", "{}", "++", "--main-pack", "user"],
        ] {
            check(&studio, args, conflict);
        }
        check(
            &studio,
            &["--main-pack", "explicit.pck", "--", "--main-pack"],
            Ok(None),
        );
        check(
            &studio,
            &["--main-pack", "explicit.pck", "++", "--main-pack"],
            Ok(None),
        );
        check(
            &studio,
            &["--headless", "--main-pack", "test.pck"],
            Ok(None),
        );
        check(
            &studio,
            &["--path", "project", "--main-pack", "test.pck"],
            Ok(None),
        );
        for name in ["Command", "Command Engine Studio.v2"] {
            let pack = resources.join(format!("{name}.pck"));
            fs::write(&pack, b"game").unwrap();
            check(
                &bundle.join("MacOS").join(name),
                &["++", "--main-pack"],
                Ok(None),
            );
            check(
                &bundle.join("MacOS").join(name),
                &["--", "--main-pack"],
                Ok(Some(&pack)),
            );
        }
        let loose = dir.join("Command Engine Studio.pck");
        fs::write(&loose, b"game").unwrap();
        fs::write(dir.join("studio.pck"), b"other").unwrap();
        check(
            &dir.join("Command Engine Studio"),
            &["--version"],
            Ok(Some(&loose)),
        );

        fs::remove_file(&bootstrap).unwrap();
        symlink("missing", &bootstrap).unwrap();
        check(&studio, &["--version"], conflict);
        fs::remove_file(&bootstrap).unwrap();
        symlink("studio.pck", &bootstrap).unwrap();
        check(&studio, &["build", "{}"], conflict);
        fs::remove_dir_all(dir).unwrap();
    }
}
