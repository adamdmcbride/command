// Compile focused probes in already configured, private ARM64 build directories.
// The pins cover the complete olddefconfig output and generated install ICDs.
use std::{
    env, fs,
    io::{self, Read},
    path::Path,
    process::Command,
};

fn run(command: &mut Command) -> io::Result<()> {
    let status = command.status()?;
    if !status.success() {
        return Err(io::Error::other(format!(
            "{command:?} exited with {status}"
        )));
    }
    Ok(())
}

fn pinned(file: &str, expected: &str) -> io::Result<()> {
    let output = Command::new("sha256sum").arg(file).output()?;
    if !output.status.success()
        || output.stdout.split(|&b| b == b' ').next() != Some(expected.as_bytes())
    {
        return Err(io::Error::other(format!(
            "{file} missing or different from reviewed pin"
        )));
    }
    Ok(())
}

fn arm_object(file: &str) -> io::Result<()> {
    let mut header = [0; 20];
    fs::File::open(file)?.read_exact(&mut header)?;
    // ELF64, little endian, version 1, ET_REL, EM_AARCH64.
    if !header.starts_with(b"\x7fELF\x02\x01\x01") || header[16..20] != [1, 0, 183, 0] {
        return Err(io::Error::other(format!(
            "expected an ARM64 object at {file}"
        )));
    }
    println!("ARM64 {file}");
    Ok(())
}

fn kernel(profile: &str) -> io::Result<()> {
    let (suffix, digest) = match profile {
        "all" => (
            "egpu",
            "51b7cd66b322c920c30a57c1b176a6fd445f781cb735c06b65b131b413eae0db",
        ),
        "radeon" => (
            "radv",
            "a7bfccdcbcd67ec18cc9e7a6d171d6a50327a251765ab0d91c0646193443dbf0",
        ),
        "nouveau" => (
            "nvk",
            "3e853eddfe948e39442a3611f8acff58dbd1f58342d530e3ac3bb5a1eadc4896",
        ),
        _ => return Err(io::Error::other("expected all, radeon or nouveau")),
    };
    pinned(".config", digest)?;
    let mut targets = vec!["ttm/ttm_module", "ttm/ttm_bo_util"];
    if profile != "nouveau" {
        targets.push("amd/amdgpu/amdgpu_drv");
    }
    if profile != "radeon" {
        targets.push("nouveau/nouveau_drm");
    }
    if profile == "all" {
        targets.extend(["radeon/radeon_drv", "xe/xe_module"]);
    }
    let files: Vec<_> = targets
        .iter()
        .map(|t| format!("drivers/gpu/drm/{t}.o"))
        .collect();
    // O=... olddefconfig creates the forwarding Makefile in this directory.
    run(Command::new("make")
        .args([
            "-j2",
            "ARCH=arm64",
            "LOCALVERSION=",
            "LLVM=-19",
            "KCFLAGS=-mtune=cortex-a76",
        ])
        .args(&files))?;
    pinned(".config", digest)?;
    let release = fs::read_to_string("include/config/kernel.release")?;
    if release.trim() != format!("7.4.0-rc6-command-pi5-r26-{suffix}-test") {
        return Err(io::Error::other(format!(
            "unexpected module directory {release}"
        )));
    }
    files.iter().try_for_each(|f| arm_object(f))
}

fn mesa() -> io::Result<()> {
    let drivers = [
        (
            "amd",
            "radeon",
            "libvulkan_radeon.so",
            "radv",
            "888b987005cd8a674f2111f2e1bce4341ad82eecafdacc759279ceb145845131",
        ),
        (
            "intel",
            "intel",
            "libanv_common.a",
            "anv",
            "ebf2eba4d138e3ea15b1618fa57602a5fcbbe55f323600950de9692688bd78db",
        ),
        (
            "nouveau",
            "nouveau",
            "libnvk.a",
            "nvk",
            "917664f1d56dfdf24a7b2728df8d32913136f311341cf0c7e4b793f526f1ea22",
        ),
    ];
    let mut targets = Vec::new();
    for (dir, provider, lib, prefix, digest) in drivers {
        let icd = format!("src/{dir}/vulkan/{provider}_icd.aarch64.json");
        run(Command::new("ninja").args(["-j2", &icd]))?;
        pinned(&icd, digest)?;
        for unit in ["instance", "physical_device"] {
            targets.push(format!("src/{dir}/vulkan/{lib}.p/{prefix}_{unit}.c.o"));
        }
    }
    run(Command::new("ninja").arg("-j2").args(&targets))?;
    targets.iter().try_for_each(|f| arm_object(f))
}

fn main() -> io::Result<()> {
    let args: Vec<_> = env::args().skip(1).collect();
    let [mode, dir] = args.as_slice() else {
        return Err(io::Error::other(
            "usage: check-build all|radeon|nouveau|mesa OUTPUT_DIR",
        ));
    };
    env::set_current_dir(Path::new(dir))?;
    if mode == "mesa" {
        mesa()?;
    } else {
        kernel(mode)?;
    }
    println!("EGPU_OBJECTS_OK {mode}");
    Ok(())
}
