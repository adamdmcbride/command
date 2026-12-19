//! Local Windows production and separately authorized offline delivery.
//! The retired PC relay has no path into this module.
mod archive;
#[cfg(target_os = "macos")]
mod delivery;
mod objects;
#[allow(dead_code)]
mod pe {
    pub(super) fn verify(file: &std::path::Path) -> std::io::Result<()> {
        let count = read(file).map_err(std::io::Error::other)?.len();
        eprintln!("{count} imports checked in {}", file.display());
        Ok(())
    }
    include!("../../check_windows_imports.rs");
}

use std::{
    ffi::OsString,
    fs, io,
    path::{Path, PathBuf},
    process::Command,
};

fn require(ok: bool, cause: &str) -> io::Result<()> {
    if !ok {
        return Err(io::Error::other(cause));
    }
    Ok(())
}

fn regular(path: &Path) -> io::Result<()> {
    let meta = path.symlink_metadata()?;
    require(
        meta.is_file() && meta.len() > 0,
        &format!("invalid {}", path.display()),
    )
}

fn absent(path: &Path) -> io::Result<()> {
    require(
        matches!(path.symlink_metadata(), Err(e) if e.kind() == io::ErrorKind::NotFound),
        &format!("need fresh {}", path.display()),
    )
}

fn run(cmd: &mut Command) -> io::Result<()> {
    let status = cmd.status()?;
    require(
        status.success(),
        &format!("{:?} returned {status}", cmd.get_program()),
    )
}

// These are the actual inputs of build.sh, including the Rust simulation
// library. Never substitute whatever a partially successful find printed.
const ARCHIVES: [&str; 7] = [
    "engine/libcommand_binding.a",
    "engine/libcommand.a",
    "engine/libgodot-cpp.a",
    "battle/sim/libbarsim_platform.a",
    "battle/sim/libbarsim_core.a",
    "battle/sim/libbarsim_zlib.a",
    "battle/sim/liblockstep.a",
];

fn definition(text: &str) -> io::Result<()> {
    let mut rows = text
        .lines()
        .map(|s| s.split_ascii_whitespace().collect::<Vec<_>>())
        .filter(|v| v.last() == Some(&"command_physics_init"));
    require(
        matches!(rows.next().as_deref(), Some([addr, "T", _]) if addr.bytes().all(|b| b.is_ascii_hexdigit()))
            && rows.next().is_none(),
        "expected one command_physics_init definition",
    )
}

fn link(kit: &Path, out: &Path) -> io::Result<()> {
    let resource = kit.join("resource.o");
    let engine = kit.join("engine.a");
    let flags = kit.join("flags");
    let libs = ARCHIVES.map(|rel| out.join(rel));
    for p in [&resource, &engine, &flags].into_iter().chain(&libs) {
        regular(p)?;
    }
    require(
        fs::read_to_string(flags)?
            .split_ascii_whitespace()
            .eq(objects::flags()),
        "unrecognized Windows engine flags",
    )?;
    let nm = Command::new("x86_64-w64-mingw32-nm")
        .args(["-g", "--defined-only"])
        .arg(&libs[0])
        .output()?;
    require(nm.status.success(), "cannot inspect Windows binding")?;
    definition(std::str::from_utf8(&nm.stdout).map_err(io::Error::other)?)?;
    let stage = out.join("engine/windows-link");
    fs::create_dir(&stage)?;
    let exe = stage.join("game.exe");
    // Force extraction and resolution even when a stale engine omits its own reference.
    run(Command::new("x86_64-w64-mingw32-clang++")
        .args(["-O3", "-Wl,-u,command_physics_init"])
        .arg(resource)
        .arg(engine)
        .args(libs)
        .args(objects::flags())
        .args([
            "-lntdll",
            "-luserenv",
            "-Wl,--no-insert-timestamp,--build-id=none",
            "-static",
            "-s",
            "-o",
        ])
        .arg(&exe))?;
    pe::verify(&exe)?;
    fs::rename(exe, out.join("game.exe"))
}

pub(super) fn dispatch(argv: impl Iterator<Item = OsString>) -> io::Result<()> {
    let args = argv
        .map(|x| {
            x.into_string()
                .map_err(|_| io::Error::other("expected UTF-8 arguments"))
        })
        .collect::<io::Result<Vec<_>>>()?;
    let a = args.iter().map(String::as_str).collect::<Vec<_>>();
    match a.as_slice() {
        ["objects", work, ..] => objects::build(&PathBuf::from(work), &args[2..]),
        ["link", kit, out] => link(Path::new(kit), Path::new(out)),
        #[cfg(target_os = "macos")]
        ["build", root, engine, setup] => delivery::build(Path::new(root),engine,setup),
        #[cfg(target_os = "macos")]
        ["accept", from, kits, receipt, player] => delivery::accept(Path::new(from), Path::new(kits),receipt,player),
        _ => Err(io::Error::other("windows build ROOT ENGINE_COMMIT SETUP_SHA256 | windows accept RETURN KITS RECEIPT_SHA256 PLAYER_SHA256")),
    }
}

#[test]
fn require_one_real_definition() {
    let row = "00000d30 T command_physics_init";
    definition(row).unwrap();
    for bad in [
        "",
        "03 T command_physics_init2",
        " U command_physics_init",
        &format!("{row}\n{row}"),
    ] {
        assert!(definition(bad).is_err());
    }
}
