//! Stage an installable Linux desktop package. Run dpkg-deb on the resulting
//! directory on Linux. The authoring app and the standalone player differ.
use std::{
    env, fs,
    io::{self, Read},
    path::Path,
};

const VERSION: &str = env!("CARGO_PKG_VERSION");

#[cfg(unix)]
fn normalize(dir: &Path) -> io::Result<()> {
    use std::os::unix::fs::PermissionsExt;
    fs::set_permissions(dir, fs::Permissions::from_mode(0o755))?;
    for item in fs::read_dir(dir)? {
        let item = item?;
        let kind = item.file_type()?;
        if kind.is_dir() {
            normalize(&item.path())?;
        } else if kind.is_file() {
            let executable = item.file_name() == "ces" || item.file_name() == "game";
            fs::set_permissions(item.path(), fs::Permissions::from_mode(if executable { 0o755 } else { 0o644 }))?;
        }
    }
    Ok(())
}

fn check_elf(path: &Path, machine: u16) -> io::Result<()> {
    let mut header = [0u8; 20];
    fs::File::open(path)?.read_exact(&mut header)?;
    if &header[..6] != b"\x7fELF\x02\x01" || u16::from_le_bytes([header[18], header[19]]) != machine
    {
        return Err(io::Error::other(format!(
            "wrong ELF architecture: {}",
            path.display()
        )));
    }
    Ok(())
}

#[cfg(unix)]
fn stage(root: &Path, target: &str, author: &Path, player: &Path, out: &Path) -> io::Result<()> {
    use std::os::unix::fs::symlink;
    let (arch, machine, kit, libc) = match target {
        "linux" => ("amd64", 62, "linux", "2.36"),
        "pi" => ("arm64", 183, "linux-arm", "2.41"),
        _ => return Err(io::Error::other("choose linux or pi")),
    };
    for exe in [author, player] {
        check_elf(exe, machine)?;
    }
    if fs::canonicalize(author)? == fs::canonicalize(player)? {
        return Err(io::Error::other("supply the separate game player"));
    }
    fs::create_dir(out)?;
    let app = out.join("usr/lib/command-engine-studio");
    let window = app.join("window");
    let kits = app.join("kits").join(kit);
    let desktop = out.join("usr/share/applications");
    for dir in [
        &kits,
        &window.join(".godot"),
        &desktop,
        &out.join("usr/bin"),
        &out.join("DEBIAN"),
    ] {
        fs::create_dir_all(dir)?;
    }
    for (exe, to) in [(author, app.join("ces")), (player, kits.join("game"))] {
        fs::copy(exe, &to)?;
    }
    symlink("../lib/command-engine-studio/ces", out.join("usr/bin/ces"))?;
    for name in ["main.gd", "release.gd", "main.tscn", "project.godot"] {
        fs::copy(root.join("app").join(name), window.join(name))?;
    }
    fs::write(
        window.join(".godot/global_script_class_cache.cfg"),
        "list=Array[Dictionary]([])\n",
    )?;
    for name in ["LICENSE", "THIRD_PARTY.md"] {
        fs::copy(root.join(name), app.join(name))?;
    }
    fs::write(desktop.join("command-engine-studio.desktop"),
        "[Desktop Entry]\nType=Application\nName=Command Engine Studio\nExec=/usr/bin/ces\nTerminal=false\nCategories=Development;Game;\n")?;
    fs::write(out.join("DEBIAN/control"), format!(
        "Package: command-engine-studio\nVersion: {VERSION}\nArchitecture: {arch}\nSection: devel\nPriority: optional\nMaintainer: Command Engine Studio <2616962+adamdmcbride@users.noreply.github.com>\nDepends: libc6 (>= {libc}), libvulkan1, mesa-vulkan-drivers | vulkan-icd, libx11-6, libxext6, libxcursor1, libxi6, libxrandr2, libxinerama1, libxrender1, libxkbcommon0, libfontconfig1, fonts-dejavu-core, fonts-noto-cjk, curl, ca-certificates, zlib1g\nDescription: Command Engine Studio with CLI, MCP and local game exports\n"))?;
    normalize(out)
}

#[cfg(unix)]
fn main() -> io::Result<()> {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [platform, app, player, out] = args.as_slice() else {
        return Err(io::Error::other(
            "studio-linux linux|pi AUTHOR PLAYER NEW_ROOT (run inside studio/)",
        ));
    };
    stage(
        Path::new("."),
        platform.to_str().unwrap_or(""),
        Path::new(app),
        Path::new(player),
        Path::new(out),
    )
}

#[test]
fn rejects_wrong_architecture() {
    let path = env::temp_dir().join(format!("ces-elf-{}", std::process::id()));
    let mut header = [0u8; 20];
    header[..6].copy_from_slice(b"\x7fELF\x02\x01");
    header[18] = 183;
    fs::write(&path, header).unwrap();
    assert!(check_elf(&path, 183).is_ok());
    assert!(check_elf(&path, 62).is_err());
    fs::remove_file(path).unwrap();
}

#[cfg(not(unix))]
fn main() -> io::Result<()> {
    Err(io::Error::other("stage Linux packages on a Unix host"))
}
