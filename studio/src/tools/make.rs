//! Models, pictures, sounds and whole worlds made from words by AI programs on this Mac. They are not part of the engine and are big: each is
//! used if it is there (the studio's app fetches those that suit the Mac, `local.rs`; COMMAND_MAKERS overrides COMMAND_STUDIO_HOME).
use super::own::{self, Bench};
use super::stood::stood;
use serde_json::{json, Value};
use std::io::Write;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

const SOUND: &str = include_str!("make_sound.py");

pub struct Asked<'a> {
    pub project: &'a Path,
    pub words: &'a str,
    pub name: &'a str,
    pub seed: u64,
}

/// Where they are, and the lock that lets one studio at a time use them: two at once have filled a Mac's memory and brought it down.
struct Makers(PathBuf, #[allow(dead_code)] std::fs::File); // not a game's

/// A number the system knows.
pub fn system(name: &str) -> u64 {
    Command::new("sysctl").args(["-n", name]).output().ok().and_then(|out| String::from_utf8_lossy(&out.stdout).trim().parse().ok()).unwrap_or(0)
}

pub fn place() -> PathBuf {
    makers_home(|key| std::env::var_os(key))
}

fn makers_home(get: impl Fn(&str) -> Option<std::ffi::OsString>) -> PathBuf {
    for key in ["COMMAND_MAKERS", "COMMAND_STUDIO_HOME"] {
        if let Some(path) = get(key).filter(|value| !value.is_empty()) {
            return path.into();
        }
    }
    if cfg!(windows) {
        return PathBuf::from(get("LOCALAPPDATA").unwrap_or_default()).join("CommandAssetStudio");
    }
    PathBuf::from(get("HOME").unwrap_or_default()).join("Library/Application Support/CommandAssetStudio")
}

/// Room for one that takes up to 18 GB (8 on a Mac of 16, which has smaller ones), and no other running.
fn room() -> bool {
    let all = system("hw.memsize");
    let free = all / 100 * system("kern.memorystatus_level");
    let other = Command::new("pgrep").args(["-x", "hy3d"]).output().is_ok_and(|out| out.status.success());
    !other && free >= (all / 2).min(24 << 30)
}

impl Makers {
    /// Waits its turn.
    fn find() -> Result<Makers, String> {
        Makers::when(room)
    }

    /// When `good` too.
    fn when(good: fn() -> bool) -> Result<Makers, String> {
        let place = place();
        if !place.is_dir() {
            return Err(format!("no AI that makes things is on this Mac: Get local AI, in Command Engine Studio's window, fetches it ({} is not there). Make it in code instead", place.display()));
        }
        let lock = std::fs::File::create(place.join("making.lock")).map_err(|error| error.to_string())?; // not a game's
        let end = std::time::Instant::now() + std::time::Duration::from_secs(1200);
        let mut turn = false;
        loop {
            turn = turn || lock.try_lock().is_ok();
            if turn && good() {
                return Ok(Makers(place, lock));
            }
            if std::time::Instant::now() > end {
                return Err("this Mac has been too busy for 20 minutes: another is making a model, or little memory is free. Try later".into());
            }
            std::thread::sleep(std::time::Duration::from_secs(2));
        }
    }

    /// A file of one of them.
    fn part(&self, place: &str, what: &str) -> Result<PathBuf, String> {
        let path = self.0.join(place);
        if path.exists() { Ok(path) } else { Err(format!("what makes {what} is not on this Mac: {} is missing", path.display())) }
    }

    fn run(&self, what: &str, program: &Path, args: &[&str]) -> Result<(), String> {
        self.ask(what, program, args, "").map(|_| ())
    }

    /// `told` goes in, what it answers comes out.
    fn ask(&self, what: &str, program: &Path, args: &[&str], told: &str) -> Result<String, String> {
        eprintln!("{what}...");
        let mut command = Command::new("nice");
        command.arg(program).args(args).env("HF_HOME", self.0.join("hf")).env("HF_HUB_OFFLINE", "1");
        let failed = |error: std::io::Error| format!("{what}: {error}");
        let mut going = command.stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::piped()).spawn().map_err(failed)?;
        if let Some(mut way) = going.stdin.take() {
            // (one that does not listen has closed it, and says why itself)
            let _ = way.write_all(told.as_bytes());
        }
        let out = going.wait_with_output().map_err(failed)?;
        if out.status.success() {
            return Ok(String::from_utf8_lossy(&out.stdout).into_owned());
        }
        let told = [out.stdout, out.stderr].concat();
        let told = String::from_utf8_lossy(&told);
        let lines: Vec<&str> = told.split(['\n', '\r']).filter(|line| !line.trim().is_empty()).collect();
        Err(format!("{what} went wrong:\n{}", lines[lines.len().saturating_sub(6)..].join("\n")))
    }
}

fn text(path: &Path) -> String {
    path.to_string_lossy().into_owned()
}

fn paint(makers: &Makers, asked: &Asked, words: &str, side: &str, to: &Path) -> Result<(), String> {
    let program = makers.part("envs/mflux/bin/mflux-generate-z-image-turbo", "pictures")?;
    let model = makers.part("models/z-image-turbo-8bit", "pictures").or_else(|_| makers.part("models/z-image-turbo-4bit", "pictures"))?;
    makers.run("painting a picture", &program, &["--model", &text(&model), "--prompt", words, "--seed", &asked.seed.to_string(), "--steps", "8",
        "--width", side, "--height", side, "--output", &text(to)])
}

/// Its background gone.
fn cut_out(makers: &Makers, from: &Path, to: &Path) -> Result<(), String> {
    let program = makers.part("envs/apple/bin/command-apple-ai", "cut-out pictures")?;
    makers.run("cutting it out", &program, &["cutout", "--in", &text(from), "--out", &text(to)])
}

pub fn picture(asked: &Asked, clear: bool) -> Result<String, String> {
    let makers = Makers::find()?;
    let file = format!("pictures/{}.png", asked.name);
    let bench = Bench::new()?;
    let (whole, cut) = (bench.path("whole.png"), bench.path("cut.png"));
    if clear {
        paint(&makers, asked, &format!("{}, alone, all of it in view, plain white background", asked.words), "1024", &whole)?;
        cut_out(&makers, &whole, &cut)?;
    } else {
        paint(&makers, asked, asked.words, "1024", &whole)?;
    }
    own::copy(if clear { &cut } else { &whole }, &asked.project.join(&file))?;
    Ok(file)
}

pub fn native_model(asked: &Asked, from: Option<&Path>, size: f64, faces: u64, generator: &str, resolution: u64) -> Result<String, String> {
    let source = from.ok_or("native image-to-3D needs a cut-out PNG in picture")?;
    let (weights, steps) = match generator {
        "hunyuan-mini" => ("envs/hunyuan/weights/shape-small/model.fp16.safetensors", "20"),
        "hunyuan-turbo" => ("native/shape-large/model.fp16.safetensors", "8"),
        "trellis2" => ("native/trellis2", "12"),
        "pixal3d" => ("native/pixal3d", "12"),
        _ => return Err(format!("unknown native 3D generator {generator:?}")),
    };
    let min_gib = if resolution == 1024 { 48 } else if generator.starts_with("hunyuan") { 16 } else { 32 };
    if system("hw.memsize") < (min_gib << 30) {
        return Err(format!("this native profile needs a Mac with at least {min_gib} GiB of memory"));
    }
    let makers = Makers::find()?;
    let worker = makers.part("native/command-shape", "native image-to-3D")?;
    let weights = makers.part(weights, generator)?;
    let paint = if generator.starts_with("hunyuan-") {
        text(&makers.part("envs/hunyuan/weights/paint/hunyuan3d-paint-v2-0", "Hunyuan Paint")?)
    } else { String::new() };
    let grid = if generator.starts_with("hunyuan-") { 96 } else { resolution };
    let bench = Bench::new()?;
    let (input, output) = (bench.path("image.png"),bench.path("model.bin"));
    own::copy(source, &input)?;
    makers.run(generator, &worker, &[&text(&weights), &text(&input), &text(&output),
        &asked.seed.to_string(), steps, &grid.to_string(), &faces.to_string(), generator, &paint])?;
    use std::io::Read;
    let mut bytes=Vec::new();
    let limit=112 << 20;
    own::file(&output).and_then(|file| file.take(limit+1).read_to_end(&mut bytes)).map_err(|e| e.to_string())?;
    if bytes.len() as u64 > limit { return Err("oversized native model".into()); }
    let made = super::inference::asset(&bytes, size, generator, asked.seed, grid)?;
    let file = format!("models/{}.glb",asked.name);
    own::write(&asked.project.join(&file),made)?;
    Ok(file)
}

/// `size`: its longest side in metres. `faces`: about how many triangles.
pub fn model(asked: &Asked, from: Option<&Path>, size: f64, faces: u64) -> Result<String, String> {
    let makers = Makers::find()?;
    // all there before minutes are spent
    let program = makers.part("envs/hunyuan/bin/hy3d", "models")?;
    let shapes = makers.part("envs/hunyuan/weights/shape-small", "models")?;
    let paints = makers.part("envs/hunyuan/weights/paint", "a model's colours")?;
    let bench = Bench::new()?;
    let (drawn, cut, painted) = (bench.path("drawn.png"), bench.path("cut.png"), bench.path("painted.glb"));
    match from {
        Some(from) => own::copy(from, &drawn)?,
        None => {
            paint(&makers, asked, &format!("{}, one thing alone, all of it in view, from the front and a little to one side and above, plain white background, \
                soft even light, no shadow on the ground", asked.words), "768", &drawn)?;
        }
    }
    cut_out(&makers, &drawn, &cut)?;
    let job = json!({ "image": text(&cut), "out": text(&painted), "seed": asked.seed, "faces": faces, "steps": 15, "paint_steps": 10 });
    let told = makers.ask("making it", &program, &["serve", "--shape-weights", &text(&shapes), "--paint-weights", &text(&paints)], &format!("{job}\n"))?;
    let told: Value = told.lines().rev().find_map(|line| serde_json::from_str(line).ok()).unwrap_or_default();
    if told["out"].is_null() {
        return Err(format!("it could not be made: {}", told["error"].as_str().unwrap_or("what makes models is too old: run install-ai-lanes.sh again")));
    }
    let made = own::read(&painted).map_err(|error| error.to_string()).and_then(|made| stood(&made, size))?;
    let file = format!("models/{}.glb", asked.name);
    own::write(&asked.project.join(&file), made)?;
    Ok(file)
}

/// And how many seconds it lasts.
pub fn sound(asked: &Asked, seconds: f64) -> Result<(String, f64), String> {
    let makers = Makers::find()?;
    let python = makers.part("envs/audio/bin/python", "sounds")?;
    let bench = Bench::new()?;
    let (script, raw) = (bench.path("sound.py"), bench.path("raw.wav"));
    own::write(&script, SOUND)?;
    let better = makers.0.join("hf/hub/models--stabilityai--stable-audio-open-1.0/snapshots").read_dir().is_ok_and(|found| found.flatten().any(|one| one.path().join("model_index.json").exists()));
    let (model, steps) = if better { ("stable-audio", "60") } else { ("audioldm", "100") };
    // what makes them is made for ten seconds, and may fill only some of many: then another, and the longest of them
    let (mut best, mut long) = (Vec::new(), 0.0);
    for again in 0..4 {
        makers.run("making the sound", &python, &[&text(&script), "--model", model, "--prompt", asked.words, "--seconds", &seconds.to_string(), "--steps", steps,
            "--seed", &(asked.seed + again * 1000).to_string(), "--output", &text(&raw)])?;
        let (made, lasts) = own::read(&raw).map_err(|error| error.to_string()).and_then(|made| trimmed(&made))?;
        if lasts > long {
            (best, long) = (made, lasts);
        }
        if seconds < 5.0 || long > seconds * 0.8 {
            break;
        }
    }
    let file = format!("sounds/{}.wav", asked.name);
    own::write(&asked.project.join(&file), best)?;
    Ok((file, long))
}

/// A world streams through the same builder with or without custom landmarks.
pub fn world(asked: &Asked, options: super::world::Options) -> Result<(String, Vec<String>, Value), String> {
    let folder = asked.project.join("worlds");
    let turn = own::lock(&folder.join(format!(".{}.lock", asked.name)))?;
    turn.try_lock().map_err(|_| format!("{} is being made already", asked.name))?;
    let home = place();
    let _maker = if options.models > 0 {
        let need = super::landmark::missing(&home);
        if !need.is_empty() {
            return Err(format!("Missing {}. Install llama.cpp and run ces local get world or use models=0", need.join(" and ")));
        }
        Some(Makers::when(|| true)?)
    } else {
        None
    };
    super::world::generate(asked, &home, options, |_| Ok(()))
}

fn word(data: &[u8], at: usize) -> Option<usize> {
    Some(u32::from_le_bytes(data.get(at..at + 4)?.try_into().ok()?) as usize)
}

/// A 16-bit .wav without the quiet at its ends, as loud as it goes, and how many seconds that is.
fn trimmed(wav: &[u8]) -> Result<(Vec<u8>, f64), String> {
    let bad = || "the sound made is not a .wav that can be read".to_string();
    let mut at = 12;
    let (mut ways, mut rate) = (1, 0);
    while let Some(long) = word(wav, at + 4) {
        let body = at + 8;
        if wav[at..].starts_with(b"fmt ") {
            ways = usize::from(*wav.get(body + 2).ok_or_else(bad)?).max(1);
            rate = word(wav, body + 4).ok_or_else(bad)?;
        }
        if wav[at..].starts_with(b"data") {
            let data = &wav[body..wav.len().min(body + long)];
            let all: Vec<f32> = data.chunks_exact(2).map(|two| f32::from(i16::from_le_bytes([two[0], two[1]]))).collect();
            let frames: Vec<&[f32]> = all.chunks_exact(ways).collect();
            let peak = all.iter().fold(0f32, |most, x| most.max(x.abs()));
            let loud = |frame: &&[f32]| frame.iter().any(|x| x.abs() > peak * 0.02);
            let (Some(first), Some(last)) = (frames.iter().position(loud), frames.iter().rposition(loud)) else { return Err("the sound made is silent".into()) };
            let fade = (rate / 100).max(1);
            let last = (last + fade).min(frames.len() - 1);
            let mut out = wav[..body].to_vec();
            for (i, frame) in frames[first..=last].iter().enumerate() {
                let near = ((last - first - i) as f32 / fade as f32).min(1.0);
                for x in *frame {
                    out.extend_from_slice(&((x * near * 30000.0 / peak) as i16).to_le_bytes());
                }
            }
            let data = (out.len() - body) as u32;
            out[body - 4..body].copy_from_slice(&data.to_le_bytes());
            let whole = (out.len() - 8) as u32;
            out[4..8].copy_from_slice(&whole.to_le_bytes());
            return Ok((out, (last + 1 - first) as f64 / rate.max(1) as f64));
        }
        at = body + long.next_multiple_of(2);
    }
    Err(bad())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn native_world_needs_no_maker_process() {
        let game = Bench::new().unwrap();
        let made = world(&Asked { project: &game.path(""), name: "bay", words: "jungle island", seed: 7 }, Default::default()).unwrap();
        assert_eq!(made.0, "worlds/bay");
        assert!(game.path("worlds/bay/world.json").is_file());
    }

    #[test]
    fn makers_follow_the_app_home_order() {
        let home = |makers: &str, studio: &str| makers_home(|key| Some(match key {
            "COMMAND_MAKERS" => makers, "COMMAND_STUDIO_HOME" => studio, "HOME" => "/user", _ => unreachable!(),
        }.into()));
        assert_eq!(home("/override", "/studio"), Path::new("/override"));
        assert_eq!(home("", "/studio"), Path::new("/studio"));
        assert_eq!(home("", ""), Path::new("/user/Library/Application Support/CommandAssetStudio"));
    }

    #[test]
    fn a_made_sound_has_no_quiet_at_its_ends() {
        let mut wav = b"RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\xe8\x03\0\0\xd0\x07\0\0\x02\0\x10\0data".to_vec();
        let points: Vec<i16> = (0..1000).map(|i| if (300..500).contains(&i) { 1000 } else { 1 }).collect();
        wav.extend((points.len() as u32 * 2).to_le_bytes());
        wav.extend(points.iter().flat_map(|x| x.to_le_bytes()));
        let (made, long) = trimmed(&wav).unwrap();
        assert!((0.2..=0.211).contains(&long));
        let points: Vec<i16> = made[44..].chunks(2).map(|two| i16::from_le_bytes([two[0], two[1]])).collect();
        assert!((200..=211).contains(&points.len()) && points[0] == 30000, "{}", points.len());
        assert_eq!(word(&made, 40), Some(points.len() * 2));
        assert!(trimmed(b"no").is_err());
    }

    /// What makes pictures leaves one that is there, and writes beside it: so a second, of other words, came out as the first.
    #[cfg(unix)]
    #[test]
    fn a_picture_made_again_is_of_the_new_words() {
        use std::os::unix::fs::PermissionsExt;
        let all = std::env::temp_dir().join(format!("ces-make-{}", std::process::id()));
        std::fs::create_dir_all(all.join("envs/mflux/bin")).unwrap();
        std::fs::create_dir_all(all.join("models/z-image-turbo-8bit")).unwrap();
        let program = all.join("envs/mflux/bin/mflux-generate-z-image-turbo");
        std::fs::write(&program, "#!/bin/sh\nOUT=${14}; [ -e \"$OUT\" ] && OUT=$OUT.1; echo \"$4\" > \"$OUT\"\n").unwrap();
        std::fs::set_permissions(&program, std::fs::Permissions::from_mode(0o755)).unwrap();
        let makers = Makers(all.clone(), std::fs::File::create(all.join("making.lock")).unwrap());
        for words in ["a flag", "a chequered pennant"] {
            let asked = Asked { project: &all, words, name: "flag", seed: 1 };
            let bench = Bench::new().unwrap();
            let to = bench.path("drawn.png");
            paint(&makers, &asked, words, "64", &to).unwrap();
            assert_eq!(std::fs::read_to_string(&to).unwrap().trim(), words);
        }
        std::fs::remove_dir_all(&all).unwrap();
    }
}
