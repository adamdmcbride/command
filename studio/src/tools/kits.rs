//! Games for iPhone, iPad, Apple TV, Windows and a Raspberry Pi 5 (pi.rs). Each has its engine in a kit, which the engine's build.sh makes once.
use super::own::Real;
use super::own::{self, Bench};
use super::{build, game};
use serde_json::{json, Value};

#[path = "target.rs"]
pub mod target;
#[path = "pi.rs"]
pub mod pi;
use std::path::{Path, PathBuf};

fn kit_root() -> PathBuf {
    std::env::var_os("COMMAND_KITS").map(PathBuf::from).or_else(|| {
        let exe = game::engine().ok()?;
        if !exe.with_added_extension("profiles").is_file() {
            return None;
        }
        Some(exe.parent()?.parent()?.to_owned())
    }).or_else(|| {
        // the Windows edition carries its kits beside ces.exe
        let beside = std::env::current_exe().ok()?.parent()?.join("kits");
        (cfg!(any(windows, target_os = "linux")) && beside.is_dir()).then_some(beside)
    }).unwrap_or_else(|| own::support().join("Command Engine/kits"))
}

/// The game program of a platform's kit, if this Mac has it.
fn kit(platform: &str, program: &str) -> Option<PathBuf> {
    let place = kit_root();
    place.join(platform).join(program).real().ok().filter(|path| path.is_file())
}

fn none(platform: &str) -> String {
    format!("there is no {platform} kit on this Mac yet. With the engine's source: `engine/kit.sh {platform}` in a Godot checkout, then `./build.sh {platform}` (once; the top of each says how)")
}

/// The game's `.command`, where it is made, the folder it is put in at the end, and the problems the game has. Files are written over, not removed: an Xcode project there keeps its team.
fn start(project: &Path, kind: &str) -> Result<(PathBuf, Bench, PathBuf, Vec<String>), String> {
    let folder = game::prepare(project)?.0;
    let problems = game::ready(project, &folder)?;
    let out = project.join("build").join(kind);
    own::write(&project.join("build/.gdignore"), "")?;
    Ok((folder, Bench::new()?, out, problems))
}

fn pack(project: &Path, folder: &Path, to: &Path, more: &[(&str, PathBuf)], problems: &mut Vec<String>) -> Result<(), String> {
    for library in build::pack(project, folder, to, more)? {
        problems.push(format!("WARNING: {} is for Macs, and was left out", library.display()));
    }
    Ok(())
}

fn size(path: &Path) -> String {
    format!("{:.1} MB", path.metadata().map_or(0, |data| data.len()) as f64 / 1e6)
}

/// An Xcode project for the machine itself, and an app for Apple's Simulator.
pub fn apple(project: &Path, kind: &str) -> Result<Value, String> {
    let simulator = format!("{kind}-simulator");
    let kits = (kit(kind, "game"), kit(&simulator, "game"));
    if kits == (None, None) {
        return Err(none(kind));
    }
    let (folder, bench, end, mut problems) = start(project, kind)?;
    let out = bench.path("out");
    let name = build::name(project);
    // a screen has the shape it has: the game's picture fills it, unless the game says how
    let mut more = Vec::new();
    if build::setting(project, "display", "window/stretch/mode").is_none() && !project.join("override.cfg").exists() {
        let file = folder.join("screen.cfg");
        own::write(&file, "[display]\n\nwindow/stretch/mode=\"canvas_items\"\nwindow/stretch/aspect=\"expand\"\n")?;
        more.push(("override.cfg", file));
    }
    let packed = out.join("Game.pck");
    pack(project, &folder, &packed, &more, &mut problems)?;
    let upright = build::setting(project, "display", "window/handheld/orientation");
    let plist = |id: &str, more: &str| plist(kind, &name, &build::version(project), id, upright.as_deref().unwrap_or("0"), more);
    let mut made = json!({});
    if let Some(program) = kits.0 {
        own::copy(&program, &out.join("Game"))?;
        own::write(&out.join("Info.plist"), plist("$(PRODUCT_BUNDLE_IDENTIFIER)", ""))?;
        let icon = kind == "ios" && icon(project, &out);
        let file = out.join("Game.xcodeproj");
        if !end.join("Game.xcodeproj/project.pbxproj").exists() {
            own::write(&file.join("project.pbxproj"), xcode(kind, &build::id(&name), icon))?;
        }
        made["xcode"] = json!(end.join("Game.xcodeproj"));
        made["size"] = json!(format!("{} and the game's own {}", size(&program), size(&packed)));
        made["next"] = json!("open the Xcode project, choose your team under Signing, plug the device in and press Run");
    }
    if let Some(program) = kits.1 {
        let app = out.join("Simulator/Game.app");
        own::copy(&program, &app.join("Game"))?;
        own::copy(&packed, &app.join("Game.pck"))?;
        let machine = if kind == "ios" { "iPhoneSimulator" } else { "AppleTVSimulator" };
        own::write(&app.join("Info.plist"), plist(&build::id(&name), &format!("<key>CFBundleSupportedPlatforms</key><array><string>{machine}</string></array>\n")))?;
        build::run("codesign", &["-f".as_ref(), "-s".as_ref(), "-".as_ref(), app.as_os_str()])?;
        let app = end.join("Simulator/Game.app");
        made["simulator"] = json!(app);
        made["to try it"] = json!(format!("xcrun simctl install booted '{}' && xcrun simctl launch booted {}", app.display(), build::id(&name)));
    }
    own::copy_all(&out, &end)?;
    made["problems"] = json!(problems);
    Ok(made)
}

fn plist(kind: &str, name: &str, version: &str, id: &str, upright: &str, more: &str) -> String {
    let ways = |names: &[&str]| names.iter().map(|way| format!("<string>UIInterfaceOrientation{way}</string>")).collect::<String>();
    let ways = match upright {
        "1" | "5" => ways(&["Portrait", "PortraitUpsideDown"]),
        "6" => ways(&["Portrait", "PortraitUpsideDown", "LandscapeLeft", "LandscapeRight"]),
        _ => ways(&["LandscapeLeft", "LandscapeRight"]),
    };
    let (name, version) = (build::xml(name), build::xml(version));
    let (family, least, own) = if kind == "ios" {
        ("<integer>1</integer><integer>2</integer>", "15.0", format!("<key>LSRequiresIPhoneOS</key><true/>\n<key>UIRequiresFullScreen</key><true/>\n<key>UIStatusBarHidden</key><true/>\n\
            <key>CADisableMinimumFrameDurationOnPhone</key><true/>\n<key>UISupportedInterfaceOrientations</key><array>{ways}</array>\n"))
    } else {
        ("<integer>3</integer>", "17.0", "<key>GCSupportsControllerUserInteraction</key><true/>\n".to_string())
    };
    format!("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n\
        <plist version=\"1.0\"><dict>\n<key>CFBundleExecutable</key><string>Game</string>\n<key>CFBundleName</key><string>{name}</string>\n<key>CFBundleDisplayName</key><string>{name}</string>\n\
        <key>CFBundleIdentifier</key><string>{id}</string>\n<key>CFBundlePackageType</key><string>APPL</string>\n<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>\n\
        <key>CFBundleShortVersionString</key><string>{version}</string>\n<key>CFBundleVersion</key><string>{version}</string>\n\
        <key>MinimumOSVersion</key><string>{least}</string>\n<key>UIDeviceFamily</key><array>{family}</array>\n<key>UILaunchScreen</key><dict/>\n\
        <key>ITSAppUsesNonExemptEncryption</key><false/>\n{own}{more}</dict></plist>\n")
}

/// The game's icon as Xcode wants it.
fn icon(project: &Path, out: &Path) -> bool {
    let Some(from) = build::setting(project, "application", "config/icon").map(|place| project.join(place.trim_start_matches("res://"))).filter(|path| game::ends(path, &["png", "jpg", "webp"])) else { return false };
    let Ok(bench) = Bench::new() else { return false };
    let copy = bench.path("icon");
    let set = out.join("Assets.xcassets/AppIcon.appiconset");
    let to = set.join("icon.png");
    own::copy(&from, &copy).is_ok()
        && own::write(&set.join("Contents.json"), "{\"images\":[{\"filename\":\"icon.png\",\"idiom\":\"universal\",\"platform\":\"ios\",\"size\":\"1024x1024\"}],\"info\":{\"author\":\"ces\",\"version\":1}}\n").is_ok()
        && build::run("sips", &["-s".as_ref(), "format".as_ref(), "png".as_ref(), "-z".as_ref(), "1024".as_ref(), "1024".as_ref(), copy.as_os_str(), "--out".as_ref(), to.as_os_str()]).is_ok()
}

/// The text of an Xcode project whose app is the kit's program and the pack, which Xcode copies in and signs.
fn xcode(kind: &str, id: &str, icon: bool) -> String {
    let (sdk, family, least) = if kind == "ios" { ("iphoneos", "1,2", "IPHONEOS_DEPLOYMENT_TARGET = 15.0") } else { ("appletvos", "3", "TVOS_DEPLOYMENT_TARGET = 17.0") };
    let (icon_file, icon_phase, icon_setting) = if icon {
        ("A9 = {isa = PBXFileReference; lastKnownFileType = folder.assetcatalog; path = Assets.xcassets; sourceTree = \"<group>\";};\nB9 = {isa = PBXBuildFile; fileRef = A9;};\n", "B9, ",
            "ASSETCATALOG_COMPILER_APPICON_NAME = AppIcon; ")
    } else {
        ("", "", "")
    };
    format!("// !$*UTF8*$!\n{{archiveVersion = 1; classes = {{}}; objectVersion = 56; rootObject = A1;\nobjects = {{\n\
        A1 = {{isa = PBXProject; buildConfigurationList = A6; compatibilityVersion = \"Xcode 14.0\"; mainGroup = A2; targets = (A3);}};\n\
        A2 = {{isa = PBXGroup; children = (A7, A8{}); sourceTree = \"<group>\";}};\n\
        A3 = {{isa = PBXNativeTarget; name = Game; productName = Game; productType = \"com.apple.product-type.application\"; productReference = A7; buildConfigurationList = A6; buildPhases = (A4, A5); buildRules = (); dependencies = ();}};\n\
        A4 = {{isa = PBXResourcesBuildPhase; buildActionMask = 2147483647; files = ({icon_phase}B8); runOnlyForDeploymentPostprocessing = 0;}};\n\
        A5 = {{isa = PBXShellScriptBuildPhase; buildActionMask = 2147483647; files = (); inputPaths = (\"$(SRCROOT)/Game\"); outputPaths = (\"$(TARGET_BUILD_DIR)/$(EXECUTABLE_PATH)\"); runOnlyForDeploymentPostprocessing = 0; shellPath = /bin/sh; shellScript = \"cp \\\"$SCRIPT_INPUT_FILE_0\\\" \\\"$SCRIPT_OUTPUT_FILE_0\\\"\";}};\n\
        A6 = {{isa = XCConfigurationList; buildConfigurations = (C1); defaultConfigurationName = Release;}};\n\
        C1 = {{isa = XCBuildConfiguration; name = Release; buildSettings = {{SDKROOT = {sdk}; SUPPORTED_PLATFORMS = {sdk}; ARCHS = arm64; TARGETED_DEVICE_FAMILY = \"{family}\"; {least}; INFOPLIST_FILE = Info.plist; GENERATE_INFOPLIST_FILE = NO; PRODUCT_NAME = Game; PRODUCT_BUNDLE_IDENTIFIER = \"{id}\"; CODE_SIGN_STYLE = Automatic; ENABLE_USER_SCRIPT_SANDBOXING = NO; {icon_setting}}};}};\n\
        A7 = {{isa = PBXFileReference; explicitFileType = wrapper.application; path = Game.app; sourceTree = BUILT_PRODUCTS_DIR;}};\n\
        A8 = {{isa = PBXFileReference; lastKnownFileType = file; path = Game.pck; sourceTree = \"<group>\";}};\n\
        B8 = {{isa = PBXBuildFile; fileRef = A8;}};\n{icon_file}}};}}\n", if icon { ", A9" } else { "" })
}

/// A folder to unpack and play from, and a zip of it.
pub fn windows(project: &Path, prepared: Option<&Value>) -> Result<Value, String> {
    let program = desktop_program(&kit_root(), "windows", "game.exe")?.ok_or_else(|| none("windows"))?;
    // A separately cooked pack can contain target-specific imports with no
    // source on this host. Never re-import it or infer this mode from disk.
    let (folder, bench, end, mut problems) = if prepared.is_some() {
        let folder = game::prepare(project)?.0;
        own::write(&project.join("build/.gdignore"), "")?;
        (folder, Bench::new()?, project.join("build/windows"), Vec::new())
    } else {
        start(project, "windows")?
    };
    let out = bench.path("out");
    let name: String = build::name(project).chars().filter(|c| !"<>|?*:/\\\"".contains(*c)).collect();
    let name = name.trim_end_matches(['.', ' ']);
    let game = out.join(name);
    build::copy_runtime(&program, &game.join(format!("{name}.exe")), &["portable.exe","avx2.exe"])?;
    super::graphics::export_windows(&program, &game.join(format!("{name}.exe")))?;
    let packed = game.join(format!("{name}.pck"));
    if let Some(pin) = prepared {
        // Check the private copy before zip or publication. No project-provided
        // executable, driver or destination paths are accepted.
        own::copy(&folder.join("windows.pck"), &packed)?;
        super::graphics::verify_digest(&packed, pin, "Windows PCK")?;
        let mut magic = [0; 4];
        let mut file = own::file(&packed).map_err(|e| e.to_string())?;
        std::io::Read::read_exact(&mut file, &mut magic).map_err(|e| e.to_string())?;
        if &magic != b"GDPC" {
            return Err("expected a Godot PCK".into());
        }
    } else {
        pack(project, &folder, &packed, &[], &mut problems)?;
    }
    let zip = out.join(format!("{name}.zip"));
    #[cfg(target_os = "macos")]
    build::run("ditto", &["-c".as_ref(), "-k".as_ref(), "--keepParent".as_ref(), "--norsrc".as_ref(), game.as_os_str(), zip.as_os_str()])?;
    #[cfg(windows)]
    build::run("tar.exe", &["-a".as_ref(), "-cf".as_ref(), zip.as_os_str(), "-C".as_ref(), out.as_os_str(), "--".as_ref(), name.as_ref()])?;
    #[cfg(target_os = "linux")]
    {
        let zipped = std::process::Command::new("zip").current_dir(&out)
            .args(["-qr", "-X"]).arg(&zip).args(["--", name]).output().map_err(|e| e.to_string())?;
        if !zipped.status.success() { return Err("Could not create the Windows ZIP".into()); }
    }
    own::copy_all(&out, &end)?;
    Ok(json!({"folder": end.join(name), "zip": format!("{} ({})", end.join(format!("{name}.zip")).display(), size(&zip)), "problems": problems}))
}

// Resolve only the kits root. own::file rejects links through the target
// directory or launcher, including aliases that would hide the marker.
fn linux_program(root: &Path, kind: &str) -> Result<Option<PathBuf>, String> {
    desktop_program(root, kind, "game")
}

fn desktop_program(root: &Path, kind: &str, leaf: &str) -> Result<Option<PathBuf>, String> {
    let root = match root.real() {
        Ok(path) => path,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(None),
        Err(e) => return Err(e.to_string()),
    };
    let path = root.join(kind).join(leaf);
    match own::file(&path) {
        Ok(_) => Ok(Some(path)),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(None),
        Err(e) => Err(format!("{}: {e}", path.display())),
    }
}

struct LinuxProfiles(Vec<(String, String)>);

impl LinuxProfiles {
    // Reject stale CPU siblings before overlaying a previous loose export.
    // The marker belongs to the input kit only. Leave unrelated files alone.
    fn no_extras(&self, base: &Path, source: bool) -> Result<(), String> {
        for role in ["portable", "avx2", "a76", "m3", "m5", "profiles"] {
            if (source && role == "profiles") || self.0.iter().any(|(name, _)| name == role) {
                continue;
            }
            let path = base.with_added_extension(role);
            match own::file(&path) {
                Err(e) if e.kind() == std::io::ErrorKind::NotFound => {}
                _ => return Err(format!("unexpected Linux runtime file {}", path.display())),
            }
        }
        Ok(())
    }

    fn check(&self, base: &Path) -> Result<(), String> {
        let executable = |path: &Path| {
            let meta = own::file(path).and_then(|f| f.metadata()).map_err(|e| e.to_string())?;
            if !own::runnable(&meta) {
                return Err(format!("invalid Linux executable {}", path.display()));
            }
            Ok(())
        };
        self.no_extras(base, false)?;
        executable(base)?;
        for (role, sha) in &self.0 {
            let path = base.with_added_extension(role);
            executable(&path)?;
            super::graphics::verify_digest(&path, &json!(sha.to_ascii_lowercase()), "Linux CPU profile")?;
        }
        Ok(())
    }
}

fn stage_linux(program: &Path, to: &Path, loose: &Path, tuned: &str) -> Result<LinuxProfiles, String> {
    let marker = build::profile_marker(program);
    let read_marker = || match own::read_text(&marker) {
        Ok(text) => Ok(Some(text)),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(None),
        Err(e) => Err(format!("{}: {e}", marker.display())),
    };
    let declared = read_marker()?;
    let profiles = LinuxProfiles(build::copy_runtime(program, to, &["portable", tuned])?);
    // The generic copier may omit absent optional files. Here every advertised
    // row must survive, including the optimized row when it was supplied.
    if declared != read_marker()? || declared.as_deref().unwrap_or_default().lines()
        .ne(profiles.0.iter().map(|(role, sha)| format!("{role} {sha}")))
    {
        return Err("Linux runtime profiles changed or incomplete".into());
    }
    profiles.no_extras(program, true)?;
    profiles.no_extras(loose, false)?;
    profiles.check(to)?;
    // Only the executable and declared profiles exist before packing.
    let dir = to.parent().ok_or("missing Linux staging directory")?;
    if own::list(dir).map_err(|e| e.to_string())?.len() != profiles.0.len() + 1 {
        return Err("unexpected Linux staging files".into());
    }
    Ok(profiles)
}

/// Desktop Linux uses one pack per architecture. Pi-specific imports and Mesa checks stay in pi.rs.
pub fn linux(project: &Path, kind: &str) -> Result<Value, String> {
    let program = linux_program(&kit_root(), kind)?.ok_or_else(|| format!("missing {kind}/game in COMMAND_KITS"))?;
    linux_from(project, kind, &program)
}

// The ARM64 package targets Pi 5. Mobile leaves only one varying for
// custom shaders, while the One renderer packs them before its own.
fn renderer_lines(text: &str) -> Vec<&str> {
    let mut rendering = false;
    text.lines().filter_map(|line| {
        let line = line.trim();
        if line.starts_with('[') { rendering = line == "[rendering]"; }
        let line = if rendering { line } else { line.strip_prefix("rendering/")? };
        let key = line.split_once('=')?.0.trim();
        (key == "renderer/rendering_method" || key.starts_with("renderer/rendering_method.")).then_some(line)
    }).collect()
}

fn arm_settings(project: &Path) -> Result<Option<String>, String> {
    let overrides = project.join("override.cfg");
    if overrides.exists() {
        let text = own::read_text(&overrides).map_err(|e| e.to_string())?;
        let lines = renderer_lines(&text);
        if !lines.is_empty() {
            return Ok(Some(format!("[rendering]\n{}\n", lines.join("\n"))));
        }
    }
    let text = own::read_text(&project.join("project.godot")).map_err(|e| e.to_string())?;
    Ok(renderer_lines(&text).is_empty().then(|| pi::route_cfg("one")))
}

#[cfg(all(target_os = "linux", target_arch = "aarch64"))]
pub(super) fn default_one(project: &Path) -> bool {
    matches!(arm_settings(project), Ok(Some(cfg)) if cfg == pi::route_cfg("one"))
}

fn linux_from(project: &Path, kind: &str, program: &Path) -> Result<Value, String> {
    let (folder, bench, end, mut problems) = start(project, kind)?;
    let out = bench.path("out");
    let profile = if kind == "linux-arm" { "a76" } else { "avx2" };
    let profiles = stage_linux(program, &out.join("Game"), &end.join("Game"), profile)?;
    let mut more = Vec::new();
    let settings = if kind == "linux-arm" { arm_settings(project)? } else { None };
    if let Some(settings) = settings {
        // CPU profile launchers pass --main-pack, so an override.cfg inside
        // the pack may be skipped. Apply defaults to the packed project only.
        let file = folder.join("linux-arm-project.cfg");
        let mut text = own::read_text(&project.join("project.godot")).map_err(|e| e.to_string())?;
        text.push('\n');
        text.push_str(&settings);
        own::write(&file, text)?;
        more.push(("project.godot", file));
    }
    pack(project, &folder, &out.join("Game.pck"), &more, &mut problems)?;
    own::copy_all(&out, &end)?;
    profiles.check(&end.join("Game"))?;
    Ok(json!({"folder": end, "problems": problems}))
}

pub fn mac(project: &Path, kind: &str) -> Result<Value, String> {
    let plan = mac_plan(project, kind)?.ok_or_else(|| none(kind))?;
    plan.export(project, kind)
}

struct MacPlan {
    program: PathBuf,
    arch: &'static str,
    native: bool,
}

impl MacPlan {
    fn export(&self, project: &Path, directory: &str) -> Result<Value, String> {
        build::app(project, &self.program, Some((directory, self.arch)), self.native)
    }
}

// A native export runs a smoke test. Never let a target directory pick its executable.
fn mac_plan(project: &Path, kind: &str) -> Result<Option<MacPlan>, String> {
    let host = if cfg!(target_arch = "aarch64") { "mac" } else { "mac-intel" };
    let worker = game::engine()?;
    if worker.starts_with(project) {
        return Err("Studio runtime must be outside the project".into());
    }
    own::file(&worker).map_err(|e| e.to_string())?;
    let explicit = std::env::var_os("COMMAND_KITS").map(PathBuf::from);
    let native = kind == host;
    let exe = if native {
        if let Some(root) = explicit {
            let requested = root.join(kind).join("game");
            match requested.symlink_metadata() {
                Err(e) if e.kind() == std::io::ErrorKind::NotFound => {}
                _ => return Err("remove the separate host kit and use the selected Studio app".into()),
            }
        }
        if super::graphics::Kit::read(&worker, project)?.is_none() {
            return Err("native Mac kit export requires Studio graphics".into());
        }
        worker
    } else {
        // The project worker is always local. The foreign payload is only copied.
        let paired = worker.ends_with(Path::new(host).join("game"));
        let root = match explicit {
            Some(root) => root,
            None if paired => worker.ancestors().nth(2).ok_or("missing kit root")?.to_owned(),
            None => return Ok(None),
        };
        let other = root.join(kind).join("game");
        match other.symlink_metadata() {
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(None),
            Err(e) => return Err(e.to_string()),
            Ok(_) => {}
        }
        if root.starts_with(project) || !(paired && worker == root.join(host).join("game")
            || super::graphics::Kit::read(&worker, project)?.is_some()) {
            return Err("cross export needs the matching Build All launcher".into());
        }
        build::mac_roster(&worker, build::HOST_ARCH)?;
        for path in [&worker, &other] {
            own::file(path).map_err(|e| e.to_string())?;
            own::file(&build::profile_marker(path)).map_err(|e| e.to_string())?;
        }
        other
    };
    let arch = if kind == "mac-intel" { "x86_64" } else { "arm64" };
    build::mac_roster(&exe, arch)?;
    Ok(Some(MacPlan { program: exe, arch, native }))
}

// Validate installed desktop inputs in a private directory, before touching
// the project. The exporter checks the actual destination again on copy.
fn preflight(root: &Path, kind: &str) -> Result<Option<PathBuf>, String> {
    let windows = kind == "windows";
    let Some(program) = desktop_program(root, kind, if windows { "game.exe" } else { "game" })? else {
        return Ok(None);
    };
    let bench = Bench::new()?;
    if windows {
        let dest = bench.path("out/game.exe");
        build::copy_runtime(&program, &dest, &["portable.exe", "avx2.exe"])?;
        super::graphics::export_windows(&program, &dest)?;
    } else {
        let tuned = if kind == "linux" { "avx2" } else { "a76" };
        stage_linux(&program, &bench.path("out/Game"), &bench.path("loose/Game"), tuned)?;
    }
    Ok(Some(program))
}

/// Export with installed kits only. Source compilation stays in build.sh.
pub fn all(project: &Path, args: &Value) -> Result<Value, String> {
    // Resolve every desktop target before any target can prepare the project.
    let macs = ["mac", "mac-intel"].map(|kind| (kind, mac_plan(project, kind)));
    let root = kit_root();
    let others = ["windows", "linux", "linux-arm", "pi"].map(|kind| (kind, preflight(&root, kind)));
    let blocked = macs.iter().any(|(_, result)| result.is_err()) || others.iter().any(|(_, result)| result.is_err());
    let defer = || Some(Err("export blocked by another target's preflight failure".to_owned()));
    let mut exports = json!({});
    let mut problems = Vec::new();
    let scenes = ["glb", "gltf", "tiles"].into_iter().filter(|_| args.get("world").is_some());
    for kind in ["mac", "mac-intel", "windows", "linux", "linux-arm", "pi", "ios", "tvos", "page"].into_iter().chain(scenes) {
        let result = match kind {
            "glb" | "gltf" | "tiles" if blocked => defer(),
            "glb" | "gltf" | "tiles" => Some(super::world_export::build(project, args, kind)),
            "page" if !project.join("game.js").is_file() => None,
            "page" if blocked => defer(),
            "page" => Some(super::page::build(project)),
            "mac" | "mac-intel" => match &macs.iter().find(|(name, _)| *name == kind).unwrap().1 {
                Ok(None) => None,
                Err(error) => Some(Err(error.clone())),
                Ok(Some(_)) if blocked => defer(),
                Ok(Some(plan)) => Some(plan.export(project, if plan.native { "" } else { kind })),
            },
            "ios" | "tvos" if kit(kind, "game").or_else(|| kit(&format!("{kind}-simulator"), "game")).is_some() => {
                if blocked { defer() } else { Some(apple(project, kind)) }
            },
            "windows" | "linux" | "linux-arm" | "pi" => match &others.iter().find(|(name, _)| *name == kind).unwrap().1 {
                Ok(None) => None,
                Err(error) => Some(Err(error.clone())),
                Ok(Some(_)) if blocked => defer(),
                Ok(Some(_)) if kind == "windows" => Some(windows(project, None)),
                Ok(Some(program)) if kind == "pi" => Some(pi::build_from(project, args, program)),
                Ok(Some(program)) => Some(linux_from(project, kind, program)),
            },
            _ => None,
        };
        exports[kind] = match result {
            None => json!({"state":"unavailable"}),
            Some(Err(error)) => {
                problems.push(format!("{kind}: {error}"));
                json!({"state":"failed", "error":error})
            }
            Some(Ok(value)) => {
                if let Some(issues) = value["problems"].as_array() {
                    problems.extend(issues.iter().map(|issue| format!("{kind}: {issue}")));
                }
                json!({"state":"exported", "result":value})
            }
        };
    }
    Ok(json!({"exports":exports, "problems":problems}))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::os::unix::fs::{symlink, PermissionsExt};

    const SHA: &str = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

    fn executable(path: &Path, bytes: &str) {
        own::write(path, bytes).unwrap();
        std::fs::set_permissions(path, std::fs::Permissions::from_mode(0o755)).unwrap();
    }

    #[test]
    fn binds_target_below_root_before_resolving_player() {
        let b = Bench::new().unwrap();
        let root = b.path("kits");
        let pi = root.join("pi/game");
        executable(&pi, "single");
        symlink(&root, b.path("alias")).unwrap();
        assert_eq!(linux_program(&b.path("alias"), "pi").unwrap(), Some(pi.clone()));
        assert!(linux_program(&root, "linux").unwrap().is_none());
        symlink(root.join("pi"), root.join("linux")).unwrap();
        assert!(linux_program(&root, "linux").is_err());
        own::make_folder(&root.join("linux-arm")).unwrap();
        symlink(&pi, root.join("linux-arm/game")).unwrap();
        assert!(linux_program(&root, "linux-arm").is_err());
        executable(&b.path("other/linux-arm/game.portable"), "abc");
        symlink("game.portable", b.path("other/linux-arm/game")).unwrap();
        assert!(linux_program(&b.path("other"), "linux-arm").is_err());
    }

    #[test]
    fn pi_renderer_is_only_a_default() {
        let b = Bench::new().unwrap();
        let p = b.path("demo");
        own::write(&p.join("project.godot"), "[rendering]\n").unwrap();
        assert_eq!(arm_settings(&p).unwrap(), Some(pi::route_cfg("one")));
        own::write(&p.join("project.godot"), "[rendering]\nrenderer/rendering_method=\"mobile\"\n").unwrap();
        assert!(arm_settings(&p).unwrap().is_none());
        own::write(&p.join("project.godot"), "[rendering]\n").unwrap();
        own::write(&p.join("override.cfg"), "[display]\nwindow/size/viewport_width=800\n").unwrap();
        assert_eq!(arm_settings(&p).unwrap(), Some(pi::route_cfg("one")));
        let cfg = "[rendering]\nrenderer/rendering_method.linux = \"mobile\"\n";
        own::write(&p.join("override.cfg"), cfg).unwrap();
        assert_eq!(arm_settings(&p).unwrap().as_deref(), Some(cfg));
    }

    #[test]
    fn exact_linux_and_pi_profiles() {
        for (kind, profile, base) in [("linux", "avx2", "Game"), ("linux-arm", "a76", "Game"), ("pi", "a76", "Tiny-World")] {
            let b = Bench::new().unwrap();
            let source = b.path(kind).join("game");
            let portable = source.with_added_extension("portable");
            let tuned = source.with_added_extension(profile);
            let marker = build::profile_marker(&source);
            let loose = b.path("published").join(base);
            let stage = |n: &str| stage_linux(&source, &b.path(n).join(base), &loose, profile);
            executable(&source, "launcher");
            stage("single").unwrap();
            executable(&portable, "abc");
            assert!(stage("stripped").is_err());
            own::write(&marker, format!("portable {}\n", SHA.to_uppercase())).unwrap();
            stage("portable").unwrap();
            executable(&tuned, "abc");
            assert!(stage("undeclared").is_err());
            own::write(&marker, format!("portable {SHA}\n{profile} {SHA}\n")).unwrap();
            let both = stage("both").unwrap();
            own::copy_all(&b.path("both"), &b.path("published")).unwrap();
            own::write(&b.path("published/play.sh"), "fixture").unwrap();
            both.check(&loose).unwrap();
            executable(&loose.with_added_extension(profile), "bad");
            assert!(both.check(&loose).is_err());
            own::write(&tuned, "abc").unwrap();
            assert!(stage("mode").err().unwrap().contains("invalid Linux executable"));
            executable(&tuned, "bad");
            assert!(stage("wrong-tuned").err().unwrap().contains("Linux CPU profile mismatch"));
            executable(&tuned, "abc");
            executable(&portable, "bad");
            assert!(stage("wrong-portable").err().unwrap().contains("Linux CPU profile mismatch"));
            executable(&portable, "abc");
            own::write(&marker, format!("portable {SHA}\nportable {SHA}\n")).unwrap();
            assert!(stage("duplicate").is_err());
            let wrong = if profile == "a76" { "avx2" } else { "a76" };
            own::write(&marker, format!("portable {SHA}\n{wrong} {SHA}\n")).unwrap();
            assert!(stage("wrong-role").is_err());
        }
    }

    #[test]
    fn missing_advertised_and_stale_loose_profiles() {
        let b = Bench::new().unwrap();
        let source = b.path("pi/game");
        let marker = build::profile_marker(&source);
        let loose = b.path("published/Tiny/Tiny");
        let stage = |n: &str| stage_linux(&source, &b.path(n).join("Tiny"), &loose, "a76");
        executable(&source, "launcher");
        own::write(&marker, format!("portable {SHA}\na76 {SHA}\n")).unwrap();
        assert!(stage("no-portable").is_err());
        executable(&source.with_added_extension("portable"), "abc");
        assert!(stage("no-tuned").err().unwrap().contains("incomplete"));
        own::write(&marker, format!("portable {SHA}\n")).unwrap();
        own::write(&b.path("extra/Tiny.unknown"), "bad").unwrap();
        assert!(stage("extra").is_err());
        executable(&loose.with_added_extension("a76"), "abc");
        assert!(stage("stale").err().unwrap().contains("unexpected Linux runtime file"));
        let plain = b.path("fresh/game");
        executable(&plain, "single");
        symlink("missing", build::profile_marker(&plain)).unwrap();
        assert!(stage_linux(&plain, &b.path("bad/Game"), &b.path("new/Game"), "avx2").is_err());
    }
}
