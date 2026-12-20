//! One app-local Mesa kit for the Studio player and its standalone exports.
//! Payload names are fixed here. Project files can never supply executable paths.
use super::own;
use serde_json::Value;
use std::path::{Path, PathBuf};

pub(super) const LOADER: &str = "Frameworks/libvulkan.1.dylib";
pub(super) const DRIVER: &str = "Frameworks/libvulkan_kosmickrisp.dylib";
const ICD: &str = "Resources/vulkan/icd.d/kosmic.json";
const META: &str = "Resources/command-graphics.json";
const NOTICE: &str = "Resources/command-graphics-notices.txt";

pub(super) struct Kit {
    pub root: PathBuf,
    pins: Value,
}

fn json(path: &Path) -> Result<Value, String> {
    let bytes = own::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
    serde_json::from_slice(&bytes).map_err(|e| format!("{}: {e}", path.display()))
}

fn verify(path: &Path, expected: &Value) -> Result<(), String> {
    verify_digest(path, expected, "graphics kit")
}

pub(super) fn verify_digest(path: &Path, expected: &Value, label: &str) -> Result<(), String> {
    let expected = expected.as_str().ok_or_else(|| format!("missing {label} pin"))?;
    if expected.len() != 64 || !expected.bytes().all(|x| x.is_ascii_hexdigit()) {
        return Err(format!("bad {label} pin"));
    }
    // Stream through a descriptor opened with O_NOFOLLOW_ANY by the Studio tools.
    let mut data = own::file(path).map_err(|e| format!("{}: {e}", path.display()))?;
    // In ces itself, the same on every system (no shasum on Windows)
    use sha2::Digest;
    let mut hash = sha2::Sha256::new();
    std::io::copy(&mut data, &mut hash).map_err(|e| format!("{}: {e}", path.display()))?;
    let got: String = hash.finalize().iter().map(|b| format!("{b:02x}")).collect();
    if got != expected.to_ascii_lowercase() {
        return Err(format!("{label} mismatch: {}", path.display()));
    }
    Ok(())
}

impl Kit {
    pub(super) fn require_graph(&self, expected: &str) -> Result<(), String> {
        if expected.len() != 64 || !expected.bytes().all(|b| b.is_ascii_hexdigit())
            || self.pins["graph"].as_str() != Some(expected)
        {
            return Err("unapproved Studio render graph".into());
        }
        Ok(())
    }

    pub fn read(program: &Path, project: &Path) -> Result<Option<Self>, String> {
        let Some(dir) = program.parent().filter(|p| p.ends_with("Contents/MacOS")) else {
            return Ok(None);
        };
        let root = dir.parent().unwrap().to_path_buf();
        let exists = |name| root.join(name).try_exists().map_err(|e| e.to_string());
        if !exists(META)? && !exists(ICD)? && !exists(DRIVER)? && !exists(LOADER)? {
            return Ok(None);
        }
        let pins = json(&root.join(META))?;
        if pins["schema"] != "command.graphics.mac.1" {
            return Err("unknown graphics kit".into());
        }
        let kit = Self { root, pins };
        kit.check(&kit.root)?;
        // The canonical graph belongs to 02. Existing independent projects may
        // keep it at the root. Both locations must agree if both are present.
        for name in ["foundation/render_graph_v1.gd", "graph.gd"] {
            let path = project.join(name);
            if path.try_exists().map_err(|e| e.to_string())? {
                verify(&path, &kit.pins["graph"])?;
            }
        }
        Ok(Some(kit))
    }

    pub(super) fn check(&self, dir: &Path) -> Result<(), String> {
        if json(&dir.join(META))? != self.pins {
            return Err("Studio graphics descriptor changed".into());
        }
        for (name, key) in [
            (LOADER, "layer"),
            (DRIVER, "driver"),
            (ICD, "manifest"),
            (NOTICE, "notices"),
        ] {
            verify(&dir.join(name), &self.pins[key])?;
        }
        let manifest = json(&dir.join(ICD))?;
        if manifest["ICD"]["library_path"] != "../../../Frameworks/libvulkan_kosmickrisp.dylib" {
            return Err("Mesa manifest must resolve inside the app".into());
        }
        Ok(())
    }

    pub fn export(&self, contents: &Path) -> Result<(), String> {
        for name in [LOADER, DRIVER, ICD, NOTICE, META] {
            let to = contents.join(name);
            if to.try_exists().map_err(|e| e.to_string())? {
                return Err(format!("reserved graphics kit path: {name}"));
            }
            own::copy(&self.root.join(name), &to)?;
        }
        self.check(contents)
    }
}

// The trusted exporter build pins each copied executable independently.
// No project, kit metadata or runtime environment can supply these digests.
pub(super) fn export_windows(program: &Path, output: &Path) -> Result<(), String> {
    // The public Windows tools are built after the system-Vulkan player.
    // Its digest is part of the tools binary, never read from the install.
    #[cfg(windows)]
    if let Some(pin) = option_env!("COMMAND_WINDOWS_SYSTEM_VULKAN_SHA256") {
        return system_player(program, output, pin);
    }
    let release = [
        ("standalone", option_env!("COMMAND_WINDOWS_STANDALONE_SHA256").unwrap_or("")),
        ("launcher", option_env!("COMMAND_WINDOWS_LAUNCHER_SHA256").unwrap_or("")),
        ("portable", option_env!("COMMAND_WINDOWS_PORTABLE_SHA256").unwrap_or("")),
        ("avx2", option_env!("COMMAND_WINDOWS_AVX2_SHA256").unwrap_or("")),
    ];
    let pins = [
        ("dzn_icd.json", "dc17ac52f92850fa5e809c81895ed69a2f2b67dc765a82ba965212ab70321458"),
        ("vulkan_dzn.dll", "4ef5defbf2ddedfd891d44ef5b7773fb69aea4bfd60cd08b0e21051a009af0e9"),
    ];
    stage_windows(program, output, &release, pins)
}

#[cfg(any(windows, test))]
fn system_player(program: &Path, output: &Path, pin: &str) -> Result<(), String> {
    for file in [program.with_added_extension("profiles"), program.with_file_name("dzn"), output.with_file_name("dzn")] {
        if file.try_exists().map_err(|e| e.to_string())? {
            return Err("system Vulkan requires a standalone player without a Dozen kit".into());
        }
    }
    verify_digest(output, &Value::from(pin), "system Vulkan player")
}

fn stage_windows(program: &Path, output: &Path, release: &[(&str, &str)], pins: [(&str, &str); 2]) -> Result<(), String> {
    let root = program.parent().ok_or("missing Windows kit directory")?.join("dzn");
    if !root.is_dir() {
        return Err("missing Windows Dozen kit".into());
    }
    let check = |role: &str, path: &Path| -> Result<(), String> {
        let (_, sha) = release.iter().find(|(name, hash)| *name == role && !hash.is_empty())
            .ok_or_else(|| format!("no approved stable Studio Windows {role}"))?;
        verify_digest(path, &Value::from(*sha), role)?;
        if role == "launcher" {
            return Ok(());
        }
        let bytes = own::read(path).map_err(|e| e.to_string())?;
        let contains = |text: &str| bytes.windows(text.len()).any(|s| s == text.as_bytes());
        if !bytes.starts_with(b"MZ") || !contains("4.8.stable.custom_build") || contains("4.8.rc")
            || !contains("CES_DOZEN_V1 refused:") || !contains("ONE_FRAME_REFUSED")
            || !pins.iter().all(|(_, sha)| contains(sha))
        {
            return Err(format!("incompatible Studio Windows {role}"));
        }
        Ok(())
    };
    if program.with_added_extension("profiles").try_exists().map_err(|e| e.to_string())? {
        check("launcher", output)?;
        check("portable", &output.with_added_extension("portable.exe"))?;
        let avx2 = output.with_added_extension("avx2.exe");
        if avx2.try_exists().map_err(|e| e.to_string())? {
            check("avx2", &avx2)?;
        }
    } else {
        check("standalone", output)?;
    }

    let target = output.parent().ok_or("missing Windows export directory")?.join("dzn");
    if target.try_exists().map_err(|e| e.to_string())? {
        return Err("reserved Windows graphics folder".into());
    }
    for (name, digest) in pins {
        verify(&root.join(name), &Value::from(digest))?;
    }
    for (name, digest) in pins {
        let dest = target.join(name);
        own::copy(&root.join(name), &dest)?;
        verify(&dest, &Value::from(digest))?;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    const PAIR: [(&str, &str); 2] = [
        ("dzn_icd.json", "4910f009a9030838075e263cc3bed1c6e477f25c77718f3fbb0abd5af6213d9c"),
        ("vulkan_dzn.dll", "d161a9a1aff7ddd3d706019bec1e2f1c394e0bf740a83c08173460935382e780"),
    ];

    fn fixture() -> (own::Bench, PathBuf, PathBuf) {
        let bench = own::Bench::new().unwrap();
        let kit = bench.path("kit/game.exe");
        let out = bench.path("export/Demo.v2.exe");
        own::write(&out, "unmarked").unwrap();
        (bench, kit, out)
    }

    fn provision(kit: &Path) {
        for (name, _) in PAIR {
            own::write(&kit.with_file_name("dzn").join(name), name).unwrap();
        }
    }

    fn player(version: &str) -> String {
        format!("MZ{version}.custom_build CES_DOZEN_V1 refused: ONE_FRAME_REFUSED {} {}", PAIR[0].1, PAIR[1].1)
    }

    #[test]
    fn system_vulkan_pins_the_copied_standalone_player() {
        let (_bench, kit, out) = fixture();
        let sha = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        assert!(system_player(&kit, &out, sha).is_err());
        own::write(&out, "abc").unwrap();
        system_player(&kit, &out, sha).unwrap();
        provision(&kit);
        assert!(system_player(&kit, &out, sha).is_err());
    }

    #[test]
    fn windows_rejects_unprovisioned_and_unapproved() {
        let (_bench, kit, out) = fixture();
        assert!(export_windows(&kit, &out).unwrap_err().contains("missing Windows Dozen"));
        provision(&kit);
        own::write(&out, player("4.8.stable")).unwrap();
        assert!(stage_windows(&kit, &out, &[], PAIR).unwrap_err().contains("no approved"));
        assert!(!out.with_file_name("dzn").exists());
    }

    #[test]
    fn windows_rejects_rc_and_non_studio_even_if_listed() {
        let (_bench, kit, out) = fixture();
        provision(&kit);
        for (bytes, sha) in [
            (player("4.8.rc"), "ca5a6431c335453e7551b5170b66e8402ba0f54b063803f70632221ac4efa0ca"),
            ("MZ4.8.stable.custom_build".to_owned(), "9ae7433e41e5f530d0008d4c951e7af7482395a3c942b61e841542dca2f86d92"),
        ] {
            own::write(&out, bytes).unwrap();
            let err = stage_windows(&kit, &out, &[("standalone", sha)], PAIR).unwrap_err();
            assert!(err.contains("incompatible"), "{err}");
        }
    }

    #[test]
    fn windows_checks_each_copied_profile_and_entry_point() {
        let (_bench, kit, out) = fixture();
        provision(&kit);
        let release = [("launcher", "ec9a6e9fe278eb1a471fbab6f40367d8548078b651d9c71581c57c2a6ca379e0"), ("portable", "af661b4ae7341ca2e37dac561b7449e16613df532b848983d6882450cb177ecc"), ("avx2", "543890e085a6063136a878187c36b87449f7a32ce020813675d8028434b9654d")];
        own::write(&kit.with_added_extension("profiles"), "untrusted").unwrap();
        let portable = out.with_added_extension("portable.exe");
        let fast = out.with_added_extension("avx2.exe");
        let attempt = || stage_windows(&kit, &out, &release, PAIR);
        assert!(attempt().unwrap_err().contains("launcher mismatch"));
        own::write(&out, "launcher").unwrap();
        assert!(attempt().is_err());
        own::write(&portable, player("4.8.stable")).unwrap();
        own::write(&fast, player("4.8.stable")).unwrap();
        assert!(attempt().unwrap_err().contains("avx2 mismatch"));
        own::write(&fast, player("4.8.stable") + " fast").unwrap();
        attempt().unwrap();
        for (name, _) in PAIR {
            assert_eq!(own::read_text(&out.with_file_name("dzn").join(name)).unwrap(), name);
        }
    }

    #[test]
    fn windows_keeps_portable_only_after_copy() {
        let (_bench, kit, out) = fixture();
        provision(&kit);
        let release = [("launcher", "ec9a6e9fe278eb1a471fbab6f40367d8548078b651d9c71581c57c2a6ca379e0"), ("portable", "af661b4ae7341ca2e37dac561b7449e16613df532b848983d6882450cb177ecc")];
        own::write(&kit, "launcher").unwrap();
        own::write(&kit.with_added_extension("portable.exe"), player("4.8.stable")).unwrap();
        let marker = format!("portable.exe {}\navx2.exe {}\n", release[1].1, "0".repeat(64));
        own::write(&kit.with_added_extension("profiles"), marker).unwrap();
        super::super::build::copy_runtime(&kit, &out, &["portable.exe", "avx2.exe"]).unwrap();
        stage_windows(&kit, &out, &release, PAIR).unwrap();
        assert!(!out.with_added_extension("avx2.exe").exists());
    }

    #[test]
    fn windows_checks_both_inputs_before_staging() {
        let (_bench, kit, out) = fixture();
        let release = [("standalone", "af661b4ae7341ca2e37dac561b7449e16613df532b848983d6882450cb177ecc")];
        provision(&kit);
        own::write(&out, player("4.8.stable")).unwrap();
        own::write(&kit.with_file_name("dzn/vulkan_dzn.dll"), "changed").unwrap();
        assert!(stage_windows(&kit, &out, &release, PAIR).is_err());
        assert!(!out.with_file_name("dzn").exists());
        provision(&kit);
        stage_windows(&kit, &out, &release, PAIR).unwrap();
        assert!(stage_windows(&kit, &out, &release, PAIR).is_err());
    }
}
