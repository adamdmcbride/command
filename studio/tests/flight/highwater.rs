// Local Mac preview. This runs outside the game. Only the launcher can start the encoder.
use sha2::{Digest, Sha256};
use std::{env, fs, io, path::Path, process::Command};

fn complete_flight(line: &str) -> bool {
    let field = |key: &str| line.split_whitespace().find_map(|s| s.strip_prefix(key));
    let count = |key| field(key).and_then(|v| v.parse::<u32>().ok());
    line.starts_with("FLIGHT frames=")
        && count("frames=").is_some_and(|n| n > 1 && count("drawn=") == Some(n))
        && field("measured_ms=")
            .and_then(|v| v.parse::<f64>().ok())
            .is_some_and(|ms| ms.is_finite() && ms >= 16_000.)
}

#[test]
fn require_full_draw_window() {
    assert!(complete_flight(
        "FLIGHT frames=43 drawn=43 measured_ms=16253.3"
    ));
    for partial in [
        "FLIGHT frames=1 drawn=1 fps=2.8",
        "FLIGHT frames=1 drawn=1 measured_ms=17000",
        "FLIGHT frames=37 drawn=36 measured_ms=16000",
        "FLIGHT frames=32 drawn=32 measured_ms=15999",
        "FLIGHT frames=32 drawn=32 measured_ms=inf",
    ] {
        assert!(!complete_flight(partial));
    }
}

fn verify(folder: &Path) -> io::Result<()> {
    let mut scene = None;
    for i in 0..960 {
        let name = format!("highwater-{i:04}.ppm");
        let record = fs::read_to_string(folder.join(format!("{name}.ok")))?;
        let (fields, hash) = record
            .rsplit_once(' ')
            .ok_or_else(|| io::Error::other("missing frame hash"))?;
        let parts: Vec<_> = fields.splitn(4, ' ').collect();
        let image = fs::read(folder.join(&name))?;
        if parts.len() != 4
            || parts[0] != "highwater-2"
            || parts[1] != i.to_string()
            || !matches!(parts[2], "2" | "4")
            || scene.get_or_insert_with(|| parts[3].to_string()) != parts[3]
            || image.len() != 6220817
            || !image.starts_with(b"P6\n1920 1080\n255\n")
            || format!("{:x}", Sha256::digest(&image)) != hash
        {
            return Err(io::Error::other(format!("frame {i} changed or incomplete")));
        }
    }
    println!("Verified 960 full HD frames from one scene");
    Ok(())
}
fn encode(folder: &Path, movie: &Path) -> io::Result<()> {
    verify(folder)?;
    let status = Command::new("ffmpeg")
        .args(["-nostdin", "-n", "-v", "error", "-framerate", "60", "-i"])
        .arg(folder.join("highwater-%04d.ppm"))
        .arg("-i")
        .arg(folder.join("highwater.wav"))
        .args([
            "-frames:v",
            "960",
            "-t",
            "16",
            "-vf",
            "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
            "-c:v",
            "libx264",
            "-threads",
            "6",
            "-crf",
            "16",
            "-preset",
            "fast",
            "-colorspace",
            "bt709",
            "-color_trc",
            "bt709",
            "-color_primaries",
            "bt709",
            "-c:a",
            "aac",
            "-b:a",
            "256k",
            "-movflags",
            "+faststart",
        ])
        .arg(movie)
        .status()?;
    if !status.success() {
        return Err(io::Error::other("encoder failed"));
    }
    let check = Command::new("ffprobe")
        .args([
            "-v",
            "error",
            "-count_frames",
            "-select_streams",
            "v:0",
            "-show_entries",
            "stream=nb_read_frames,width,height,avg_frame_rate",
            "-of",
            "csv=p=0",
        ])
        .arg(movie)
        .output()?;
    if !check.status.success()
        || String::from_utf8_lossy(&check.stdout).trim() != "1920,1080,60/1,960"
    {
        return Err(io::Error::other(
            "unexpected movie dimensions, rate or length",
        ));
    }
    let sound = Command::new("ffprobe")
        .args([
            "-v",
            "error",
            "-select_streams",
            "a:0",
            "-show_entries",
            "stream=sample_rate,channels,duration",
            "-of",
            "csv=p=0",
        ])
        .arg(movie)
        .output()?;
    if !sound.status.success()
        || String::from_utf8_lossy(&sound.stdout).trim() != "48000,2,16.000000"
    {
        return Err(io::Error::other("expected 16 s of stereo audio at 48 kHz"));
    }
    println!("Saved {}", movie.display());
    Ok(())
}

fn main() -> io::Result<()> {
    let binary = env::current_exe()?;
    let root = binary.parent().unwrap();
    let home = root.join("home");
    fs::create_dir_all(&home)?;
    let frames = home.join("Library/Application Support/Godot/app_userdata/Highwater");
    let args: Vec<_> = env::args().skip(1).collect();
    let mode = args.first().map(String::as_str).unwrap_or("play");
    let movie = (0u32..)
        .map(|i| {
            if i == 0 {
                root.join("Highwater.mp4")
            } else {
                root.join(format!("Highwater-{i}.mp4"))
            }
        })
        .find(|p| !p.exists())
        .unwrap();
    if mode == "encode" {
        return encode(&frames, &movie);
    }
    let selector = Path::new(&env::var_os("HOME").ok_or_else(|| io::Error::other("HOME not set"))?)
        .join("Developer/Command/scripts/godot-bin.sh");
    let result = Command::new(selector).output()?;
    if !result.status.success() {
        return Err(io::Error::other(
            String::from_utf8_lossy(&result.stderr).into_owned(),
        ));
    }
    let mut player = Command::new(String::from_utf8_lossy(&result.stdout).trim());
    player
        .env("HOME", &home)
        .env("CFFIXED_USER_HOME", &home)
        .env_remove("COMMAND_ENGINE")
        .arg("--path")
        .arg(root.join("game"))
        .args(["--rendering-method", "one", "--rendering-driver", "vulkan"]);
    match mode {
        "play" => {}
        "check" => {
            player.args(["--headless", "--quit-after", "20", "res://check.tscn"]);
        }
        "bench" | "pace" => {
            player.args([
                "--disable-vsync",
                "--max-fps",
                if mode == "pace" { "60" } else { "240" },
                "--",
                "--flight-bench",
            ]);
        }
        "stills" => {
            player.args(["--fixed-fps", "60", "--", "--flight-stills"]);
        }
        "film" => {
            player.args(["--fixed-fps", "240", "--", "--flight-film"]);
        }
        _ => {
            return Err(io::Error::other(
                "use play, check, bench, pace, stills, film or encode",
            ))
        }
    }
    if mode == "check" {
        let run = player.output()?;
        let log = String::from_utf8_lossy(&run.stdout);
        print!("{log}");
        eprint!("{}", String::from_utf8_lossy(&run.stderr));
        if !run.status.success()
            || !log
                .lines()
                .any(|line| line.trim() == "FLIGHT checks failed=0")
        {
            return Err(io::Error::other("missing successful runtime checks"));
        }
        return Ok(());
    }
    if matches!(mode, "bench" | "pace") {
        // An occluded macOS window can stop producing post-draw callbacks.
        let path = root.join(format!("{mode}-{}.log", std::process::id()));
        let log = fs::File::create_new(&path)?;
        let mut child = player.stdout(log).spawn()?;
        let start = std::time::Instant::now();
        let status = loop {
            if let Some(status) = child.try_wait()? {
                break status;
            }
            if start.elapsed().as_secs() >= 45 {
                let _ = child.kill();
                child.wait()?;
                return Err(io::Error::other(
                    "no complete run in 45 seconds, keep the window visible",
                ));
            }
            std::thread::sleep(std::time::Duration::from_millis(100));
        };
        let report = fs::read_to_string(path)?;
        print!("{report}");
        if !status.success() || !report.lines().any(complete_flight) {
            return Err(io::Error::other("missing or incomplete benchmark result"));
        }
        return Ok(());
    }
    if !player.status()?.success() {
        return Err(io::Error::other("Studio failed"));
    }
    if mode == "film" {
        encode(&frames, &movie)?;
    }
    Ok(())
}
