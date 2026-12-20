//! A language model chooses a bounded architectural plan. No generated commands,
//! file names or geometry are accepted from the model.
use super::{make::{self, Asked}, own, stood, world};
use serde_json::json;
use std::path::Path;
use std::process::{Command, Stdio};
use std::time::{Duration, Instant, SystemTime};

pub(super) const MODEL: &str = "models/Qwen3-0.6B-Q8_0.gguf";
#[path = "district.rs"]
mod district;
const KINDS: [&str; 16] = [
    "pagoda",
    "lighthouse",
    "hall",
    "observatory",
    "watchtower",
    "torii",
    "market",
    "well",
    "shrine",
    "pavilion",
    "windmill",
    "cottage",
    "greenhouse",
    "fountain",
    "clocktower",
    "machiya",
];
const COLORS: [&str; 6] = ["red", "jade", "slate", "sand", "snow", "ebony"];

fn runner() -> Option<std::path::PathBuf> {
    super::ask::program("llama-completion")
}

pub(super) fn local(args: &[String]) -> i32 {
    if args.first().is_none_or(|word| word != "get") {
        #[cfg(target_os = "macos")]
        let state = super::local::state();
        #[cfg(not(target_os = "macos"))]
        let state = json!({"suits": [], "media_ready": false, "native_world_ready": true, "world_ready": true,
            "world_missing": [], "world_model_missing": missing(&make::place()), "ready": false});
        let mut state = state;
        state["media_host"] = json!(super::media::host().ok().flatten());
        println!("{state}");
        return 0;
    }
    let result = match args.get(1).map(String::as_str) {
        Some("world") => world_model(),
        #[cfg(target_os = "macos")]
        None => super::local::get(),
        _ => Err("Use ces local get world to install the Qwen3 landmark model".into()),
    };
    println!("{}", json!({"end": result.as_ref().err().map_or("", String::as_str), "failed": result.is_err()}));
    i32::from(result.is_err())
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
    #[cfg(unix)]
    let curl = "/usr/bin/curl";
    #[cfg(windows)]
    let curl = std::path::PathBuf::from(std::env::var_os("SystemRoot").ok_or("Missing SystemRoot")?).join("System32/curl.exe");
    let mut download = Command::new(curl);
    #[cfg(unix)]
    download.env_clear();
    let status = download
        .args(["-q", "--proto", "=https", "--proto-redir", "=https", "--max-filesize", "639446688", "--fail", "--silent", "--show-error", "--location", "--max-time", "600", "--output"])
        .arg(&file).arg(SOURCE).status().map_err(|e| e.to_string())?;
    if !status.success() {
        return Err(format!("Qwen3 download failed ({status})"));
    }
    check(&file)?;
    own::copy(&file, &dest)
}

pub(super) fn missing(home: &Path) -> Vec<&'static str> {
    let mut need = Vec::new();
    if runner().is_none() {
        need.push("llama.cpp (llama-completion)");
    }
    if !home.join(MODEL).metadata().is_ok_and(|m| m.is_file() && m.len() == 639446688) {
        need.push(MODEL);
    }
    need
}

#[derive(Debug, PartialEq)]
pub(super) struct Design {
    pub kind: &'static str,
    stories: u8,
    wall: &'static str,
    roof: &'static str,
    bays: u8,
}

fn parse(text: &str, count: usize) -> Result<Vec<Design>, String> {
    let text = text.trim();
    let text = text.strip_suffix("[end of text]").unwrap_or(text).trim();
    fn row(line: &str) -> Option<Design> {
        let words: Vec<_> = line.split_ascii_whitespace().collect();
        let [kind, height, wall, roof, bays] = words.as_slice() else {
            return None;
        };
        let number = |s: &str| s.parse::<u8>().ok().filter(|n| (1..=5).contains(n));
        let color = |s: &str| COLORS.into_iter().find(|c| *c == s);
        Some(Design {
            kind: KINDS.into_iter().find(|k| k == kind)?,
            stories: number(height)?,
            wall: color(wall)?,
            roof: color(roof)?,
            bays: number(bays).filter(|b| *b >= 3)?,
        })
    }
    text.lines()
        .map(row)
        .collect::<Option<Vec<_>>>()
        .filter(|v| v.len() == count)
        .ok_or_else(|| "incomplete local landmark design, kept the previous world".into())
}

pub(super) fn japanese(lower: &str) -> bool {
    lower
        .split(|c: char| !c.is_alphabetic())
        .any(|s| matches!(s, "japan" | "japanese" | "shinto" | "torii" | "kyoto"))
}

fn winter(lower: &str) -> bool {
    lower
        .split(|c: char| !c.is_alphabetic())
        .any(|s| matches!(s, "snow" | "snowy" | "winter" | "arctic" | "frozen"))
}

fn grammar(words: &str, count: usize) -> String {
    let lower = words.to_lowercase();
    let tokens: Vec<_> = lower
        .split(|c: char| !c.is_alphanumeric())
        .filter(|s| !s.is_empty())
        .collect();
    let choice = |options: &[&str]| options.iter().map(|s| format!("{s:?}")).collect::<Vec<_>>().join(" | ");
    let mut requested = Vec::new();
    for (i, token) in tokens.iter().enumerate() {
        let next = tokens.get(i + 1).copied();
        let kind = match *token {
            "stall" | "stalls" if i > 0 && tokens[i - 1] == "market" => continue,
            "bazaar" | "stall" | "stalls" => "market",
            "cabin" | "cottages" | "chalet" => "cottage",
            "gazebo" => "pavilion",
            "clock" if next == Some("tower") => "clocktower",
            "wind" if next == Some("mill") => "windmill",
            "well" if matches!(next, Some("lit" | "known" | "kept")) => continue,
            k if KINDS.contains(&k) => k,
            _ => continue,
        };
        requested.push(kind);
    }
    let choices: &[&str] = if japanese(&lower) {
        &["pagoda", "shrine", "torii", "market", "pavilion", "well", "machiya"]
    } else if winter(&lower) {
        &["cottage", "clocktower", "windmill", "market", "well", "hall"]
    } else {
        &KINDS
    };
    let mut names = requested.iter().map(|s| format!("{s:?}"));
    let kinds = names.next().unwrap_or_else(|| "kind".into());
    let levels = tokens
        .windows(2)
        .find_map(|pair| {
            if !matches!(
                pair[1],
                "story" | "stories" | "storey" | "storeys" | "tier" | "tiers" | "tiered"
            ) {
                return None;
            }
            let digit = ["one", "two", "three", "four", "five"]
                .iter()
                .position(|s| *s == pair[0])
                .map(|i| i + 1)
                .or_else(|| pair[0].parse::<usize>().ok().filter(|n| (1..=5).contains(n)))?;
            Some(format!("\"{digit}\""))
        })
        .unwrap_or_else(|| "[1-5]".into());
    let more: String = (1..count)
        .map(|_| {
            let kind = names.next().unwrap_or_else(|| "kind".into());
            format!(" \"\\n\" {kind} \" \" [1-5] finish")
        })
        .collect();
    format!("root ::= {kinds} \" \" {levels} finish{more}\nkind ::= {}\nfinish ::= \" \" color \" \" color \" \" [3-5]\ncolor ::= {}\n",choice(choices),choice(&COLORS))
}

pub(super) fn verify(path: &Path) -> Result<(), String> {
    use sha2::{Digest, Sha256};
    let mut file = super::own::file(path).map_err(|e| e.to_string())?;
    let mut digest = Sha256::new();
    std::io::copy(&mut file, &mut digest).map_err(|e| e.to_string())?;
    if format!("{:x}", digest.finalize()) != "9465e63a22add5354d9bb4b99e90117043c7124007664907259bd16d043bb031" {
        return Err(format!(
            "Incorrect Qwen3 checksum. Move {} aside and run ces local get world",
            path.display()
        ));
    }
    Ok(())
}

fn seed(value: u64) -> u32 {
    // The llama.cpp CLI reserves UINT32_MAX for a random seed.
    ((value ^ (value >> 32)) as u32) & 0x7fff_ffff
}

pub(super) fn infer(home: &Path, asked: &Asked, count: usize, revision: &std::fs::File) -> Result<Vec<Design>, String> {
    verify(&home.join(MODEL))?;
    let words: String = asked
        .words
        .chars()
        .filter(|c| !matches!(c, '<' | '>' | '\0'))
        .take(384)
        .collect();
    let prompt=format!("<|im_start|>system\nDesign {count} distinct landmarks for a miniature world. For each, write one line: kind, stories, wall color, roof color, bays. Match requested colors. Use contrasting walls and roofs.<|im_end|>\n<|im_start|>user\n{words} /no_think<|im_end|>\n<|im_start|>assistant\n<think>\n\n</think>\n\n");
    let mut command = Command::new(runner().ok_or("install llama.cpp")?);
    command.env_clear();
    #[cfg(windows)]
    if let Some(root) = std::env::var_os("SystemRoot") {
        command.env("SystemRoot", root);
    }
    let mut child = command
        .env("HOME", home)
        .args([
            "--offline",
            "--no-conversation",
            "--no-display-prompt",
            "--simple-io",
            // With stderr on NUL, Windows llama.cpp can auto-enable ANSI codes
            // even on a redirected stdout. Only accept unformatted designs.
            "--color", "off",
            "--no-warmup",
            "--no-perf",
            "--temp",
            "0",
            "-ngl",
            "0",
            "-t",
            "1",
            "-c",
            "3072",
            "-n",
            &(count * 20 + 8).to_string(),
            "--seed",
            &seed(asked.seed).to_string(),
            "--grammar",
            &grammar(&words, count),
            "-p",
            &prompt,
            "-m",
        ])
        .arg(home.join(MODEL))
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|e| format!("llama.cpp: {e}"))?;
    // A full plan is under 1 KiB. Keep the existing terrain visible while
    // waiting, without rewriting the manifest or extending an abandoned preview.
    let start = Instant::now();
    let mut refresh = Duration::from_secs(8);
    while let Ok(None) = child.try_wait() {
        if start.elapsed() > refresh {
            if start.elapsed() > Duration::from_secs(180) || revision.set_modified(SystemTime::now()).is_err() {
                let _ = child.kill();
                let _ = child.wait();
                return Err("landmark preview expired, kept the previous world".into());
            }
            refresh += Duration::from_secs(8);
        }
        std::thread::sleep(Duration::from_millis(50));
    }
    let result = child.wait_with_output().map_err(|e| e.to_string())?;
    if !result.status.success() {
        return Err(format!("llama.cpp failed ({}), check the local Qwen3 model", result.status));
    }
    let mut designs = parse(&String::from_utf8_lossy(&result.stdout), count)?;
    let lower = words.to_lowercase();
    for d in &mut designs {
        if winter(&lower) {
            d.roof = "snow";
        } else if d.wall == d.roof && !lower.contains("roof") {
            // Separate timber and tiles when inference repeats a single pigment.
            d.roof = match (d.kind, d.wall) {
                (_, "slate") => "jade",
                ("market", "red") => "jade",
                ("market", _) => "red",
                ("pagoda" | "pavilion", "red") => "jade",
                _ => "slate",
            };
        }
    }
    Ok(designs)
}

type Point = [f32; 3];
#[derive(Default)]
struct Mesh {
    points: Vec<u8>,
    normals: Vec<u8>,
    uv: Vec<u8>,
    indices: Vec<u8>,
    low: Point,
    high: Point,
}

impl Mesh {
    fn face(&mut self, quad: [Point; 4], paint: usize) {
        let [a, b, _, d] = quad;
        let u: Point = std::array::from_fn(|i| b[i] - a[i]);
        let v: Point = std::array::from_fn(|i| d[i] - a[i]);
        let n = [
            u[1] * v[2] - u[2] * v[1],
            u[2] * v[0] - u[0] * v[2],
            u[0] * v[1] - u[1] * v[0],
        ];
        let length = n.iter().map(|x| x * x).sum::<f32>().sqrt();
        let first = (self.points.len() / 12) as u32;
        for (p, [s, t]) in quad.into_iter().zip([[0.06, 0.94], [0.94, 0.94], [0.94, 0.06], [0.06, 0.06]]) {
            self.low = std::array::from_fn(|i| self.low[i].min(p[i]));
            self.high = std::array::from_fn(|i| self.high[i].max(p[i]));
            self.points.extend(p.into_iter().flat_map(f32::to_le_bytes));
            self.normals.extend(n.into_iter().flat_map(|x| (x / length).to_le_bytes()));
            self.uv.extend(
                [((paint % 4) as f32 + s) / 4., ((paint / 4) as f32 + t) / 4.]
                    .into_iter()
                    .flat_map(f32::to_le_bytes),
            );
        }
        self.indices
            .extend([0, 1, 2, 0, 2, 3].into_iter().flat_map(|i| (first + i).to_le_bytes()));
    }

    fn block(&mut self, [x, y, z]: Point, [w, h, d]: Point, paint: usize) {
        let (w, d) = (w / 2., d / 2.);
        let p = [[x - w, y, z + d], [x + w, y, z + d], [x + w, y, z - d], [x - w, y, z - d]];
        let q = p.map(|[x, y, z]| [x, y + h, z]);
        self.face(q, paint);
        self.face([p[3], p[2], p[1], p[0]], paint);
        for i in 0..4 {
            let j = (i + 1) % 4;
            self.face([p[i], p[j], q[j], q[i]], paint)
        }
    }

    // Join horizontal rings from bottom to top. Square corners curl upward on a tiled roof.
    fn band(&mut self, bottom: Point, top: Point, round: bool, paint: usize) {
        let ring = |[radius, y, lift]: Point, i: usize| {
            if round {
                let (s, c) = (std::f32::consts::TAU * (i % 32) as f32 / 32.).sin_cos();
                [s * radius, y, c * radius]
            } else {
                let t = (i % 8) as f32 / 4. - 1.;
                let [x, z] = match (i / 8) % 4 {
                    0 => [t, 1.],
                    1 => [1., -t],
                    2 => [-t, -1.],
                    _ => [-1., t],
                };
                [x * radius, y + lift * t.powi(4), z * radius]
            }
        };
        for i in 0..32 {
            self.face([ring(bottom, i), ring(bottom, i + 1), ring(top, i + 1), ring(top, i)], paint)
        }
    }
}

const WALL: usize = 0;
const ROOF: usize = 1;
const BRASS: usize = 2;
const BEAM: usize = 3;
const STONE: usize = 4;
const GLASS: usize = 5;
const LAMP: usize = 6;
const PLASTER: usize = 7;

// Baseline dressing uses the same geometry without charging the local inference budget.
pub(super) fn regional(asset: &str, japan: bool, snow: bool, size: f64) -> Result<Option<(&'static str, Vec<u8>)>, String> {
    let (kind, wall, roof, stories) = match asset {
        "town/pavilion" | "village/church" if japan => ("shrine", "red", "slate", 2),
        "town/tower" | "village/windmill" if japan => ("pagoda", "red", "jade", 3),
        "town/house" | "village/stonehouse" if japan => ("machiya", "sand", "slate", 1),
        "town/cottage" | "village/cottage" | "village/logcabin" if japan => ("market", "ebony", "red", 1),
        "town/cottage" | "town/house" | "village/cottage" | "village/logcabin" | "village/stonehouse" if snow => {
            ("cottage", if asset.ends_with("cottage") { "red" } else { "sand" }, "snow", 1)
        }
        _ => return Ok(None),
    };
    Design {
        kind,
        wall,
        roof: if snow { "snow" } else { roof },
        stories,
        bays: 4,
    }
    .scaled(Some(size as f32))
    .map(|bytes| Some((kind, bytes)))
}

impl Design {
    pub fn description(&self) -> serde_json::Value {
        json!({"stories":self.stories,"wall":self.wall,"roof":self.roof,"bays":self.bays,"model":"Qwen3-0.6B-Q8_0"})
    }

    fn atlas(&self) -> Result<Vec<u8>, String> {
        let color = |name| match name {
            "red" => [178, 50, 25],
            "jade" => [38, 114, 100],
            "slate" => [65, 83, 106],
            "sand" => [196, 149, 92],
            "snow" => [232, 228, 214],
            _ => [52, 42, 43],
        };

        let mut pixels = Vec::with_capacity(256 * 256 * 3);
        for y in 0..256 {
            for x in 0..256 {
                let mat = y / 64 * 4 + x / 64;
                let rgb = match mat {
                    WALL => color(self.wall),
                    ROOF => color(self.roof),
                    BRASS => [242, 177, 71],
                    BEAM => [65, 36, 26],
                    STONE => [129, 125, 123],
                    GLASS => [244, 193, 110],
                    LAMP => [247, 79, 19],
                    PLASTER => [245, 229, 201],
                    8 => [91, 149, 63],
                    9 => [57, 172, 194],
                    10 => [194, 41, 27],
                    11 => [119, 188, 181],
                    _ => [0i32; 3],
                };
                let grain = ((x * 83 + y * 137 + x * y * 7) % 17) as i32 - 8;
                let light = match mat {
                    ROOF => {
                        if y % 14 == 0 {
                            -36
                        } else {
                            [24, 15, 4, -9, -14, -22, 0, 25][x % 8]
                        }
                    }
                    GLASS => {
                        if x % 14 < 2 || y % 21 < 2 {
                            -110
                        } else {
                            15
                        }
                    }
                    STONE if y % 16 == 0 || (x + (y / 16 % 2) * 16) % 32 == 0 => -28,
                    BEAM | WALL => {
                        if x % 12 == 0 {
                            -23
                        } else {
                            (x % 5) as i32 * 3
                        }
                    }
                    _ => 0,
                };
                pixels.extend(rgb.map(|v| (v + grain + light).clamp(0, 255) as u8));
            }
        }
        world::png(256, 3, &pixels)
    }

    fn tower(&self, mesh: &mut Mesh) {
        let round = matches!(self.kind, "observatory" | "lighthouse");
        let pagoda = self.kind == "pagoda";
        let mut r = match self.kind {
            "hall" => 3.4,
            "pagoda" => 2.85,
            "observatory" => 3.1,
            _ => 2.,
        };
        mesh.block([0., 0., 0.], [2. * r + 1.6, 0.45, 2. * r + 1.6], STONE);
        mesh.block([0., 0.45, 0.], [2. * r + 1.2, 0.18, 2. * r + 1.2], BEAM);
        for i in 0..3 {
            let d = i as f32 * 0.26;
            mesh.block([0., 0., -r - 0.85 - d], [2.3, 0.6 - d * 0.65, 0.42], STONE);
        }
        let mut y = 0.63;
        for level in 0..self.stories {
            let last = level + 1 == self.stories;
            let h = if level == 0 { 3.2 } else { 2.55 };
            let next = if self.kind == "lighthouse" { r - 0.13 } else { r };
            if round {
                mesh.band(
                    [r, y, 0.],
                    [next, y + h, 0.],
                    true,
                    if level % 2 == 1 { PLASTER } else { WALL },
                );
            } else {
                mesh.block([0., y, 0.], [r * 2., h, r * 2.], if pagoda { PLASTER } else { WALL });
            }
            for side in 0..4 {
                let point = |x: f32, up: f32, z: f32| match side {
                    0 => [x, y + up, z],
                    1 => [z, y + up, -x],
                    2 => [-x, y + up, -z],
                    _ => [-z, y + up, x],
                };
                let mut panel = |pos, w, h, d, mat| mesh.block(pos, if side % 2 == 1 { [d, h, w] } else { [w, h, d] }, mat);
                let bays = if round { 1 } else { self.bays };
                let pitch = if round { 0.86 } else { r * 2. / f32::from(bays) };
                for i in 0..bays {
                    let x = (f32::from(i) + 0.5 - f32::from(bays) * 0.5) * pitch;
                    let door = side == 2 && i == bays / 2 && level == 0;
                    let sill = if door { 0. } else { 0.75 };
                    panel(point(x, sill, r), pitch * 0.84, h - sill - 0.38, 0.17, BEAM);
                    panel(
                        point(x, sill + 0.14, r + 0.09),
                        pitch * 0.69,
                        h - sill - 0.65,
                        0.08,
                        if door { WALL } else { GLASS },
                    );
                    panel(point(x, h - 0.4, r + 0.14), pitch * 0.94, 0.08, 0.2, BRASS);
                    if !round {
                        panel(
                            point(x - pitch * 0.5, 0., r + 0.1),
                            0.16,
                            h,
                            0.24,
                            if pagoda { WALL } else { BEAM },
                        );
                    }
                }
                if !round {
                    panel(point(0., h - 0.28, r + 0.18), 2. * r + 0.9, 0.23, 0.4, BEAM);
                    for x in [-r, r] {
                        panel(point(x, 0., r + 0.37), 0.22, h, 0.22, WALL);
                        panel(point(x, 0., r + 0.37), 0.33, 0.32, 0.33, STONE);
                        panel(point(x, h - 0.5, r + 0.37), 0.38, 0.18, 0.38, BRASS);
                        if pagoda {
                            panel(point(x * 0.8, h - 0.92, r + 0.61), 0.25, 0.58, 0.25, LAMP);
                            panel(point(x * 0.8, h - 0.95, r + 0.61), 0.28, 0.1, 0.28, BRASS);
                        }
                    }
                }
            }
            y += h;
            r = next;
            if last && self.kind == "lighthouse" {
                let rail = r + 0.8;
                mesh.band([r, y, 0.], [rail, y, 0.], true, BEAM);
                mesh.band([rail, y, 0.], [rail, y + 0.22, 0.], true, BRASS);
                mesh.band([rail, y + 0.22, 0.], [r, y + 0.22, 0.], true, STONE);
                mesh.band([r, y + 0.22, 0.], [r, y + 2., 0.], true, GLASS);
                mesh.band([rail, y + 1., 0.], [rail, y + 1.12, 0.], true, BEAM);
                for post in 0..16 {
                    let (s, c) = (std::f32::consts::TAU * post as f32 / 16.).sin_cos();
                    mesh.block([rail * s, y, rail * c], [0.1, 1.1, 0.1], BEAM);
                    mesh.block([r * s, y, r * c], [0.12, 2., 0.12], BRASS);
                }
                y += 2.;
            }
            let edge = r + if pagoda { 1.42 } else { 0.55 };
            let curl = if pagoda { 0.64 } else { 0. };
            mesh.band([r, y, 0.], [edge, y - 0.09, curl], round, BEAM);
            mesh.band([edge, y - 0.09, curl], [edge, y + 0.06, curl], round, BRASS);
            let inner = if last {
                0.09
            } else if pagoda {
                r * 0.86
            } else {
                r
            };
            if last && self.kind == "observatory" {
                for j in 0..10 {
                    let arc = |i| {
                        let (s, c) = (i as f32 * 0.155).sin_cos();
                        [edge * c, y + 0.06 + edge * s, 0.]
                    };
                    mesh.band(arc(j), arc(j + 1), true, ROOF);
                }
                y += edge + 0.06;
            } else {
                let rise = if last {
                    2.15
                } else if pagoda {
                    0.82
                } else {
                    0.26
                };
                let mid = [(edge + inner) * 0.5, y + rise * 0.29, 0.08 * curl];
                mesh.band([edge, y + 0.06, curl], mid, round, ROOF);
                mesh.band(mid, [inner, y + rise, 0.], round, ROOF);
                y += rise;
            }
            r = inner;
        }
        mesh.block([0., y - 0.12, 0.], [0.24, 1.4, 0.24], BRASS);
        for i in 0..4 {
            let w = 0.6 - i as f32 * 0.1;
            mesh.block([0., y + i as f32 * 0.27, 0.], [w, 0.12, w], BRASS);
        }
    }

    pub fn glb(&self) -> Result<Vec<u8>, String> {
        self.scaled(None)
    }

    fn scaled(&self, size: Option<f32>) -> Result<Vec<u8>, String> {
        let mut mesh = Mesh::default();
        if !self.district(&mut mesh) {
            self.tower(&mut mesh);
        }
        if let Some(size) = size {
            let scale = size / (0..3).map(|i| mesh.high[i] - mesh.low[i]).fold(0., f32::max);
            for v in mesh.points.chunks_exact_mut(4) {
                let scaled = f32::from_le_bytes(v.try_into().unwrap()) * scale;
                v.copy_from_slice(&scaled.to_le_bytes());
            }
            mesh.low = mesh.low.map(|x| x * scale);
            mesh.high = mesh.high.map(|x| x * scale);
        }
        let about = json!({"asset":{"version":"2.0"},"meshes":[{"primitives":[{"material":0}]}],
            "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],"textures":[{"source":0}]});
        stood::pack(
            about,
            vec![mesh.points, mesh.normals, mesh.uv, mesh.indices, self.atlas()?],
            json!([{"bufferView":4,"mimeType":"image/png"}]),
            mesh.low,
            mesh.high,
        )
        .ok_or_else(|| "cannot pack landmark".into())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::Value;

    #[test]
    fn explicit_requests_constrain_the_first_design_and_only_complete_rows_are_accepted() {
        assert_eq!(seed(u64::MAX), 0);
        assert_eq!(seed(7), 7);
        let rules = grammar("A five-storey red pagoda with a lighthouse", 2);
        assert!(rules.starts_with("root ::= \"pagoda\" \" \" \"5\" finish \"\\n\" \"lighthouse\""));
        assert!(grammar("2-tiered hall", 1).starts_with("root ::= \"hall\" \" \" \"2\""));
        let village = grammar("A Japanese town, a torii gate, market stalls, a shrine and a well", 4);
        assert!(!village.contains("observatory"));
        assert_eq!(
            village
                .lines()
                .next()
                .unwrap()
                .split('"')
                .skip(1)
                .step_by(2)
                .filter(|k| KINDS.contains(k))
                .collect::<Vec<_>>(),
            ["torii", "market", "shrine", "well"]
        );
        assert_eq!(
            grammar("red pagoda and jade pagoda", 2)
                .lines()
                .next()
                .unwrap()
                .matches("pagoda")
                .count(),
            2
        );
        let row = "hall 2 slate red 3";
        assert!(parse(row, 2).is_err());
        assert!(parse(&format!("{row}\n{row} [end of text]\n"), 2).is_ok());
        assert!(parse("pagoda 1 red red 3 [end of text]\r\n\r\n", 1).is_ok());
        assert!(parse("\x1b[33mpagoda 1 red red 3", 1).is_err());
        for answer in [
            "../thing 1 red jade 4",
            "hall 0 red jade 3",
            "hall 3 red jade 9",
            "hall 1 red jade 4 run",
            "hall 1 red blue 3",
        ] {
            assert!(parse(answer, 1).is_err());
        }
    }

    #[test]
    fn every_style_is_a_repeatable_standing_glb_with_an_embedded_texture() {
        for kind in KINDS {
            let design = Design {
                kind,
                stories: 5,
                wall: "red",
                roof: "jade",
                bays: 5,
            };
            let file = design.glb().unwrap();
            assert_eq!(file, design.glb().unwrap());
            let word = |offset| u32::from_le_bytes(file[offset..offset + 4].try_into().unwrap()) as usize;
            assert_eq!(word(8), file.len());
            let doc: Value = serde_json::from_slice(&file[20..20 + word(12)]).unwrap();
            let bin = 28 + word(12);
            let view = |i: usize| {
                let v = &doc["bufferViews"][i];
                let start = bin + v["byteOffset"].as_u64().unwrap() as usize;
                &file[start..start + v["byteLength"].as_u64().unwrap() as usize]
            };
            assert!(view(4).starts_with(b"\x89PNG"));
            assert_eq!(doc["accessors"][0]["min"][1].as_f64(), Some(0.0));
            assert!(doc["accessors"][0]["max"][1].as_f64().unwrap() > if KINDS[..5].contains(&kind) { 13. } else { 2. });
            for n in view(1).chunks_exact(12) {
                let norm = n
                    .chunks_exact(4)
                    .map(|x| f32::from_le_bytes(x.try_into().unwrap()).powi(2))
                    .sum::<f32>();
                assert!((norm - 1.).abs() < 0.001);
            }
            for i in view(3).chunks_exact(4) {
                assert!((u32::from_le_bytes(i.try_into().unwrap()) as usize) < view(0).len() / 12);
            }
            assert!(stood::stood(&file, 12.).is_ok());
        }
    }
}
