//! Makes a game into a program that runs on its own: the engine, and the game's files in one pack. Here a Mac app; `kits.rs` the rest.
use super::own::Real;
use super::game::{self, Game, Options};
use super::own::{self, Bench};
use serde_json::{json, Value};
use std::path::{Path, PathBuf};
use std::process::Command;

#[path = "pack_check.rs"]
mod pack_check;

/// A setting of project.godot, as text.
pub fn setting(project: &Path, section: &str, key: &str) -> Option<String> {
    let text = own::read_text(&project.join("project.godot")).ok()?;
    let mut here = false;
    for line in text.lines() {
        if let Some(name) = line.strip_prefix('[') {
            here = name.trim_end().trim_end_matches(']') == section;
        } else if let Some(value) = line.strip_prefix(key).filter(|_| here).and_then(|rest| rest.trim_start().strip_prefix('=')) {
            return Some(value.trim().trim_matches('"').to_string());
        }
    }
    None
}

pub fn run(program: &str, args: &[&std::ffi::OsStr]) -> Result<(), String> {
    let out = Command::new(program).args(args).output().map_err(|error| format!("{program}: {error}"))?;
    if out.status.success() { Ok(()) } else { Err(format!("{program}: {}", String::from_utf8_lossy(&out.stderr).trim())) }
}

pub fn xml(text: &str) -> String {
    text.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;")
}

/// The game's name, fit for a file's.
pub fn name(project: &Path) -> String {
    let name: String = setting(project, "application", "config/name").unwrap_or_default().chars()
        .filter(|c| !c.is_control() && !"/:\\\"".contains(*c)).collect();
    match name.trim().trim_start_matches('.') {
        "" => "Game".to_string(),
        name => name.to_string(),
    }
}

pub fn version(project: &Path) -> String {
    setting(project, "application", "config/version").filter(|text| !text.is_empty()).unwrap_or_else(|| "1.0".into())
}

/// The name that systems know the app by.
pub fn id(name: &str) -> String {
    format!("game.{}", name.to_lowercase().chars().map(|c| if c.is_ascii_alphanumeric() { c } else { '-' }).collect::<String>())
}

/// Packs the game's files and what the engine made of them, with `more`: (place, file). Returns the Mac libraries the game brings,
/// which no pack can hold.
pub fn pack(project: &Path, folder: &Path, to: &Path, more: &[(&str, PathBuf)]) -> Result<Vec<PathBuf>, String> {
    // Godot reads the window icon via ImageLoader before resource remapping.
    // Keep its source as well as the texture import used by game scripts.
    let icon = setting(project, "application", "config/icon");
    let mut libraries = Vec::new();
    let mut pack: Vec<(String, PathBuf)> = Vec::new();
    let mut add = |place: &str, from: &Path| pack.push((format!("res://{place}"), from.to_path_buf()));
    let files = game::all_files(project);
    let parts = super::parts::place(project, &files)?;
    let mut stale = std::collections::HashSet::new();
    for (path, _) in files {
        let place = path.strip_prefix(project).unwrap_or(&path).display().to_string();
        #[cfg(windows)]
        let place = place.replace('\\', "/");
        if place.starts_with("tests/") || game::ends(&path, &["blend", "blend1", "py"]) || ["AGENTS.md", "CLAUDE.md"].contains(&place.as_str()) {
            continue;
        }
        if game::ends(&path, &["dylib"]) {
            libraries.push(path);
            continue;
        }
        let mut note = path.as_os_str().to_owned();
        note.push(".import");
        if Path::new(&note).is_file() {
            if icon.as_deref().and_then(|name| name.strip_prefix("res://")) == Some(place.as_str()) {
                add(&place, &path);
            }
            if game::ends(&path, &["png", "jpg", "jpeg", "webp"]) {
                let remap = own::read_text(Path::new(&note)).map_err(|err| err.to_string())?;
                if let Some(old) = stale_picture(&place, &remap) { stale.insert(old); }
            }
            add(&format!("{place}.import"), Path::new(&note));
        } else {
            add(&place, &path);
        }
    }
    for (place, path) in parts {
        add(&place, &path);
    }
    let cache = project.join(".godot");
    for entry in std::fs::read_dir(cache.join("imported")).into_iter().flatten().flatten() {
        if !game::ends(&entry.path(), &["md5"]) && !stale.contains(Path::new(&entry.file_name())) {
            add(&format!(".godot/imported/{}", entry.file_name().to_string_lossy()), &entry.path());
        }
    }
    for name in ["global_script_class_cache.cfg", "extension_list.cfg"] {
        add(&format!(".godot/{name}"), &cache.join(name));
    }
    // (what is given here takes the place of a file of the game's that has the same name)
    for (place, path) in more {
        pack.retain(|(name, _)| *name != format!("res://{place}"));
        pack.push((format!("res://{place}"), path.clone()));
    }
    pack_check::validate(&mut pack)?;
    // (the engine, shut in, writes in the game's folder only)
    let packed = folder.join("game.pck");
    own::remove(&packed)?;
    let (good, told) = game::job(project, folder, &json!({"pack": packed, "files": pack}))?;
    if !good {
        return Err(format!("packing the game's files failed:\n{}", told.join("\n")));
    }
    own::copy(&packed, to)?;
    own::remove(&packed)?;
    Ok(libraries)
}

pub(super) const HOST_ARCH: &str = if cfg!(target_arch = "aarch64") { "arm64" } else { "x86_64" };

/// The app's folder, the problems seen in its first second, and its size.
pub fn build(project: &Path) -> Result<Value, String> {
    let program = game::engine()?.real().map_err(|error| error.to_string())?;
    app(project, &program, None, true)
}

pub(super) fn app(project: &Path, runtime: &Path, target: Option<(&str, &str)>, native: bool) -> Result<Value, String> {
    if runtime.starts_with(project) {
        return Err("Studio runtime must be outside the project".into());
    }
    let graphics = super::graphics::Kit::read(runtime, project)?;
    if native && target.is_some() && graphics.is_none() {
        return Err("native Mac kit export requires Studio graphics".into());
    }
    // A root-level all export has an empty directory suffix, but still has an architecture.
    let arch = target.map_or(HOST_ARCH, |(_, arch)| arch);
    let roster = mac_roster(runtime, arch)?;
    let target = target.map_or("", |(directory, _)| directory);
    let folder = game::prepare(project)?.0;
    let mut problems = game::ready(project, &folder)?;
    let name = name(project);
    let out = project.join("build").join(target);
    // made where no game can meddle, as others' programs make some of it
    let bench = Bench::new()?;
    let app = bench.path(&format!("{name}.app"));
    let place = out.join(format!("{name}.app"));
    // only ever removes what it made: a folder by this name that is an app of ces's
    if place.exists() && !place.join("Contents/Resources/game.ces").exists() {
        return Err(format!("{} is there already and ces did not make it", place.display()));
    }
    let contents = app.join("Contents");
    let make = |path: &str| {
        let path = contents.join(path);
        own::make_folder(&path).map(|()| path)
    };
    let (programs, libraries, resources) = (make("MacOS")?, make("Frameworks")?, make("Resources")?);
    own::write(&project.join("build/.gdignore"), "")?;
    own::write(&resources.join("game.ces"), "made by ces build\n")?;

    for library in pack(project, &folder, &resources.join(format!("{name}.pck")), &[])? {
        let copied = libraries.join(library.file_name().unwrap_or_default());
        own::copy(&library, &copied)?;
        mac_arch(&copied, arch)?;
    }
    if let Some(kit) = &graphics {
        kit.export(&contents)?;
        for path in [super::graphics::LOADER, super::graphics::DRIVER] {
            mac_arch(&contents.join(path), arch)?;
        }
    }
    let program = programs.join(&name);
    copy_mac_runtime(runtime, &program)?;
    if mac_roster(&program, arch)? != roster {
        return Err("Mac profile roster changed during export".into());
    }
    let name_xml = xml(&name);
    // The Apple Silicon Mesa driver shipped with 0.4 targets macOS 27.2.
    let minimum = if arch == "arm64" && graphics.is_some() { "27.2" } else { "13.0" };
    let (version, id) = (xml(&version(project)), id(&name));
    own::write(&contents.join("Info.plist"), format!("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n\
        <plist version=\"1.0\"><dict>\n<key>CFBundleExecutable</key><string>{name_xml}</string>\n<key>CFBundleName</key><string>{name_xml}</string>\n\
        <key>CFBundleIdentifier</key><string>{id}</string>\n<key>CFBundlePackageType</key><string>APPL</string>\n\
        <key>CFBundleShortVersionString</key><string>{version}</string>\n<key>CFBundleVersion</key><string>{version}</string>\n\
        <key>LSMinimumSystemVersion</key><string>{minimum}</string>\n<key>NSHighResolutionCapable</key><true/>\n\
        <key>LSApplicationCategoryType</key><string>public.app-category.games</string>\n</dict></plist>\n"))?;
    // signed for this machine only: to give it to others without a warning takes the maker's Apple account
    for entry in std::fs::read_dir(&libraries).into_iter().flatten().flatten() {
        let path = entry.path();
        if graphics.is_some() && [super::graphics::LOADER, super::graphics::DRIVER].iter().any(|f| path == contents.join(f)) {
            // Preserve the signed loader and driver byte for byte.
            run("codesign", &["--verify".as_ref(), "--strict".as_ref(), path.as_os_str()])?;
        } else {
            run("codesign", &["-f".as_ref(), "-s".as_ref(), "-".as_ref(), path.as_os_str()])?;
        }
    }
    run("codesign", &["-f".as_ref(), "-s".as_ref(), "-".as_ref(), app.as_os_str()])?;
    let check_app = |path: &Path| -> Result<(), String> {
        let base = path.join("Contents");
        if mac_roster(&base.join("MacOS").join(&name), arch)? != roster {
            return Err("signed Mac CPU profile mismatch".into());
        }
        if let Some(kit) = &graphics {
            kit.check(&base)?;
        }
        run("/usr/bin/codesign", &["--verify".as_ref(), "--deep".as_ref(), "--strict".as_ref(), path.as_os_str()])
    };
    check_app(&app)?;

    let packed = bench.path("app.zip");
    run("ditto", &["-c".as_ref(), "-k".as_ref(), "--keepParent".as_ref(), app.as_os_str(), packed.as_os_str()])?;
    let zip = out.join(format!("{name}.zip"));
    own::copy(&packed, &zip)?;
    own::remove(&place)?;
    own::copy_all(&app, &place)?;
    check_app(&place)?;
    let (app, program) = (&place, place.join("Contents/MacOS").join(&name));

    if !native {
        return Ok(json!({"app": app, "zip": zip, "problems": problems, "smoke": "unverified on this architecture"}));
    }
    // its first second, away from the project
    let mut game = Game::app(&program, runtime, &folder, Options { headless: true, seed: 1, ..Options::default() })?;
    if let Err(error) = game.ask(&json!({"steps": [{"wait": 60}]}), std::time::Duration::from_secs(30)) {
        problems.push(format!("ERROR: {error}"));
    }
    problems.extend(game.news().0);
    let size = zip.metadata().map_or(0, |data| data.len()) as f64 / 1e6;
    Ok(json!({"app": app, "zip": format!("{} ({size:.1} MB)", zip.display()), "problems": problems}))
}

// A profile marker promises every listed binary. Generic copying still permits
// optional variants for other users. Compare this exact roster across the copy.
fn mac_arch(path: &Path, arch: &str) -> Result<(), String> {
    own::file(path).map_err(|e| e.to_string())?;
    run("/usr/bin/lipo", &[path.as_os_str(), "-verify_arch".as_ref(), arch.as_ref()])
}

pub(super) fn mac_roster(program: &Path, arch: &str) -> Result<Vec<(String, String)>, String> {
    let executable = |path: &Path| {
        let meta = own::file(path).and_then(|f| f.metadata()).map_err(|e| e.to_string())?;
        if !own::runnable(&meta) {
            return Err(format!("invalid Mac executable {}", path.display()));
        }
        mac_arch(path, arch)
    };
    executable(program)?;
    let marker = profile_marker(program);
    let mut roster = Vec::new();
    match marker.symlink_metadata() {
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => {}
        Err(e) => return Err(e.to_string()),
        Ok(_) => {
            let roles: &[&str] = if arch == "arm64" { &["portable", "m3", "m5"] } else { &["portable", "avx2"] };
            let pins = own::read_text(&marker).map_err(|e| e.to_string())?;
            let mut remaining = roles;
            for line in pins.lines() {
                let (role, hash) = line.split_once(' ').ok_or("invalid Mac profile")?;
                let index = remaining.iter().position(|r| *r == role).ok_or("unexpected Mac profile or order")?;
                remaining = &remaining[index + 1..];
                let path = program.with_added_extension(role);
                super::graphics::verify_digest(&path, &json!(hash.to_ascii_lowercase()), "CPU profile")?;
                executable(&path)?;
                roster.push((role.to_owned(), hash.to_owned()));
            }
            if !matches!(roster.first(), Some((role, _)) if role == "portable") {
                return Err("missing portable Mac profile".into());
            }
        }
    }
    for role in ["portable", "m3", "m5", "avx2", "a76"] {
        if !roster.iter().any(|(name, _)| name == role)
            && !matches!(program.with_added_extension(role).symlink_metadata(), Err(e) if e.kind() == std::io::ErrorKind::NotFound)
        {
            return Err(format!("unlisted Mac profile {role}"));
        }
    }
    Ok(roster)
}

// A Studio window is itself an export. Keep the pins it needs to export again.
fn copy_mac_runtime(from: &Path, to: &Path) -> Result<(), String> {
    let profiles = copy_runtime(from, to, &["portable", "m3", "m5", "avx2"])?;
    if !profiles.is_empty() {
        let mut pins = String::new();
        for (suffix, sha) in profiles {
            super::graphics::verify_digest(&to.with_added_extension(&suffix), &json!(sha.to_ascii_lowercase()), "CPU profile")?;
            pins.push_str(&format!("{suffix} {sha}\n"));
        }
        own::write(&profile_marker(to), pins)?;
    }
    Ok(())
}

// Signed Mac apps keep only code in Contents/MacOS. Data belongs in Resources.
// A loose kit still keeps its marker beside the launcher, including game.exe.
pub(super) fn profile_marker(program: &Path) -> PathBuf {
    let marker = program.with_added_extension("profiles");
    if let Some(dir) = program.parent().filter(|d| d.ends_with("Contents/MacOS")) {
        return dir.with_file_name("Resources").join(marker.file_name().unwrap());
    }
    marker
}

/// Build All supplies a baseline launcher and digest-pinned siblings. Normal kits remain single files.
pub(super) fn copy_runtime(from: &Path, to: &Path, variants: &[&str]) -> Result<Vec<(String, String)>, String> {
    let mut copied = Vec::new();
    own::copy(from, to)?;
    let marker = profile_marker(from);
    if marker.exists() {
        let text = own::read_text(&marker).map_err(|err| err.to_string())?;
        let mut profiles = Vec::new();
        for line in text.lines() {
            let Some((name, sha)) = line.split_once(' ') else { return Err("incomplete profile".into()) };
            if sha.len() != 64 || !sha.bytes().all(|b| b.is_ascii_hexdigit()) || profiles.iter().any(|(key, _)| *key == name) {
                return Err("invalid profile pin".into());
            }
            profiles.push((name, sha));
        }
        if profiles.first().map(|(name, _)| name) != variants.first() || profiles.iter().any(|(name, _)| !variants.contains(name)) {
            return Err(format!("invalid runtime list {}", marker.display()));
        }
        for (suffix, sha) in profiles {
            let source = from.with_added_extension(suffix);
            if suffix.starts_with("portable") || source.is_file() {
                own::copy(&source, &to.with_added_extension(suffix))?;
                copied.push((suffix.to_owned(), sha.to_owned()));
            }
        }
    }
    Ok(copied)
}

#[cfg(test)]
mod profile_tests {
    use super::*;

    #[test]
    fn windows_copy_requires_the_portable_sibling() {
        let bench = Bench::new().unwrap();
        let input = bench.path("input/game.exe");
        let dest = bench.path("output/Two Words.exe");
        let copy = || copy_runtime(&input, &dest, &["portable.exe", "avx2.exe"]);
        own::write(&input, "launcher").unwrap();
        let marker = profile_marker(&input);
        let pins = format!("portable.exe {}\navx2.exe {}\n", "a".repeat(64), "b".repeat(64));
        own::write(&marker, &pins).unwrap();
        assert!(copy().is_err());
        own::write(&input.with_added_extension("portable.exe"), "base").unwrap();
        assert_eq!(copy().unwrap().len(), 1);
        assert_eq!(own::read_text(&dest.with_added_extension("portable.exe")).unwrap(), "base");
        own::write(&input.with_added_extension("avx2.exe"), "fast").unwrap();
        assert_eq!(copy().unwrap().len(), 2);
        assert_eq!(own::read_text(&dest.with_added_extension("avx2.exe")).unwrap(), "fast");
    }

    #[test]
    fn mac_export_checks_each_promised_profile_and_cpu() {
        use std::os::unix::fs::PermissionsExt;
        let bench = Bench::new().unwrap();
        let base = bench.path("input/game");
        let dest = bench.path("Example.app/Contents/MacOS/Example");
        let current = std::env::current_exe().unwrap();
        let digest = Command::new("/usr/bin/shasum").args(["-a", "256"]).arg(&current).output().unwrap();
        assert!(digest.status.success());
        let sha = &String::from_utf8(digest.stdout).unwrap()[..64];
        own::copy(&current, &base).unwrap();
        assert!(mac_roster(&base, HOST_ARCH).unwrap().is_empty());
        let (tuned, wrong) = if HOST_ARCH == "arm64" { ("m5", "x86_64") } else { ("avx2", "arm64") };
        assert!(mac_roster(&base, wrong).is_err());
        let marker = profile_marker(&base);
        let portable = base.with_added_extension("portable");
        own::copy(&current, &portable).unwrap();
        assert!(mac_roster(&base, HOST_ARCH).is_err());
        own::write(&marker, format!("portable {sha}\n")).unwrap();
        assert_eq!(mac_roster(&base, HOST_ARCH).unwrap().len(), 1);
        own::write(&marker, format!("portable {sha}\n{tuned} {sha}\n")).unwrap();
        assert!(mac_roster(&base, HOST_ARCH).is_err());
        let profile = base.with_added_extension(tuned);
        own::copy(&current, &profile).unwrap();
        copy_mac_runtime(&base, &dest).unwrap();
        let expected = mac_roster(&base, HOST_ARCH).unwrap();
        assert_eq!(expected.len(), 2);
        assert_eq!(mac_roster(&dest, HOST_ARCH).unwrap(), expected);
        std::fs::set_permissions(&profile, std::fs::Permissions::from_mode(0o644)).unwrap();
        assert!(mac_roster(&base, HOST_ARCH).is_err());
        own::write(&dest.with_added_extension(tuned), "changed").unwrap();
        assert!(mac_roster(&dest, HOST_ARCH).is_err());
    }

    #[test]
    fn studio_reexports_only_verified_installed_profiles() {
        let bench = Bench::new().unwrap();
        let kit = bench.path("game");
        let studio = bench.path("Renamed.app/Contents/MacOS/Command Engine Studio");
        let game = bench.path("Demo.app/Contents/MacOS/Demo.v2");
        let sha = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        own::write(&kit, "launcher").unwrap();
        copy_mac_runtime(&kit, &studio).unwrap();
        assert!(!profile_marker(&studio).exists());
        let pins = format!("portable {sha}\nm5 {sha}\n");
        own::write(&kit.with_added_extension("profiles"), format!("{pins}m3 {sha}\n")).unwrap();
        assert!(copy_mac_runtime(&kit, &studio).is_err());
        own::write(&kit.with_added_extension("portable"), "abc").unwrap();
        own::write(&kit.with_added_extension("m5"), "bad").unwrap();
        assert!(copy_mac_runtime(&kit, &studio).unwrap_err().contains("mismatch"));
        assert!(!profile_marker(&studio).exists());
        own::write(&kit.with_added_extension("m5"), "abc").unwrap();
        copy_mac_runtime(&kit, &studio).unwrap();
        copy_mac_runtime(&studio, &game).unwrap();
        for exe in [&studio, &game] {
            assert!(!exe.with_added_extension("profiles").exists());
            let marker = profile_marker(exe);
            assert!(marker.parent().unwrap().ends_with("Contents/Resources"));
            assert_eq!(own::read_text(&marker).unwrap(), pins);
            for suffix in ["portable", "m5"] {
                assert_eq!(own::read(&exe.with_added_extension(suffix)).unwrap(), b"abc");
            }
        }
    }
}

/// Studio uses one path hash per source. Only drop the exact obsolete counterpart,
/// never other imports whose source happens to have the same basename.
fn stale_picture(place: &str, note: &str) -> Option<PathBuf> {
    let made = game::made_from(&format!("res://{place}"));
    let path = Path::new(&made);
    let current = note.lines().find_map(|line| line.strip_prefix("path="))?.trim_matches('"');
    let old = if current == made {
        "stex"
    } else if Path::new(current) == path.with_extension("stex") {
        "res"
    } else {
        return None;
    };
    Some(Path::new(path.file_name()?).with_extension(old))
}

#[test]
fn cooker_filters_only_the_matching_studio_sibling() {
    let name = "a/ui-bar.png";
    let path = game::made_from("res://a/ui-bar.png");
    let note = format!("path=\"{path}\"");
    let stale = stale_picture(name, &note).unwrap();
    assert_eq!(stale.extension().unwrap(), "stex");
    assert!(stale_picture("b/ui-bar.png", &note).is_none());
    assert!(stale_picture(name, "path=\"res://unrelated.res\"").is_none());
    assert_eq!(stale_picture(name, &note.replace(".res\"", ".stex\"")).unwrap(), stale.with_extension("res"));
}
