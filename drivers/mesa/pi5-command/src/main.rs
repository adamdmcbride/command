mod abi;
mod build;
mod elf;
mod transaction;

use sha2::{Digest, Sha256};
use std::{
    collections::BTreeSet,
    env, fs, io,
    os::unix::fs::MetadataExt,
    path::{Path, PathBuf},
};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;
const LIB: &str = "lib/libvulkan_broadcom.so";
const JSON: &str = "share/vulkan/icd.d/broadcom_icd.aarch64.json";
const DISPLAY: &str = "libdisplay-info.so.2";
const PRIVATE: &str = "lib/libdisplay-info.so.2";
const PREFIX: &str = "opt/command-os/mesa-command";
const GENERATED: &str = r#"{
    "ICD": {
        "api_version": "1.3.370",
        "library_arch": "64",
        "library_path": "/opt/command-os/mesa-command/lib/libvulkan_broadcom.so"
    },
    "file_format_version": "1.0.1"
}"#;

fn ensure(ok: bool, reason: impl Into<String>) -> Result<()> {
    if !ok {
        return Err(reason.into().into());
    }
    Ok(())
}

fn hash(data: &[u8]) -> String {
    format!("{:x}", Sha256::digest(data))
}

fn directory(path: &Path) -> Result<PathBuf> {
    let full = std::path::absolute(path)?;
    ensure(
        full.is_dir() && full.canonicalize()? == full && full.parent().is_some(),
        format!("expected real private directory {}", full.display()),
    )?;
    Ok(full)
}

fn regular(path: &Path) -> Result<Vec<u8>> {
    let meta = path.symlink_metadata()?;
    ensure(
        meta.is_file()
            && meta.nlink() == 1
            && meta.len() <= 128 << 20
            && path.canonicalize()? == path,
        format!("expected bounded regular file {}", path.display()),
    )?;
    Ok(fs::read(path)?)
}

fn pinned(path: &Path, digest: &str) -> Result<Vec<u8>> {
    let bytes = regular(path)?;
    ensure(
        hash(&bytes) == digest,
        format!("digest mismatch {}", path.display()),
    )?;
    Ok(bytes)
}

fn members(path: &Path, expected: &[&str]) -> Result<()> {
    directory(path)?;
    let names = fs::read_dir(path)?
        .map(|f| Ok(f?.file_name()))
        .collect::<io::Result<BTreeSet<_>>>()?;
    ensure(
        names == expected.iter().map(std::ffi::OsString::from).collect(),
        format!("unexpected inventory {} {:?}", path.display(), names),
    )
}

struct Review<'a> {
    driver: &'a str,
    manifest: &'a str,
    reference: &'a Path,
}

impl Review<'_> {
    fn verify(&self, root: &Path, installed: bool, generated: bool) -> Result<()> {
        members(root, &["lib", "share"])?;
        if installed {
            members(&root.join("lib"), &["libvulkan_broadcom.so", DISPLAY])?
        } else {
            members(&root.join("lib"), &["libvulkan_broadcom.so"])?
        }
        for (dir, file) in [
            ("share", "vulkan"),
            ("share/vulkan", "icd.d"),
            ("share/vulkan/icd.d", "broadcom_icd.aarch64.json"),
        ] {
            members(&root.join(dir), &[file])?;
        }
        let manifest = pinned(&root.join(JSON), self.manifest)?;
        // Both allowed documents are byte-exact. No parsing ambiguities or version edits.
        let expected = if generated {
            GENERATED.to_owned()
        } else {
            GENERATED.replace("1.3.370", "1.4.370")
        };
        ensure(
            manifest == expected.as_bytes(),
            "wrong ICD configuration or API",
        )?;
        let driver = pinned(&root.join(LIB), self.driver)?;
        elf::check(&driver)?;
        abi::closure(root, self.reference, installed)?;
        ensure(
            driver == regular(&root.join(LIB))? && manifest == regular(&root.join(JSON))?,
            "stage changed",
        )
    }
}

fn main() -> std::process::ExitCode {
    match run(&env::args().skip(1).collect::<Vec<_>>()) {
        Ok(()) => std::process::ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("V3DV_REFUSED {e}");
            std::process::ExitCode::FAILURE
        }
    }
}

fn run(args: &[String]) -> Result<()> {
    match args {
        [mode,path] if mode=="expat" => build::inspect(Path::new(path)),
        [mode,src,out,dest,jobs] if mode=="build" => build::mesa(src,out,dest,jobs),
        [mode,stage,reference,driver,manifest,rest @ ..] => {
            let stage=directory(Path::new(stage))?;
            let reference=directory(Path::new(reference))?;
            ensure(!stage.starts_with(&reference) && !reference.starts_with(&stage),"overlapping inputs")?;
            let review=Review{driver,manifest,reference:&reference};
            match (mode.as_str(),rest){
                ("generated"|"check",[])=>{
                    review.verify(&stage,false,mode=="generated")?;
                    println!("STATIC_OK {mode} driver={driver} manifest={manifest} providers=26 loader=unchecked live_use=HOLD");
                }
                ("trial",[sandbox])=>{
                    let sandbox=directory(Path::new(sandbox))?;
                    transaction::trial(&stage,&sandbox,&review)?;
                    println!("PRIVATE_TRIAL_OK driver={driver} manifest={manifest} live_use=HOLD");
                }
                _=>return Err("unknown operation or argument count".into())
            }
            Ok(())
        }
        _=>Err("expected expat FILE | build SRC BUILD NEW_DEST JOBS | generated/check PREFIX ROOT ELF_SHA JSON_SHA | trial PREFIX ROOT ELF_SHA JSON_SHA PRIVATE_SANDBOX".into()),
    }
}

#[cfg(test)]
mod tests;
