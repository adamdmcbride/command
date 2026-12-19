//! Link only a complete Studio Mac kit. Keep the last verified output until
//! its replacement has been signed, published and read back successfully.
use std::{
    env,
    ffi::CString,
    fs, io,
    os::unix::{ffi::OsStrExt, fs::MetadataExt},
    path::{Path, PathBuf},
    process::Command,
};
type Result<T> = io::Result<T>;

fn require(ok: bool, why: &str) -> Result<()> {
    if ok {
        Ok(())
    } else {
        Err(io::Error::other(why))
    }
}

fn regular(path: &Path) -> Result<fs::Metadata> {
    let meta = path.symlink_metadata()?;
    require(
        meta.is_file() && meta.len() != 0,
        &format!("invalid input {}", path.display()),
    )?;
    Ok(meta)
}

fn run(command: &mut Command) -> Result<()> {
    let status = command.status()?;
    require(status.success(), &format!("{command:?} returned {status}"))
}

fn inputs(out: &Path) -> Result<Vec<PathBuf>> {
    require(
        out.join("battle").symlink_metadata()?.is_dir(),
        "invalid battle build",
    )?;
    let mut paths = Vec::new();
    for (dir, expected) in [
        (
            "engine",
            ["libcommand.a", "libcommand_binding.a", "libgodot-cpp.a"],
        ),
        (
            "battle/sim",
            ["libbarsim_core.a", "libbarsim_platform.a", "liblockstep.a"],
        ),
    ] {
        let root = out.join(dir);
        require(
            root.symlink_metadata()?.is_dir(),
            "invalid archive directory",
        )?;
        let mut entries = Vec::new();
        for item in fs::read_dir(&root)? {
            let path = item?.path();
            if path.extension().is_some_and(|e| e == "a") {
                regular(&path)?;
                entries.push(path);
            }
        }
        // Preserve the simulation build's directory order, as in the original link.
        if dir == "engine" {
            entries.sort();
        }
        require(
            entries.len() == expected.len()
                && expected
                    .iter()
                    .all(|name| entries.contains(&root.join(name))),
            &format!("incomplete or unexpected archive set in {}", root.display()),
        )?;
        paths.extend(entries);
    }
    Ok(paths)
}

fn cesium(prefix: Option<PathBuf>, deps: Option<PathBuf>) -> Result<Vec<PathBuf>> {
    if prefix.is_none() && deps.is_none() {
        return Ok(Vec::new());
    }
    let mut paths = Vec::new();
    for (base, required) in [(prefix, "libCesium3DTilesSelection.a"), (deps, "libspdlog.a")] {
        let base = base.ok_or_else(|| io::Error::other("need both Cesium install directories"))?;
        require(base.is_absolute(), "need absolute Cesium install directories")?;
        let lib = base.join("lib");
        regular(&lib.join(required))?;
        for entry in fs::read_dir(lib)? {
            let path = entry?.path();
            if path.extension().is_some_and(|ext| ext == "a") {
                regular(&path)?;
                paths.push(path);
            }
        }
    }
    paths.sort();
    Ok(paths)
}

fn flags(text: &str, sdk: &str) -> Result<Vec<String>> {
    let raw = text.strip_suffix('\n').unwrap_or(text);
    require(
        !raw.contains(['\n', '\r'])
            && !sdk.contains(['\n', '\r'])
            && sdk.starts_with('/')
            && Path::new(sdk)
                .file_name()
                .and_then(|n| n.to_str())
                .and_then(|n| n.strip_prefix("MacOSX"))
                .and_then(|n| n.strip_suffix(".sdk"))
                .is_some_and(|v| {
                    v.is_empty()
                        || v.split('.')
                            .all(|s| !s.is_empty() && s.bytes().all(|b| b.is_ascii_digit()))
                }),
        "invalid Mac link flags or SDK",
    )?;
    let mut words = raw.split_ascii_whitespace();
    let (mut root, mut lib) = (false, false);
    let mut args = Vec::new();
    while let Some(word) = words.next() {
        args.push(word.to_owned());
        match word {
            "-isysroot" => {
                require(
                    !root && words.next() == Some("SDK"),
                    "expected one SDK placeholder",
                )?;
                args.push(sdk.to_owned());
                root = true;
            }
            "-framework" => {
                let name = words.next().unwrap_or("");
                require(
                    !name.is_empty()
                        && name.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_'),
                    "invalid framework",
                )?;
                args.push(name.to_owned());
                lib = true;
            }
            v if v.strip_prefix("-l").is_some_and(|name| {
                name.as_bytes()
                    .first()
                    .is_some_and(u8::is_ascii_alphanumeric)
                    && name
                        .bytes()
                        .all(|c| c.is_ascii_alphanumeric() || b"_+.-".contains(&c))
                    && !name.contains("..")
            }) =>
            {
                lib = true
            }
            // The 4.8 Mac kit sets an 8 MiB stack and strips debug and local symbols.
            "-Wl,-stack_size,0x800000"
            | "-Wl,-S"
            | "-Wl,-x"
            | "-Wl,-dead_strip"
            | "-Wl,-no_warn_duplicate_libraries"
            | "-Wl,-headerpad_max_install_names" => {}
            _ => {
                return Err(io::Error::other(format!(
                    "unexpected Mac link input {word}"
                )))
            }
        }
    }
    require(root && lib, "Mac kit needs SDK and libraries")?;
    Ok(args)
}

// Darwin sys/stdio.h. Both paths are on the same volume. EXCL prevents an
// unexpected first destination from being overwritten. SWAP keeps the old one.
fn exchange(from: &Path, to: &Path, swap: bool) -> Result<()> {
    extern "C" {
        fn renamex_np(from: *const i8, to: *const i8, flags: u32) -> i32;
    }
    let from = CString::new(from.as_os_str().as_bytes())?;
    let to = CString::new(to.as_os_str().as_bytes())?;
    // Both terminated strings stay alive for this synchronous call.
    let rc = unsafe { renamex_np(from.as_ptr(), to.as_ptr(), if swap { 2 } else { 4 }) };
    if rc == 0 {
        Ok(())
    } else {
        Err(io::Error::last_os_error())
    }
}

fn addons(base: &Path) -> Result<()> {
    let root = base.join("addons");
    let files = root.join("bar-recoil");
    let names = [
        "README.md",
        "addon.json",
        "play.gd",
        "runner",
        "test_runner.py",
    ];
    require(
        root.symlink_metadata()?.is_dir()
            && files.symlink_metadata()?.is_dir()
            && fs::read_dir(&root)?.count() == 1
            && fs::read_dir(&files)?.count() == names.len(),
        "unrecognized or missing addons, preserve the previous build",
    )?;
    for name in names {
        let copy = files.join(name);
        let original = Path::new("addons/bar-recoil").join(name);
        let meta = regular(&copy)?;
        regular(&original)?;
        require(
            (name != "runner" || meta.mode() & 0o111 != 0)
                && fs::read(&copy)? == fs::read(original)?,
            &format!("addon changed: {}", copy.display()),
        )?;
    }
    Ok(())
}

fn identity(path: &Path) -> Result<Option<(u64, u64)>> {
    match path.symlink_metadata() {
        Ok(m) => Ok(Some((m.dev(), m.ino()))),
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(None),
        Err(e) => Err(e),
    }
}

// The build owner holds the output directory exclusively. Recheck identity
// across verification and before rollback so a changed path is never removed.
fn publish(stage: &Path, dest: &Path, verify: impl Fn(&Path) -> Result<()>) -> Result<()> {
    let meta = stage.symlink_metadata()?;
    let new = Some((meta.dev(), meta.ino()));
    let prior = identity(dest)?;
    let swap = match dest.symlink_metadata() {
        Ok(old) => {
            require(
                old.file_type() == meta.file_type() && (old.is_dir() || old.is_file()),
                "unexpected Mac destination",
            )?;
            if old.is_dir() {
                regular(&dest.join("ces"))?;
                addons(dest)?;
                for entry in fs::read_dir(dest)? {
                    let path = entry?.path();
                    require(
                        path == dest.join("ces") || path == dest.join("addons"),
                        "unrecognized dist contents",
                    )?;
                }
            }
            true
        }
        Err(e) if e.kind() == io::ErrorKind::NotFound => false,
        Err(e) => return Err(e),
    };
    verify(stage)?;
    require(
        identity(dest)? == prior && identity(stage)? == new,
        "output changed during staging",
    )?;
    exchange(stage, dest, swap)?;
    if let Err(error) = verify(dest) {
        require(
            identity(dest)? == new && identity(stage)? == prior,
            "output changed during readback, preserve both paths",
        )?;
        exchange(dest, stage, swap).map_err(|e| {
            io::Error::other(format!(
                "readback failed ({error}), rollback failed ({e}), preserve {}",
                stage.display()
            ))
        })?;
        return Err(error);
    }
    require(
        identity(dest)? == new && identity(stage)? == prior,
        "output changed after publication, preserve both paths",
    )?;
    if swap {
        let cleanup = if meta.is_dir() {
            addons(stage).and_then(|_| fs::remove_dir_all(stage))
        } else {
            fs::remove_file(stage)
        };
        if let Err(error) = cleanup {
            eprintln!(
                "installed, prior output cleanup incomplete at {} ({error})",
                stage.display()
            );
        }
    }
    Ok(())
}

fn main() -> Result<()> {
    let mut args = env::args().skip(1);
    let (Some(kit), Some(out), Some(arch), Some(mode), None) = (
        args.next(),
        args.next(),
        args.next(),
        args.next(),
        args.next(),
    ) else {
        return Err(io::Error::other("usage: mac-link KIT OUT ARCH dist|game"));
    };
    require(
        matches!(arch.as_str(), "arm64" | "x86_64") && matches!(mode.as_str(), "dist" | "game"),
        "unknown Mac target",
    )?;
    let (kit, out) = (Path::new(&kit), Path::new(&out));
    let engine = kit.join("engine.o");
    regular(&engine)?;
    regular(&kit.join("flags"))?;
    let sdk = Command::new("/usr/bin/xcrun")
        .args(["--sdk", "macosx"])
        .arg("--show-sdk-path")
        .output()?;
    require(sdk.status.success(), "cannot select Mac SDK")?;
    let sdk = std::str::from_utf8(&sdk.stdout).map_err(io::Error::other)?;
    let sdk = sdk.strip_suffix('\n').unwrap_or(sdk);
    require(Path::new(sdk).is_dir(), "missing Mac SDK")?;
    let options = flags(&fs::read_to_string(kit.join("flags"))?, sdk)?;
    let mut archives = inputs(out)?;
    let tiles = cesium(
        env::var_os("COMMAND_CESIUM_PREFIX").map(PathBuf::from),
        env::var_os("COMMAND_CESIUM_DEPS").map(PathBuf::from),
    )?;
    let frameworks = if tiles.is_empty() {
        &[][..]
    } else {
        &["-framework", "CoreFoundation"][..]
    };
    archives.extend(tiles);
    let dist = mode == "dist";
    let dest = if dist {
        PathBuf::from("dist")
    } else {
        out.join("game")
    };
    let work = dest.with_file_name(format!(".studio-link-{}", std::process::id()));
    fs::create_dir(&work)?;
    let stage = work.join(&mode);
    if dist {
        fs::create_dir(&stage)?;
    }
    let binary = |root: &Path| {
        if dist {
            root.join("ces")
        } else {
            root.to_owned()
        }
    };
    let exe = binary(&stage);
    run(Command::new("/usr/bin/clang++")
        .args(["-arch", &arch, "-mmacosx-version-min=13.0", "-O3"])
        .arg(engine)
        .args(archives)
        .args(frameworks)
        .args(options)
        .args(["-Wl,-dead_strip", "-o"])
        .arg(&exe))?;
    run(Command::new("/usr/bin/strip").arg("-x").arg(&exe))?;
    run(Command::new("/usr/bin/codesign")
        .args(["-f", "-s", "-"])
        .arg(&exe))?;
    if dist {
        run(Command::new("/bin/cp")
            .args(["-R", "addons"])
            .arg(stage.join("addons")))?;
    }
    let before = regular(&exe)?;
    publish(&stage, &dest, |root| {
        let program = binary(root);
        let actual = regular(&program)?;
        require(
            (before.dev(), before.ino(), before.len())
                == (actual.dev(), actual.ino(), actual.len()),
            "Mac executable changed",
        )?;
        if dist {
            addons(root)?;
        }
        run(Command::new("/usr/bin/lipo")
            .arg(&program)
            .args(["-verify_arch", &arch]))?;
        run(Command::new("/usr/bin/codesign")
            .args(["--verify", "--strict"])
            .arg(program))
    })?;
    if let Err(error) = fs::remove_dir(&work) {
        eprintln!(
            "installed, check temporary directory {} ({error})",
            work.display()
        );
    }
    println!("{} installed at {}", before.len(), binary(&dest).display());
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cesium_requires_a_complete_pair() {
        assert!(cesium(None, None).unwrap().is_empty());
        assert!(cesium(Some("/missing".into()), None).is_err());
        assert!(cesium(None, Some("/missing".into())).is_err());
        assert!(cesium(Some("relative".into()), Some("relative".into())).is_err());
    }

    #[test]
    fn accepts_stable_mac_kit_flags_without_extra_linker_arguments() {
        let sdk = "/Mac OS/MacOSX.sdk";
        let kit = "-isysroot SDK -Wl,-stack_size,0x800000 -framework Cocoa -Wl,-S -Wl,-x -Wl,-dead_strip -lpthread -lz";
        let args = flags(kit, sdk).unwrap();
        assert_eq!(args.join(" "), kit.replace("SDK", sdk));
        for extra in [
            "-Wl,-stack_size,0",
            "-Wl,-stack_size,0x800000,-o,old",
            "-Wl,-x,-map,out",
            "-Wl,-S,-o,old",
        ] {
            assert!(flags(&format!("{kit} {extra}"), sdk).is_err());
        }
    }

    #[test]
    fn checks_one_sdk_and_libraries() {
        assert!(flags("-isysroot SDK -lz", "/a/iPhoneOS.sdk").is_err());
        let sdk = "/Mac OS/MacOSX.sdk";
        assert_eq!(
            flags("-isysroot SDK -framework Cocoa -lz\n", sdk).unwrap(),
            ["-isysroot", sdk, "-framework", "Cocoa", "-lz"]
        );
        for raw in [
            "",
            "-lz",
            "-isysroot SDK",
            "-isysroot SDK -lz -isysroot SDK",
            "-isysroot SDK -lz\n-Wl,a",
            "-isysroot SDK -framework",
            "-isysroot SDK -lz -o old",
            "-isysroot SDK -lz -Wl,-map,dist/ces",
            "-isysroot SDK -lz -Wl,-o,dist/ces",
            "-isysroot SDK -l../dist/ces",
            "-isysroot SDK -lz,-map,dist/ces",
        ] {
            assert!(flags(raw, sdk).is_err(), "{raw}");
        }
    }

    #[test]
    fn failure_after_swap_preserves_prior_bytes() {
        let dir = env::temp_dir().join(format!("studio-swap-{}", std::process::id()));
        fs::create_dir(&dir).unwrap();
        let (from, to) = (dir.join("stage"), dir.join("game"));
        fs::write(&from, "new").unwrap();
        let fail = |path: &Path| require(path != to, "injected readback failure");
        assert!(publish(&from, &to, fail).is_err());
        assert!(!to.exists());
        fs::write(&to, "old").unwrap();
        let displaced = dir.join("previous");
        assert!(publish(&from, &to, |_| {
            fs::rename(&to, &displaced)?;
            fs::write(&to, "another writer")
        })
        .is_err());
        assert_eq!(fs::read(&to).unwrap(), b"another writer");
        fs::rename(&displaced, &to).unwrap();
        assert!(publish(&from, &to, fail).is_err());
        assert_eq!(fs::read(&to).unwrap(), b"old");
        assert_eq!(fs::read(&from).unwrap(), b"new");
        publish(&from, &to, |_| Ok(())).unwrap();
        assert_eq!(fs::read(&to).unwrap(), b"new");
        assert!(!from.exists());
        fs::remove_dir_all(dir).unwrap();
    }
}
