//! Puts the AIs that make things (`make.rs`) on this Mac: those that suit its memory, with nothing to choose. `ces local` tells what
//! suits it and what of that is missing; `ces local get` fetches it, telling how far it is, and stops when stdin closes; the next goes
//! on from there. The studio's window (`app/`) asks both.
use super::own::Real;
use super::make;
use super::own;
use serde_json::{json, Value};
use std::io::{Read, Write};
use std::os::unix::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::Duration;

/// What one of them is to have, beside its programs.
struct Part {
    /// For a person: "pictures".
    what: &'static str,
    /// Its Python and packages, if it is of Python: the folder in envs.
    python: Option<(&'static str, &'static str, &'static [&'static str])>,
    /// On Hugging Face: what, at which revision, which files ("" for all), and where to; with no place, to its own store.
    files: &'static [(&'static str, &'static str, &'static str, &'static str)],
    /// What is there when all of it is.
    there: &'static [&'static str],
    /// Of those, the programs that come with the studio.
    ours: &'static [&'static str],
    /// How much there is to fetch, in tenths of a GB.
    size: u64,
}

const MFLUX: Option<(&str, &str, &[&str])> = Some(("mflux", "3.13", &["mlx>=0.32,<0.33", "mflux==0.24.0", "huggingface_hub[cli]"]));

/// Pictures take about the same memory as models with the big one; a Mac of 16 GB has no room for that.
const PICTURES: Part = Part { what: "pictures", python: MFLUX, ours: &[], size: 115,
    files: &[("mflux-community/z-image-turbo-mflux-q8", "4ccff28917346aa9daae49cd3c477cf5260a242c", "", "models/z-image-turbo-8bit")],
    there: &["envs/mflux/bin/mflux-generate-z-image-turbo", "models/z-image-turbo-8bit/transformer/0.safetensors", "models/z-image-turbo-8bit/transformer/1.safetensors",
        "models/z-image-turbo-8bit/transformer/2.safetensors", "models/z-image-turbo-8bit/transformer/3.safetensors", "models/z-image-turbo-8bit/text_encoder/0.safetensors",
        "models/z-image-turbo-8bit/text_encoder/1.safetensors", "models/z-image-turbo-8bit/vae/0.safetensors", "models/z-image-turbo-8bit/tokenizer/tokenizer.json"] };
const SMALL_PICTURES: Part = Part { what: "pictures", python: MFLUX, ours: &[], size: 64,
    files: &[("mflux-community/z-image-turbo-mflux-q4", "f427e257d8e6ffa03edd4d9ac554a05809da456c", "", "models/z-image-turbo-4bit")],
    there: &["envs/mflux/bin/mflux-generate-z-image-turbo", "models/z-image-turbo-4bit/transformer/0.safetensors", "models/z-image-turbo-4bit/transformer/1.safetensors",
        "models/z-image-turbo-4bit/text_encoder/0.safetensors", "models/z-image-turbo-4bit/text_encoder/1.safetensors", "models/z-image-turbo-4bit/vae/0.safetensors",
        "models/z-image-turbo-4bit/tokenizer/tokenizer.json"] };
const MODELS: Part = Part { what: "models", python: MFLUX, size: 77,
    files: &[("zimengxiong/hunyuan3d-mlx-shape-small", "b7536809d38ad13fe6a9b7769a41fd5d42e520df", "", "envs/hunyuan/weights/shape-small"),
        ("zimengxiong/hunyuan3d-mlx-paint-small", "29bab9dbf2a4a4f9c6988a41b0e891156a517a23", "unet/*", "envs/hunyuan/weights/paint/hunyuan3d-paint-v2-0"),
        ("zimengxiong/hunyuan3d-mlx-paint-small", "29bab9dbf2a4a4f9c6988a41b0e891156a517a23", "vae/*", "envs/hunyuan/weights/paint/hunyuan3d-paint-v2-0"),
        ("zimengxiong/hunyuan3d-mlx-paint-small", "29bab9dbf2a4a4f9c6988a41b0e891156a517a23", "realesrgan/*", "envs/hunyuan/weights/paint")],
    there: &["envs/hunyuan/bin/hy3d", "envs/hunyuan/bin/mlx.metallib", "envs/apple/bin/command-apple-ai", "envs/hunyuan/weights/shape-small/model.fp16.safetensors",
        "envs/hunyuan/weights/shape-small/config.yaml", "envs/hunyuan/weights/paint/hunyuan3d-paint-v2-0/unet/diffusion_pytorch_model.safetensors",
        "envs/hunyuan/weights/paint/hunyuan3d-paint-v2-0/vae/diffusion_pytorch_model.safetensors", "envs/hunyuan/weights/paint/realesrgan/rrdbnet_mlx.safetensors"],
    ours: &["envs/hunyuan/bin/hy3d", "envs/hunyuan/bin/mlx.metallib", "envs/apple/bin/command-apple-ai"] };
const SOUNDS: Part = Part { what: "sounds", ours: &[], size: 20,
    python: Some(("audio", "3.12", &["torch", "diffusers>=0.35", "transformers==4.49.0", "accelerate", "scipy", "soundfile", "huggingface_hub[cli]"])),
    files: &[("cvssp/audioldm-s-full-v2", "feeb3d14203495a4b6ac0893cbdedb2159b4819c", "*.json *.txt *.safetensors", "")],
    there: &["envs/audio/bin/python", "envs/audio/lib/python3.12/site-packages/diffusers/__init__.py",
        "hf/hub/models--cvssp--audioldm-s-full-v2/snapshots/feeb3d14203495a4b6ac0893cbdedb2159b4819c/unet/diffusion_pytorch_model.safetensors",
        "hf/hub/models--cvssp--audioldm-s-full-v2/snapshots/feeb3d14203495a4b6ac0893cbdedb2159b4819c/vocoder/model.safetensors"] };

/// What suits a Mac with so many GB of memory, which its graphics chip shares. Under 16 there is no room: there the AI that makes the
/// game makes its things in code.
fn suits(memory: u64) -> Vec<Part> {
    match memory {
        0..16 => Vec::new(),
        16..24 => vec![SMALL_PICTURES, MODELS, SOUNDS],
        _ => vec![PICTURES, MODELS, SOUNDS],
    }
}

fn missing(place: &Path, parts: Vec<Part>) -> Vec<Part> {
    parts.into_iter().filter(|part| !part.there.iter().all(|file| place.join(file).exists())).collect()
}

fn free(place: &Path) -> u64 {
    let there = place.ancestors().find(|up| up.exists()).unwrap_or(Path::new("/"));
    let out = Command::new("df").arg("-k").arg(there).output().map(|out| out.stdout).unwrap_or_default();
    String::from_utf8_lossy(&out).lines().nth(1).and_then(|line| line.split_whitespace().nth(3)?.parse::<u64>().ok()).unwrap_or(0) / (1 << 20)
}

/// The programs that come with the studio, when it is an app.
fn ours(file: &str) -> Option<PathBuf> {
    let me = std::env::current_exe().ok()?.real().ok()?;
    let path = me.parent()?.parent()?.join("Resources/makers").join(Path::new(file).file_name()?);
    path.is_file().then_some(path)
}

fn state() -> Value {
    let (place, memory) = (make::place(), make::system("hw.memsize") >> 30);
    inventory(&place, memory, free(&place))
}

fn inventory(place: &Path, memory: u64, available: u64) -> Value {
    let models = super::landmark::missing(place);
    let parts = suits(memory);
    let names = |parts: &[Part]| parts.iter().map(|part| part.what).collect::<Vec<_>>();
    let suited = names(&parts);
    let left = missing(place, parts);
    let size = left.iter().map(|part| part.size).sum::<u64>().div_ceil(10);
    // (what is fetched takes a little more room than it was, and a full disk stops a Mac)
    let room = available >= size * 5 / 4 + 15;
    let media = !suited.is_empty() && left.is_empty();
    json!({"memory": memory, "suits": suited, "missing": names(&left), "gb": size, "room": room, "media_ready": media,
        "native_world_ready": true, "world_ready": true, "world_missing": [], "world_model_missing": models,
        "ready": media && models.is_empty()})
}

fn tell(line: &Value) {
    let mut out = std::io::stdout();
    let _ = writeln!(out, "{line}").and_then(|()| out.flush());
}

pub fn main(args: &[String]) -> i32 {
    if args.first().is_none_or(|word| word != "get") {
        tell(&state());
        return 0;
    }
    let failed = if args.get(1).is_some_and(|s| s == "world") { world_model() } else { get() }.err();
    tell(&json!({"end": failed.clone().unwrap_or_default(), "failed": failed.is_some()}));
    i32::from(failed.is_some())
}

// Optional landmark weights only. Never download anything from a game's make request.
fn world_model() -> Result<(), String> {
    const SOURCE: &str = "https://huggingface.co/Qwen/Qwen3-0.6B-GGUF/resolve/23749fefcc72300e3a2ad315e1317431b06b590a/Qwen3-0.6B-Q8_0.gguf";
    let place = make::place();
    let dest = place.join(super::landmark::MODEL);
    let folder = place.join("models");
    own::make_folder(&folder)?;
    let lock = own::lock(&place.join("getting.lock"))?;
    lock.try_lock().map_err(|_| "Another download is in progress")?;
    let check = super::landmark::verify;
    if dest.exists() {
        return check(&dest);
    }
    let bench = own::Bench::in_folder(&folder)?;
    let file = bench.path("weights");
    let status = Command::new("/usr/bin/curl").env_clear()
        .args(["-q", "--proto", "=https", "--fail", "--silent", "--show-error", "--location", "--max-time", "600", "--output"])
        .arg(&file).arg(SOURCE).status().map_err(|e| e.to_string())?;
    if !status.success() {
        return Err(format!("Qwen3 download failed ({status})"));
    }
    check(&file)?;
    own::copy(&file, &dest)
}

/// The group of what runs now.
static RUNS: AtomicU32 = AtomicU32::new(0);

fn get() -> Result<(), String> {
    let place = make::place();
    let state = state();
    if state["room"] == false {
        return Err(format!("It takes {} GB, and this Mac's disk is too full for that.", state["gb"]));
    }
    let uv = ours("uv").or_else(|| super::ask::program("uv")).ok_or("uv, which fetches Python, is not here")?;
    own::make_folder(&place)?;
    let lock = std::fs::File::create(place.join("getting.lock")).map_err(|error| error.to_string())?; // not a game's
    lock.try_lock().map_err(|_| "It is being fetched already.")?;
    std::thread::spawn(|| {
        let _ = std::io::stdin().read_to_end(&mut Vec::new());
        match RUNS.load(Ordering::SeqCst) {
            0 => {}
            group => drop(Command::new("/bin/kill").args(["-TERM", "--", &format!("-{group}")]).status()),
        }
        tell(&json!({"end": "Stopped.", "failed": true}));
        std::process::exit(1);
    });
    let left = missing(&place, suits(make::system("hw.memsize") >> 30));
    let all = left.iter().map(|part| part.size).sum::<u64>().max(1) as f64;
    let mut done = 0.0;
    for part in left {
        let share = part.size as f64 / all;
        fetch(&place, &uv, &part, &|far| tell(&json!({"now": part.what, "far": done + share * far})))?;
        done += share;
        if let Some(file) = part.there.iter().find(|file| !place.join(file).exists()) {
            return Err(format!("What makes {} did not come whole: {file} is missing.", part.what));
        }
    }
    Ok(())
}

fn fetch(place: &Path, uv: &Path, part: &Part, far: &dyn Fn(f64)) -> Result<(), String> {
    far(0.0);
    for file in part.ours {
        let to = place.join(file);
        if !to.exists() {
            let from = ours(file).ok_or_else(|| format!("{file} comes with the app only"))?;
            own::make_folder(to.parent().unwrap_or(place))?;
            super::build::run("cp", &[from.as_os_str(), to.as_os_str()])?;
        }
    }
    let text = |path: &Path| path.display().to_string();
    let Some((name, version, packages)) = part.python else { return Ok(()) };
    let python = place.join("envs").join(name);
    // (only a whole one is marked)
    let whole = python.join("ces-whole");
    let hf = python.join("bin/hf");
    if !whole.exists() && !part.there.iter().filter(|file| file.starts_with(&format!("envs/{name}/"))).all(|file| place.join(file).exists()) || !hf.exists() {
        run(place, Command::new(uv).args(["venv", "-q", "--allow-existing", "--python", version, &text(&python)]), &|| {})?;
        run(place, Command::new(uv).args(["pip", "install", "-q", "--python", &text(&python.join("bin/python"))]).args(packages), &|| {})?;
        own::write(&whole, "")?;
    }
    let goes: Vec<PathBuf> = part.files.iter().map(|(of, _, _, to)| if to.is_empty() { place.join("hf/hub").join(format!("models--{}", of.replace('/', "--"))) } else { place.join(to) }).collect();
    for (of, at, which, to) in part.files {
        let mut get = Command::new(&hf);
        get.args(["download", of, "--revision", at]);
        if !to.is_empty() {
            get.arg("--local-dir").arg(place.join(to));
        }
        for one in which.split(' ').filter(|one| !one.is_empty()) {
            get.args(["--include", one]);
        }
        run(place, &mut get, &|| {
            let mut folders: Vec<&PathBuf> = goes.iter().collect();
            folders.sort();
            folders.dedup();
            // (none inside another)
            let top: Vec<&PathBuf> = folders.iter().copied().filter(|folder| !folders.iter().any(|other| *other != *folder && folder.starts_with(other))).collect();
            let got: u64 = top.into_iter().map(|folder| size(folder)).sum();
            far((got as f64 / (part.size as f64 * 1e8)).min(0.99));
        })?;
    }
    Ok(())
}

fn size(folder: &Path) -> u64 {
    std::fs::read_dir(folder).into_iter().flatten().flatten().map(|entry| match entry.metadata() {
        Ok(data) if data.is_dir() => size(&entry.path()),
        Ok(data) if data.is_file() => data.len(),
        _ => 0,
    }).sum()
}

/// `each`: every second while it goes.
fn run(place: &Path, command: &mut Command, each: &dyn Fn()) -> Result<(), String> {
    let log = place.join("getting.log");
    let file = std::fs::File::create(&log).map_err(|error| error.to_string())?; // not a game's
    let name = command_name(command.get_program());
    let going = command.env("HF_HOME", place.join("hf")).env("HF_HUB_DISABLE_TELEMETRY", "1").env("HF_HUB_DISABLE_IMPLICIT_TOKEN", "1").env("HF_HUB_DISABLE_PROGRESS_BARS", "1").env_remove("HF_HUB_OFFLINE")
        .process_group(0).stdin(Stdio::null()).stdout(Stdio::null()).stderr(file).spawn();
    let mut going = going.map_err(|error| format!("{name}: {error}"))?;
    RUNS.store(going.id(), Ordering::SeqCst);
    let ended = loop {
        if let Some(ended) = going.try_wait().map_err(|error| error.to_string())? {
            break ended;
        }
        std::thread::sleep(Duration::from_secs(1));
        each();
    };
    RUNS.store(0, Ordering::SeqCst);
    if ended.success() {
        return Ok(());
    }
    let told = own::read_text(&log).unwrap_or_default();
    Err(format!("{name} went wrong: {}", told.lines().rfind(|line| !line.trim().is_empty()).unwrap_or("")))
}

fn command_name(program: &std::ffi::OsStr) -> String {
    Path::new(program).file_name().unwrap_or_default().to_string_lossy().into_owned()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_mac_gets_what_it_has_memory_for() {
        assert!(suits(8).is_empty());
        let small: u64 = suits(16).iter().map(|part| part.size).sum();
        let big: u64 = suits(64).iter().map(|part| part.size).sum();
        assert!(small < big);
        assert_eq!(suits(16).iter().map(|part| part.what).collect::<Vec<_>>(), suits(64).iter().map(|part| part.what).collect::<Vec<_>>());
    }

    #[test]
    fn only_what_is_not_there_is_missing() {
        let bench = own::Bench::new().unwrap();
        let place = bench.path("makers");
        assert_eq!(missing(&place, suits(64)).len(), 3);
        for file in SOUNDS.there {
            own::write(&place.join(file), "").unwrap();
        }
        assert_eq!(missing(&place, suits(64)).iter().map(|part| part.what).collect::<Vec<_>>(), ["pictures", "models"]);
    }

    #[test]
    fn media_and_world_files_are_independent() {
        let bench = own::Bench::new().unwrap();
        let place = bench.path("makers");
        let check = || inventory(&place, 16, 100);
        for part in suits(16) {
            for file in part.there {
                own::write(&place.join(file), "fixture").unwrap();
            }
        }
        let media = check();
        assert_eq!(media["media_ready"], true);
        assert_eq!(media["ready"], false);
        assert_eq!(media["missing"], json!([]));
        assert_eq!(media["gb"], 0);
        assert_eq!(media["world_missing"], json!([]));
        assert_eq!(check()["native_world_ready"], true);
        assert_eq!(check()["world_ready"], true);
        let weights = crate::tools::landmark::MODEL;
        own::write(&place.join(weights), "incomplete").unwrap();
        assert!(check()["world_model_missing"].as_array().unwrap().contains(&json!(weights)));
        assert_eq!(check()["ready"], false);
    }
}
