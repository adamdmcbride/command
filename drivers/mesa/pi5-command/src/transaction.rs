use super::*;
use std::{
    ffi::CString,
    io::Write,
    os::unix::{
        ffi::OsStrExt,
        fs::{DirBuilderExt, OpenOptionsExt},
    },
};

fn swap(a: &Path, b: &Path) -> io::Result<()> {
    let a = CString::new(a.as_os_str().as_bytes())?;
    let b = CString::new(b.as_os_str().as_bytes())?;
    // Both pointers are live, NUL-terminated, and the entries share one parent.
    #[cfg(target_os = "macos")]
    let result = unsafe { libc::renamex_np(a.as_ptr(), b.as_ptr(), libc::RENAME_SWAP) };
    #[cfg(target_os = "linux")]
    let result = unsafe {
        libc::renameat2(
            libc::AT_FDCWD,
            a.as_ptr(),
            libc::AT_FDCWD,
            b.as_ptr(),
            libc::RENAME_EXCHANGE,
        )
    };
    if result == 0 {
        Ok(())
    } else {
        Err(io::Error::last_os_error())
    }
}

pub(super) fn transfer(src: &Path, dst: &Path) -> Result<()> {
    let bytes = regular(src)?;
    let mut file = fs::OpenOptions::new()
        .create_new(true)
        .write(true)
        .mode(0o600)
        .open(dst)?;
    file.write_all(&bytes)?;
    file.sync_all()?;
    Ok(())
}

pub fn trial(stage: &Path, sandbox: &Path, review: &Review) -> Result<()> {
    ensure(
        cfg!(all(
            target_os = "linux",
            target_arch = "aarch64",
            target_env = "gnu"
        )),
        "trial requires native ARM64 glibc builder",
    )?;
    transact(stage, sandbox, review, transfer, abi::loader)
}

pub(super) fn transact(
    stage: &Path,
    sandbox: &Path,
    review: &Review,
    mut copy: impl FnMut(&Path, &Path) -> Result<()>,
    mut probe: impl FnMut(&Path, &Path) -> Result<()>,
) -> Result<()> {
    let lock = fs::File::open(sandbox)?;
    lock.try_lock()?;
    ensure(
        lock.metadata()?.mode() & 0o077 == 0 && !sandbox.starts_with("/opt"),
        "private sandbox required",
    )?;
    for input in [stage, review.reference] {
        ensure(
            !input.starts_with(sandbox) && !sandbox.starts_with(input),
            "overlapping sandbox",
        )?;
    }
    // An existing quarantine or backup is never removed, replaced or retried implicitly.
    members(sandbox, &["mesa-command"])?;
    let live = directory(&sandbox.join("mesa-command"))?;
    let slot = sandbox.join("exchange");
    review.verify(stage, false, false)?;
    fs::DirBuilder::new().mode(0o700).create(&slot)?;
    fs::create_dir(slot.join("lib"))?;
    fs::create_dir_all(slot.join(JSON).parent().unwrap())?;
    for (from, to) in [
        (stage.join(LIB), LIB),
        (stage.join(JSON), JSON),
        (abi::display_source(review.reference), PRIVATE),
    ] {
        copy(&from, &slot.join(to))?;
    }
    review.verify(stage, false, false)?;
    let mut verify = |prefix: &Path| -> Result<()> {
        review.verify(prefix, true, false)?;
        probe(prefix, review.reference)?;
        review.verify(prefix, true, false)
    };
    verify(&slot)?;
    swap(&slot, &live)?;
    if let Err(error) = lock
        .sync_all()
        .map_err(Into::into)
        .and_then(|_| verify(&live))
    {
        swap(&slot, &live).map_err(|rollback| {
            format!(
                "ROLLBACK FAILED: {rollback}, old tree retained at {}, original error: {error}",
                slot.display()
            )
        })?;
        lock.sync_all()?;
        return Err(format!("rolled back: {error}").into());
    }
    Ok(())
}
