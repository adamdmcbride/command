use super::*;
use std::os::unix::fs::{symlink, DirBuilderExt};

struct Temp(PathBuf);
impl Temp {
    fn new(label: &str) -> Self {
        let path = env::temp_dir()
            .canonicalize()
            .unwrap()
            .join(format!("v3dv-{label}-{}", std::process::id()));
        fs::DirBuilder::new().mode(0o700).create(&path).unwrap();
        Self(path)
    }
}
impl Drop for Temp {
    fn drop(&mut self) {
        fs::remove_dir_all(&self.0).unwrap()
    }
}

#[test]
fn loader_outputs() {
    let root = Path::new("/trial/mesa-command");
    let reference = Path::new("/ref");
    let mut text = "linux-vdso.so.1 (0x100)\n".to_string();
    for row in include_str!("../providers.tsv").lines() {
        let name = row.split_whitespace().next().unwrap();
        let parent = if name == DISPLAY {
            "/trial/mesa-command/lib"
        } else {
            "/ref/usr/lib"
        };
        text += &format!("{name} => {parent}/{name} (0x1234)\n");
    }
    let verify = |s: &str| abi::mappings(s, root, reference);
    verify(&text).unwrap();
    for bad in [
        String::new(),
        text.replace("libexpat.so.1 (", "libexpat.so.2 ("),
        text.replace("mesa-command", "mesa27"),
        text.replace("/ref/usr/lib/libc", "/usr/lib/libc"),
        text.clone() + &text,
        text.clone() + "undefined symbol: missing\n",
        text.clone() + "noise\n",
        text.replace("0x1234", "0x0"),
        text.lines().take(26).collect::<Vec<_>>().join("\n"),
    ] {
        assert!(verify(&bad).is_err())
    }
}

#[test]
fn strict_files() -> Result<()> {
    let temp = Temp::new("members");
    let file = temp.0.join("icd");
    fs::write(&file, GENERATED)?;
    assert_eq!(
        hash(GENERATED.as_bytes()),
        "e27a2212a1d5b3749c91fa64e953ae37179dd59064ef7ee59148bc7dd9bf017d"
    );
    assert!(pinned(&file, "wrong").is_err());
    let link = temp.0.join("other");
    symlink(&file, &link)?;
    assert!(regular(&link).is_err());
    assert!(members(&temp.0, &["icd"]).is_err());
    fs::remove_file(&link)?;
    fs::hard_link(&file, &link)?;
    assert!(regular(&file).is_err());
    assert!(build::mesa(
        temp.0.to_str().unwrap(),
        "unused",
        temp.0.to_str().unwrap(),
        "1"
    )
    .is_err());
    assert_eq!(fs::read_to_string(file)?, GENERATED);
    Ok(())
}

#[test]
#[ignore = "requires reviewed ARM64 archive and recovered reference tree"]
fn private_exchange() -> Result<()> {
    let temp = Temp::new("exchange");
    let reference = directory(&PathBuf::from(env::var("PROVIDER_ROOT")?))?;
    let stage = temp.0.join("input");
    fs::create_dir_all(stage.join(JSON).parent().unwrap())?;
    fs::create_dir(stage.join("lib"))?;
    let manifest = GENERATED.replace("1.3.370", "1.4.370");
    let stable = "c1c8656e6a883add75ff3caa08e9e33bc06c1cc314f6300c0529d35221639410";
    let review = Review {
        driver: stable,
        manifest: &hash(manifest.as_bytes()),
        reference: &reference,
    };
    fs::copy(env::var("STABLE_ICD")?, stage.join(LIB))?;
    let sandbox = temp.0.join("private");
    let live = sandbox.join("mesa-command");
    let old = live.join("previous");
    let slot = sandbox.join("exchange");
    fs::DirBuilder::new().mode(0o700).create(&sandbox)?;
    fs::create_dir(&live)?;
    fs::write(&old, b"unchanged")?;
    symlink("previous", live.join("link"))?;
    let inode = old.metadata()?.ino();
    let unchanged = |path: &Path| -> Result<()> {
        members(path, &["previous", "link"])?;
        assert_eq!(path.join("previous").metadata()?.ino(), inode);
        assert_eq!(fs::read(path.join("link"))?, b"unchanged");
        Ok(())
    };
    let refuse = |r: &Review| -> Result<()> {
        let error = transaction::transact(
            &stage,
            &sandbox,
            r,
            |_, _| panic!("transfer"),
            |_, _| panic!("probe"),
        )
        .unwrap_err();
        assert!(!slot.try_exists()?);
        unchanged(&live)?;
        println!("PRE {error}");
        Ok(())
    };
    fs::write(stage.join(JSON), GENERATED)?;
    review_generated(&stage, &reference, stable)?;
    for doc in [
        GENERATED.to_string(),
        manifest.replace("64", "32"),
        manifest.replace("1.4.370", "1.4.371"),
        manifest.replace("/opt", "/foreign"),
        manifest.replace("\"ICD\":", "\"ICD\": {}, \"ICD\":"),
        manifest[..100].to_string(),
    ] {
        fs::write(stage.join(JSON), &doc)?;
        refuse(&Review {
            manifest: &hash(doc.as_bytes()),
            ..review
        })?;
    }
    fs::write(stage.join(JSON), &manifest)?;
    refuse(&Review {
        driver: "wrong",
        ..review
    })?;
    refuse(&Review {
        manifest: "wrong",
        ..review
    })?;
    let wrong = temp.0.join("badroot");
    fs::create_dir(&wrong)?;
    refuse(&Review {
        reference: &wrong,
        ..review
    })?;
    for row in include_str!("../providers.tsv").lines() {
        let mut fields = row.split_whitespace();
        let name = fields.next().unwrap();
        let relative = fields.next().unwrap().trim_start_matches('/');
        let source = wrong.join(relative);
        fs::create_dir_all(source.parent().unwrap())?;
        fs::copy(reference.join(relative), &source)?;
        if name != DISPLAY && source.file_name().unwrap() != name {
            symlink(
                source.file_name().unwrap(),
                wrong.join("usr/lib").join(name),
            )?;
        }
    }
    let bad = Review {
        reference: &wrong,
        ..review
    };
    let alias = wrong.join("usr/lib/libexpat.so.1");
    fs::remove_file(&alias)?;
    symlink(reference.join("usr/lib/libexpat.so.1.11.2"), &alias)?;
    refuse(&bad)?;
    fs::remove_file(&alias)?;
    symlink("libexpat.so.1.11.2", &alias)?;
    let display = abi::display_source(&wrong);
    fs::write(&display, b"wrong display")?;
    refuse(&bad)?;
    fs::copy(abi::display_source(&reference), &display)?;
    fs::write(wrong.join("usr/lib/libexpat.so.1.11.2"), b"wrong expat")?;
    refuse(&bad)?;
    fs::remove_dir_all(&wrong)?;
    for extra in [
        "lib/libexpat.so.1",
        PRIVATE,
        "lib/bad.so",
        "share/vulkan/icd.d/foreign.json",
        "unknown",
    ] {
        symlink("absent", stage.join(extra))?;
        refuse(&review)?;
        fs::remove_file(stage.join(extra))?;
    }
    let busy = fs::File::open(&sandbox)?;
    busy.try_lock()?;
    refuse(&review)?;
    drop(busy);
    for failure in [
        "copy",
        "truncate",
        "display",
        "extra",
        "loader",
        "post",
        "post-drift",
        "ok",
    ] {
        let mut calls = 0;
        let result = transaction::transact(
            &stage,
            &sandbox,
            &review,
            |from, to| {
                if failure == "copy" && to.ends_with(JSON) {
                    return Err("copy failed".into());
                }
                if (failure == "truncate" && to.ends_with(LIB))
                    || (failure == "display" && to.ends_with(PRIVATE))
                {
                    fs::write(to, b"partial")?;
                } else {
                    transaction::transfer(from, to)?;
                }
                if failure == "extra" && to.ends_with(PRIVATE) {
                    fs::write(slot.join("extra"), b"foreign")?;
                }
                Ok(())
            },
            |root, _| {
                calls += 1;
                if calls == 1 {
                    assert_eq!(root, slot);
                    unchanged(&live)?;
                } else {
                    assert_eq!(root, live);
                    unchanged(&slot)?;
                }
                if failure == "post-drift" && calls == 2 {
                    fs::write(root.join(JSON), b"changed")?;
                }
                ensure(
                    !(failure == "loader" || (failure == "post" && calls == 2)),
                    "injected loader failure",
                )
            },
        );
        println!("CASE {failure} {calls} {result:?}");
        if failure == "ok" {
            result?;
            assert_eq!(calls, 2);
            unchanged(&slot)?;
            review.verify(&live, true, false)?;
            assert!(transaction::transact(
                &stage,
                &sandbox,
                &review,
                |_, _| panic!(),
                |_, _| panic!()
            )
            .is_err());
            unchanged(&slot)?;
        } else {
            let err = result.unwrap_err();
            assert_eq!(
                calls,
                match failure {
                    "post" | "post-drift" => 2,
                    "loader" => 1,
                    _ => 0,
                }
            );
            assert_eq!(err.to_string().contains("rolled back"), calls == 2);
            unchanged(&live)?;
            fs::remove_dir_all(&slot)?;
        }
    }
    Ok(())
}

fn review_generated(stage: &Path, reference: &Path, driver: &str) -> Result<()> {
    Review {
        driver,
        manifest: &hash(GENERATED.as_bytes()),
        reference,
    }
    .verify(stage, false, true)
}
