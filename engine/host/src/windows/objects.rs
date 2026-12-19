//! Read the intended verbose link from the dry run, then build only its inputs.
//! Godot alone cannot resolve the Studio binding command_physics_init.
use super::{absent, archive, regular, require, run};
use std::{
    env, fs,
    io::{self, Write},
    path::Path,
    process::Command,
};
const TARGET: &str = "bin/godot.windows.template_release.x86_64.llvm.exe";
pub(super) const RESOURCE: &str =
    "bin/obj/platform/windows/godot_res_template.windows.template_release.x86_64.llvm.o";
const PLAN: &str = include_str!("plan.txt");
pub(super) fn flags() -> impl Iterator<Item = &'static str> {
    PLAN.lines()
        .filter(|s| s.starts_with("-Wl,") || s.starts_with("-l") || *s == "-static")
}
fn plan() -> Vec<String> {
    PLAN.lines()
        .map(|s| {
            if s.ends_with(".o") || s.ends_with(".a") {
                let (name, ext) = s.rsplit_once('.').unwrap();
                format!("bin/obj/{name}.windows.template_release.x86_64.llvm.{ext}")
            } else {
                s.to_string()
            }
        })
        .collect()
}
#[cfg(test)]
fn inputs() -> Vec<String> {
    plan()
        .into_iter()
        .filter(|s| s.starts_with("bin/obj/"))
        .collect()
}
fn check_args(args: &[String]) -> io::Result<()> {
    let mut args = args.iter();
    while let Some(s) = args.next() {
        let jobs = if s == "-j" || s == "--jobs" {
            Some(args.next().map_or("", String::as_str))
        } else {
            s.strip_prefix("-j").or_else(|| s.strip_prefix("--jobs="))
        };
        let valid = match jobs {
            Some(n) => n.parse::<u32>().is_ok_and(|n| n > 0),
            None => s.split_once('=').is_some_and(|(key, _)| {
                !key.is_empty() && key.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_')
            }),
        };
        require(valid, "expected a Windows SCons assignment or job count")?;
    }
    Ok(())
}

pub(super) fn build(work: &Path, args: &[String]) -> io::Result<()> {
    check_args(args)?;
    require(
        env::var_os("SCONSFLAGS").is_none_or(|s| s.is_empty()),
        "unset SCONSFLAGS for Windows",
    )?;
    require(
        work.parent() == Some(Path::new("bin"))
            && work
                .file_name()
                .is_some_and(|n| n.to_string_lossy().starts_with(".windows-"))
            && work.symlink_metadata()?.is_dir()
            && work.canonicalize()? == env::current_dir()?.canonicalize()?.join(work),
        "expected a private bin/.windows-* folder",
    )?;
    absent(Path::new("bin/kit-windows"))?;
    absent(Path::new(TARGET))?;
    let log = work.join("plan.log");
    run(Command::new("scons")
        .args(args)
        .args(["--dry-run", TARGET])
        .stdout(fs::File::create_new(&log)?))?;
    let astc = args
        .iter()
        .filter_map(|s| s.strip_prefix("module_astcenc_enabled="))
        .next_back()
        .unwrap_or("no");
    let paths = confirm(&fs::read_to_string(log)?, astc == "yes")?;
    for input in &paths {
        absent(Path::new(input))?;
    }
    run(Command::new("scons")
        .args(args)
        .args(&paths)
        .stdout(fs::File::create_new(work.join("objects.log"))?))?;
    absent(Path::new(TARGET))?;

    let expected = archive::expand(Path::new("bin"), &paths)?;
    let kit = work.join("kit");
    fs::create_dir(&kit)?;
    let engine = kit.join("engine.a");
    run(Command::new("x86_64-w64-mingw32-ar")
        .arg("qcL")
        .arg(&engine)
        .args(paths.iter().filter(|s| s.as_str() != RESOURCE)))?;
    require(
        archive::read(&engine, None)? == expected,
        "Windows archive differs from planned inputs",
    )?;
    for (src, dst) in [
        (RESOURCE, "resource.o"),
        ("thirdparty/zlib/zlib.h", "zlib.h"),
        ("thirdparty/zlib/zconf.h", "zconf.h"),
    ] {
        regular(Path::new(src))?;
        let dest = kit.join(dst);
        fs::copy(src, &dest)?;
        require(
            fs::read(src)? == fs::read(dest)?,
            "Windows kit copy mismatch",
        )?;
    }
    writeln!(
        fs::File::create_new(kit.join("flags"))?,
        "{}",
        flags().collect::<Vec<_>>().join(" ")
    )?;
    eprintln!(
        "Windows kit contains {} verified members in link order",
        expected.len()
    );
    Ok(())
}

fn confirm(log: &str, astc: bool) -> io::Result<Vec<String>> {
    let normalized = log.replace('\\', "/");
    let mut links = normalized.lines().filter(|s| s.contains(TARGET));
    let mut words = links.next().unwrap_or_default().split_ascii_whitespace();
    require(
        links.next().is_none()
            && words
                .next()
                .is_some_and(|s| s.ends_with("clang++") || s.ends_with("clang++.exe")),
        "expected one Windows link",
    )?;
    let args: Vec<_> = words.collect();
    const ASTC: &str = "bin/obj/modules/libmodule_astcenc.windows.template_release.x86_64.llvm.a";
    let mut expected = plan();
    if astc {
        let index = args
            .iter()
            .position(|s| *s == ASTC)
            .ok_or_else(|| io::Error::other("missing ASTC module"))?;
        require(
            index > 0
                && index < expected.len()
                && expected[index - 1].starts_with("bin/obj/modules/libmodule"),
            "misplaced ASTC input",
        )?;
        expected.insert(index, ASTC.to_owned());
    }
    require(
        args == expected,
        "unexpected Windows target, inputs or flags",
    )?;
    Ok(expected
        .into_iter()
        .filter(|s| s.starts_with("bin/obj/"))
        .collect())
}
#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn exactly_one_link() {
        let link = format!("clang++ {}", plan().join(" "));
        let windows = link.replace('/', "\\");
        confirm(&link, false).unwrap();
        confirm(&windows, false).unwrap();
        let added = link.replace("bin/obj/modules/libmodule_voxel", "bin/obj/modules/libmodule_astcenc.windows.template_release.x86_64.llvm.a bin/obj/modules/libmodule_voxel");
        assert_eq!(confirm(&added, true).unwrap().len(), 66);
        assert!(confirm(&added, false).is_err());
        assert!(confirm(&link, true).is_err());
        for bad in [
            String::new(),
            format!("{link}\n{windows}"),
            format!("{link} -o {TARGET}"),
            link.replace("core/libcore", "../libcore"),
            link.replace("command.", "duplicate."),
            link.replace(TARGET, &format!("{TARGET}.old")),
            format!("{link} @other"),
            format!("{link} {RESOURCE}"),
            link.replace(RESOURCE, ""),
            format!("{link} -Wl,-o,out"),
            link.replace("-ld3d9", ""),
            link.replace("modules/libmodule_voxel", "modules/libmodule_other"),
        ] {
            assert!(confirm(&bad, false).is_err(), "{bad}");
        }
    }

    #[test]
    fn no_unrequested_targets() {
        check_args(&["platform=windows".into(), "-j6".into(), "key=value".into()]).unwrap();
        for bad in [
            "--dry-run",
            "-n",
            "--ignore-errors",
            "-i",
            "--jobs=0",
            TARGET,
            "all",
            "--file=abc",
        ] {
            assert!(check_args(&[bad.into()]).is_err());
        }
    }

    #[test]
    #[ignore = "requires original bin/obj, kit and SCons log"]
    fn archived_plan_and_members() {
        let bin = std::path::PathBuf::from(env::var_os("WINDOWS_ARCHIVED_BIN").unwrap());
        confirm(
            &fs::read_to_string(bin.join("kit-windows.log")).unwrap(),
            false,
        )
        .unwrap();
        assert_eq!(inputs().len(), 65);
        assert!(fs::read_to_string(bin.join("kit-windows/flags"))
            .unwrap()
            .split_ascii_whitespace()
            .eq(flags()));
        assert_eq!(
            fs::read(bin.parent().unwrap().join(RESOURCE)).unwrap(),
            fs::read(bin.join("kit-windows/resource.o")).unwrap()
        );
        let members = archive::expand(&bin, &inputs()).unwrap();
        assert_eq!(members.len(), 2473);
        assert!(archive::read(&bin.join("kit-windows/engine.a"), None).unwrap() == members);
    }
}
