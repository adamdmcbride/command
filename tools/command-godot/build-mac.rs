//! Bootstrap the Apple Silicon Studio and its web exporter from a public Git clone.
//! Run from the repository root, with a new sibling directory for dependencies.
use std::{env, fs, io, path::Path, process::Command};

const CPP: &str = "7d69bf214ce5f4bd2a75ce9047f606bdd536e679";

// kit.sh combines these SCons objects into bin/kit/engine.o. A Studio-only
// rebuild links that file directly. Never follow links or touch a shared cache.
fn trim_objects(dir: &Path) -> io::Result<u64> {
    if !dir.symlink_metadata()?.is_dir() {
        return Err(io::Error::other("expected a generated object directory"));
    }
    let mut bytes = 0;
    for entry in fs::read_dir(dir)? {
        let entry = entry?;
        let kind = entry.file_type()?;
        let path = entry.path();
        if kind.is_dir() {
            bytes += trim_objects(&path)?;
        } else if kind.is_file()
            && matches!(path.extension().and_then(|s| s.to_str()), Some("o" | "a"))
        {
            let size = entry.metadata()?.len();
            fs::remove_file(path)?;
            bytes += size;
        }
    }
    Ok(bytes)
}

fn finish_build(godot: &Path, keep: bool) -> io::Result<u64> {
    if keep {
        return Ok(0);
    }
    let bin = godot.join("bin");
    for dir in [godot, &bin, &bin.join("kit")] {
        if !dir.symlink_metadata()?.is_dir() {
            return Err(io::Error::other("unexpected build directory"));
        }
    }
    for name in ["engine.o", "flags"] {
        let info = bin.join("kit").join(name).symlink_metadata()?;
        if !info.is_file() || info.len() == 0 {
            return Err(io::Error::other("incomplete kit"));
        }
    }
    trim_objects(&bin.join("obj"))
}

fn run(cmd: &mut Command) -> io::Result<()> {
    let status = cmd
        .status()
        .map_err(|e| io::Error::other(format!("cannot run {:?}: {e}", cmd.get_program())))?;
    if !status.success() {
        return Err(io::Error::other(format!("{cmd:?} exited with {status}")));
    }
    Ok(())
}

fn main() -> io::Result<()> {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [dest] = args.as_slice() else {
        return Err(io::Error::other("usage: build-mac NEW_DIRECTORY"));
    };
    if !cfg!(all(target_os = "macos", target_arch = "aarch64")) {
        return Err(io::Error::other("run on an Apple Silicon Mac"));
    }
    let root = env::current_dir()?;
    let dest = Path::new(dest);
    let work = dest
        .parent()
        .filter(|p| !p.as_os_str().is_empty())
        .unwrap_or(Path::new("."))
        .canonicalize()?
        .join(
            dest.file_name()
                .ok_or_else(|| io::Error::other("expected a new directory"))?,
        );
    for path in [&root, &work] {
        if path
            .as_os_str()
            .as_encoded_bytes()
            .iter()
            .any(u8::is_ascii_whitespace)
        {
            return Err(io::Error::other(
                "use paths without spaces for the native build",
            ));
        }
    }
    let jobs: usize = env::var("JOBS")
        .unwrap_or_else(|_| "8".into())
        .parse()
        .ok()
        .filter(|n| *n > 0)
        .ok_or_else(|| io::Error::other("expected positive JOBS"))?;
    // Standalone LLVM needs the Apple SDK for native Box3D headers.
    let sdk_query = Command::new("xcrun")
        .args(["--sdk", "macosx", "--show-sdk-path"])
        .output()?;
    let sdk = std::str::from_utf8(&sdk_query.stdout)
        .map_err(io::Error::other)?
        .trim();
    if !sdk_query.status.success() || !sdk.starts_with('/') || !Path::new(sdk).is_dir() {
        return Err(io::Error::other("select the macOS SDK with xcode-select"));
    }
    run(Command::new("python3").args(["-IB", "scripts/verify-studio-release.py"]))?;
    run(Command::new("bun").arg("--version"))?;
    let wasm = Command::new("rustc")
        .args([
            "--print",
            "target-libdir",
            "--target",
            "wasm32-unknown-unknown",
        ])
        .output()?;
    let libdir = std::str::from_utf8(&wasm.stdout)
        .map_err(io::Error::other)?
        .trim();
    if !wasm.status.success() || !Path::new(libdir).is_dir() {
        return Err(io::Error::other(
            "run rustup target add wasm32-unknown-unknown",
        ));
    }
    fs::create_dir(&work)?;
    let godot = work.join("studio-godot");
    let cpp = work.join("studio-cpp");
    let libs = work.join("stubs");

    for manifest in ["studio/Cargo.toml", "studio/engine/host/Cargo.toml"] {
        run(Command::new("cargo").args(["fetch", "--locked", "--manifest-path", manifest]))?;
    }
    run(Command::new("git")
        .args([
            "clone",
            "--no-checkout",
            "--filter=blob:none",
            "https://github.com/godotengine/godot-cpp.git",
        ])
        .arg(&cpp))?;
    run(Command::new("git")
        .current_dir(&cpp)
        .args(["checkout", "--detach", CPP]))?;
    let checkout = work.join("checkout-godot");
    run(Command::new("rustc")
        .args(["--edition=2021", "tools/command-godot/checkout.rs", "-o"])
        .arg(&checkout))?;
    run(Command::new(checkout).arg(&godot))?;

    // Apple's ar requires at least one member. These stand-ins are used only
    // to extract Godot's link command. Studio builds the real libraries below.
    fs::create_dir(&libs)?;
    run(Command::new("clang").current_dir(&libs).args([
        "-arch",
        "arm64",
        "-x",
        "c",
        "-c",
        "/dev/null",
        "-o",
        "empty.o",
    ]))?;
    for name in ["command_binding", "command", "godot-cpp"] {
        run(Command::new("ar").current_dir(&libs).args([
            "rcs",
            &format!("lib{name}.a"),
            "empty.o",
        ]))?;
    }
    run(Command::new(root.join("studio/engine/kit.sh"))
        .env("SDKROOT", sdk)
        .current_dir(&godot)
        .env("COMMAND_LIBS", &libs)
        .env("GRAPH", root.join("godot/foundation/render_graph_v1.gd"))
        .args(["mac", &format!("-j{jobs}")]))?;
    run(Command::new("studio/build.sh")
        .env("SDKROOT", sdk)
        .arg("mac")
        .env("GODOT_CPP", &cpp)
        .env("GODOT_API", cpp.join("gdextension/extension_api-4-8.json"))
        .env("KIT", godot.join("bin/kit"))
        .env_remove("STUDIO_OUT")
        .env_remove("COMMAND_CESIUM_PREFIX")
        .env_remove("COMMAND_CESIUM_DEPS"))?;
    run(Command::new("studio/dist/ces").arg("--version"))?;
    println!("Built {}", root.join("studio/dist/ces").display());
    match finish_build(&godot, env::var_os("KEEP_GODOT_OBJECTS").is_some()) {
        Ok(bytes) if bytes > 0 => println!("Removed {bytes} bytes of intermediate objects"),
        Ok(_) => (),
        Err(e) => eprintln!("Build succeeded. Object cleanup incomplete: {e}"),
    }
    Ok(())
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::os::unix::fs::symlink;

    #[test]
    fn only_successful_disposable_objects() -> io::Result<()> {
        let root = env::temp_dir().join(format!("studio-objects-{}", std::process::id()));
        fs::create_dir(&root)?;
        let kit = root.join("bin/kit");
        let obj = root.join("bin/obj");
        fs::create_dir_all(&kit)?;
        fs::create_dir_all(obj.join("core"))?;
        for name in ["core/code.o", "archive.a", "log.txt"] {
            fs::write(obj.join(name), b"abc")?;
        }
        fs::write(kit.join("engine.o"), b"linked")?;
        symlink(&kit, obj.join("alias"))?;
        symlink(kit.join("engine.o"), obj.join("alias.o"))?;
        assert!(finish_build(&root, false).is_err());
        fs::write(kit.join("flags"), b"-lc++")?;
        assert_eq!(finish_build(&root, true)?, 0);
        assert_eq!(finish_build(&root, false)?, 6);
        assert_eq!(finish_build(&root, false)?, 0);
        assert_eq!(fs::read(obj.join("log.txt"))?, b"abc");
        assert_eq!(fs::read(obj.join("alias.o"))?, b"linked");
        fs::rename(&obj, root.join("saved"))?;
        symlink(&kit, &obj)?;
        assert!(finish_build(&root, false).is_err());
        assert_eq!(fs::read(kit.join("engine.o"))?, b"linked");
        fs::remove_dir_all(root)
    }
}
