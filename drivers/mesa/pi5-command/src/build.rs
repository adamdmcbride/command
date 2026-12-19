use super::*;
use std::process::Command;

pub fn inspect(path: &Path) -> Result<()> {
    let bytes = regular(&std::path::absolute(path)?)?;
    let imports = elf::check(&bytes)?;
    println!("V3DV_EXPAT_OK {imports} {} live_use=HOLD", hash(&bytes));
    Ok(())
}

fn execute(cmd: &mut Command) -> Result<()> {
    let status = cmd.status()?;
    ensure(status.success(), format!("{cmd:?}: {status}"))
}

pub fn mesa(src: &str, out: &str, dest: &str, jobs: &str) -> Result<()> {
    let src = directory(Path::new(src))?;
    let dest = std::path::absolute(dest)?;
    let out = std::path::absolute(out)?;
    ensure(jobs.parse::<usize>()? > 0, "invalid job count")?;
    ensure(
        !out.try_exists()?
            && !dest.try_exists()?
            && !dest.starts_with(&out)
            && !out.starts_with(&dest),
        "separate fresh build and stage required",
    )?;
    let configure = |name: &str| {
        let mut cmd = Command::new(name);
        cmd.env(
            "MESA_GIT_SHA1_OVERRIDE",
            "2054aebe68aaef8082a7126543acfffe1a2b1234-command",
        );
        cmd.env_remove("DESTDIR");
        cmd
    };
    execute(configure("meson").arg("setup").arg(&out).arg(src).args([
        "--buildtype=release",
        "--prefix=/opt/command-os/mesa-command",
        "--libdir=lib",
        "-Db_ndebug=true",
        "-Dgallium-drivers=v3d,vc4",
        "-Dvulkan-drivers=broadcom",
        "-Dplatforms=x11,wayland",
        "-Degl=enabled",
        "-Dgbm=enabled",
        "-Dgles1=disabled",
        "-Dgles2=enabled",
        "-Dglx=dri",
        "-Dglvnd=enabled",
        "-Dllvm=disabled",
        "-Dvideo-codecs=",
        "-Dtools=",
        "-Dbuild-tests=false",
        "-Dperfetto=true",
        "-Dallow-fallback-for=perfetto",
    ]))?;
    execute(configure("ninja").arg("-C").arg(&out).args(["-j", jobs]))?;
    inspect(&out.join("src/broadcom/vulkan/libvulkan_broadcom.so"))?;
    fs::create_dir(&dest)?;
    execute(
        configure("ninja")
            .arg("-C")
            .arg(&out)
            .arg("install")
            .env("DESTDIR", &dest),
    )?;
    let prefix = directory(&dest.join(PREFIX))?;
    let protocols = prefix.join("share/wayland-protocols");
    if protocols.try_exists()? {
        fs::remove_dir_all(directory(&protocols)?)?
    }
    inspect(&prefix.join(LIB))
}
