//! The tools an agent has. One list, used by the MCP server and the command line.
use super::own::Real;
use super::own;
use super::game::{Begin, Game, Options};
use super::{make, reference};
use serde_json::{json, Value};
use std::path::{Path, PathBuf};
use std::time::Duration;

const HOST_EXPORT: &str = if cfg!(windows) {
    "windows"
} else if cfg!(all(target_os = "linux", target_arch = "aarch64")) {
    "linux-arm"
} else if cfg!(target_os = "linux") {
    "linux"
} else {
    "app"
};

pub struct Answer {
    pub text: String,
    pub picture: Option<PathBuf>,
    pub failed: bool,
}

#[derive(Default)]
pub struct Tools {
    game: Option<Game>,
    /// When the last call ended: at which frame.
    frame: u64,
    /// The steps it has done, and those before its files changed.
    done: Vec<Value>,
    before: Vec<Value>,
}

const TEMPLATE: [(&str, &str); 5] = [
    ("project.godot", include_str!("../../template/project.godot")),
    ("AGENTS.md", include_str!("../../template/AGENTS.md")),
    ("NOTES.md", include_str!("../../template/NOTES.md")),
    ("CLAUDE.md", include_str!("../../template/CLAUDE.md")),
    (".gitignore", include_str!("../../template/gitignore")),
];
const TEMPLATE_2D: [(&str, &str); 2] = [
    ("main.tscn", include_str!("../../template/main.tscn")),
    ("main.gd", include_str!("../../template/main.gd")),
];
const TEMPLATE_3D: [(&str, &str); 4] = [
    ("main.tscn", include_str!("../../template/3d/main.tscn")),
    ("main.gd", include_str!("../../template/3d/main.gd")),
    ("models/tree.gd", include_str!("../../template/3d/models/tree.gd")),
    ("models/house.gd", include_str!("../../template/3d/models/house.gd")),
];
const TEMPLATE_JS: [(&str, &str); 4] = [
    ("main.tscn", include_str!("../../template/js/main.tscn")),
    ("scene.json", include_str!("../../template/js/scene.json")),
    ("game.js", include_str!("../../template/js/game.js")),
    ("JAVASCRIPT.md", include_str!("../../template/js/JAVASCRIPT.md")),
];

pub fn list() -> Vec<Value> {
    let project = json!({"type": "string", "description": "The game's folder; the current folder if left out"});
    let steps = json!({"type": "array", "items": {"type": "object"}, "description":
        "In order: {\"wait\":30} {\"wait\":300,\"do\":\"steer()\"} {\"press\":\"right\",\"frames\":30} {\"press\":\"pad a\"} {\"hold\":\"pad left stick up\"} {\"hold\":\"right\"} {\"release\":\"right\"} {\"click\":\"Start\"} {\"click\":[x,y]} {\"move\":[x,y]} {\"drag\":[x,y],\"to\":[x,y]} {\"touch\":[[x,y],[x,y]],\"to\":[[x,y],[x,y]]} {\"scroll\":3} {\"at\":[x,y]} (what is seen there) {\"type\":\"text\"} {\"eval\":\"$Player.position\"} {\"expect\":\"score == 3\"} {\"same\":\"title\"} (looks as in tests/title.png, which the first time saves) {\"film\":60,\"shots\":6} {\"poke\":600} {\"explore\":1800} {\"profile\":120} {\"drawing\":600} {\"until\":\"score == 1\",\"most\":600,\"do\":\"steer()\"}. Any with \"in\":2 is done in a second copy of the game, that runs beside the first (3: a third): for games played together over a network. 60 frames = 1 second"});
    let tool = |name: &str, description: &str, properties: Value| {
        let mut properties = properties;
        if matches!(name, "build" | "pi_check") {
            properties["frame_queue"] = json!({"type":"integer","minimum":2,"maximum":3,"description":"Pi Vulkan queued frames. Omit for project settings."});
            properties["swapchain"] = json!({"type":"integer","minimum":2,"maximum":4,"description":"Pi Vulkan requested image count. Omit for project settings."});
            properties["target"] = json!({"type":"string","enum":["pi5","steam-deck","mac","windows","web"],"description":"Pi asset preset only. Device limits still apply."});
            properties["texture_format"] = json!({"type":"string","enum":["etc2_astc","s3tc_bptc","none"],"description":"Pi asset encoding. Use etc2_astc for V3DV."});
            properties["textures"] = json!({"type":"string","enum":["etc2","keep"],"description":"Legacy Pi encoding option, exclusive with texture_format."});
            properties["max_texture"] = json!({"type":"integer","description":"Long edge in pixels, 0 uses the device cap."});
            for key in ["chunk_size", "chunk_range", "impostor_px"] {
                properties[key] = json!({"type":"number"});
            }
        }
        properties["project"] = project.clone();
        json!({"name": name, "description": description, "inputSchema": {"type": "object", "properties": properties}})
    };
    vec![
        json!({"name":"gameplay","description":"List installed gameplay add-ons, launch a player or verify a replay using a configured adapter.",
            "inputSchema":{"type":"object","properties":{
                "action":{"type":"string","description":"list (default) or an action from the add-on manifest"},
                "addon":{"type":"string","description":"Installed add-on id"},
                "options":{"type":"object","description":"Action-specific arguments reported by the add-on"}}}}),
        tool("new_game", "Make a new game, a small one that already runs, in the folder `project`", json!({"name": {"type": "string"},
            "kind": {"type": "string", "enum": ["2d", "3d", "js", "world"], "description": "world: native World Builder for worlds/main. 3d: an island to walk about; js: 3D for browsers; 2d: a thing to move (default)"}})),
        tool("check", "Is the game sound? Finds mistakes in every script, scene and shader, then runs its tests (tests/*.play.json)",
            json!({"only": {"type": "string", "description": "Part of a test's name: run just those"},
                "require_tests": {"type": "boolean", "description": "Fail if no saved play tests run. By default an empty suite checks startup."}})),
        tool("lookup", "How to use what the engine has: a class (\"CommandLand\"), several (\"CommandSky Node3D\"), one thing of one (\"Node3D.look_at\"), or words to find (\"ray cast\"). Use it rather than guess",
            json!({"about": {"type": "string"}})),
        tool("play", "Run the game: do the steps, then show a picture, the problems and what it printed. Starts the game, or goes on where it stood; restarts it when files changed",
            json!({"steps": steps, "restart": {"type": "boolean"}, "fresh": {"type": "boolean", "description": "Start it anew with nothing saved"},
                "again": {"type": "boolean", "description": "Restart and first do all the steps since the last start again: after a fix, back to the same place"},
                "when": {"type": "string", "description": "Stop at the first frame this is true: \"score < 0\". With `again`: when did it go wrong?"},
                "before": {"type": "integer", "description": "With `when`, in a run from the start (`again`): stop so many frames before that"},
                "watch": {"type": "array", "items": {"type": "string"}, "description": "Expressions: how each changed, frame by frame, over the steps (with `again`: from the start). Of a signal (\"$Goal.body_entered\"): when it fired, and with what"},
                "save_test": {"type": "string", "description": "Save all the steps since the start, with their expects, as tests/NAME.play.json"},
                "look": {"type": "boolean", "description": "Show a picture (default true)"},
                "picture": {"type": "string", "description": "A name for the picture, to keep it: .command/NAME.png"},
                "headless": {"type": "boolean", "description": "No window and no picture"},
                "live": {"type": "boolean", "description": "Run in real time in a window. A profile step shows the adaptive graph in profile.graph. Fixed steps and headless runs leave it idle."},
                "seed": {"type": "integer"}})),
        tool("state", "The running game's nodes with their positions, text and script variables; and in 3D what is perhaps wrong: things that float, are under the ground or flicker",
            json!({"path": {"type": "string", "description": "A node inside the main scene"}, "depth": {"type": "integer"}})),
        tool("model", "Look at a 3D model of the game from four sides, with its size and triangles. A script that extends CommandModel, a .glb, .gltf, .fbx or .tscn",
            json!({"file": {"type": "string", "description": "For example models/tree.gd; or several, with spaces between"},
                "do": {"type": "string", "description": "Change it first: calls of CommandGarage, one a line (parts() tells its parts). Saved as a new version; undo() brings the last back"},
                "headless": {"type": "boolean", "description": "No window and no picture: only its size, triangles and mistakes"}})),
        tool("make", "Have this Mac's own AI make a model, picture, sound or whole world for the game. A model is for all that has character (a creature, a hero's ship, a statue, a worn old chest): it looks \
            far better than shapes in code, and takes about two minutes after its turn, in which you can write on, and faces -z; simple and exact shapes: a CommandModel script. A world (hills, sea, villages, woods, sky, \
            from a sentence) streams to CommandMap.watch from local kits", json!({"what": {"type": "string", "enum": ["model", "picture", "sound", "world"]},
                "words": {"type": "string", "description": "What it is: \"a wooden treasure chest with iron bands, closed\"; a world: \"a fishing village on a jungle island\". Say what there is: it does not hear \"no\""},
                "name": {"type": "string", "description": "Saved as models/NAME.glb, pictures/NAME.png, sounds/NAME.wav or worlds/NAME"},
                "resolution": {"type":"integer","enum":[512,1024],"description":"TRELLIS.2 or Pixal3D voxel resolution. 1024 adds a second shape pass and needs more memory. Default 512."},
                "generator": {"type":"string","enum":["hunyuan-mini","hunyuan-turbo","trellis2","pixal3d"], "description":"Native image-to-3D from a cut-out PNG. Hunyuan uses six-view Paint. TRELLIS.2 and Pixal3D use sparse texture generation."},
                "picture": {"type": "string", "description": "A model of what is in this picture of the game's, in place of words"},
                "size": {"type": "number", "description": "A model's longest side in metres (1)"},
                "faces": {"type": "integer", "description": "About how many triangles a model has (20000)"},
                "clear": {"type": "boolean", "description": "A picture of one thing, with nothing behind it"},
                "seconds": {"type": "number", "description": "How long a sound is (3; over 10 it may come out shorter: music is better made 8 long and repeated)"},
                "models": {"type": "integer", "description": "0 streams a native world (default). Request up to 30 new architectural landmarks with local llama.cpp and Qwen3. Explicit building names and story counts guide the first landmark"},
                "detail": {"type":"string","enum":["terrain","settlement","full"],"description":"World Builder stages. Same seed and words preserve the terrain. Full adds vegetation and rocks."},
                "triangle_limit": {"type":"integer","minimum":0,"description":"Reject a world over this many placed model triangles before replacing the previous one."},
                "skirmish": {"type":"boolean","description":"Validate two connected land bases and open the generated world in a native RTS match."},
                "seed": {"type": "integer", "description": "Another number, another one"}})),
        tool("build", "Make the game a Mac app that runs on its own, and a zip of it, in the game's build folder; or a game for another machine",
            json!({"scale": {"type": "number", "description": "pi: the 3D picture's size against the screen's, 2/3 to 1 at 1080p (default 1, native)"},
                "shadows": {"type": "string", "enum": ["off", "low", "medium"], "description": "pi: shadows' sizes (low)"},
                "effects": {"type": "string", "enum": ["off", "low"], "description": "pi: the quality of ambient occlusion, indirect light and the like (low)"},
                "shaders": {"type": "string", "enum": ["lite", "keep"], "description": "pi: lite makes the game's own spatial shaders simpler (light at the corners, no highlights, half precision colours) (lite)"},
                "graphics": {"type": "string", "enum": ["pi", "keep"], "description": "pi: keep skips profile overrides. play.sh still requires Vulkan and one"},
                "windows_pack_sha256": {"type": "string", "description": "Windows only. Package an already cooked .command/windows.pck by exact lowercase SHA-256. No import or source validation. External native libraries and game data remain separate."},
                "world": {"type": "string", "description": "For glb, gltf or tiles, name a finished world. With all, also export that world in all three formats."},
                "kind": {"type": "string", "enum": ["glb", "gltf", "tiles", "all", "app", "mac", "mac-intel", "page", "ios", "tvos", "windows", "pi", "linux", "linux-arm"], "description": "all reports per-target exports, failures and unavailable kits. Native mac or mac-intel uses the selected Studio app and its graphics. Cross-Mac export copies a profiled target without running it. linux and linux-arm use installed x86_64 and ARM64 kits respectively. pi: a Raspberry Pi 5 (Linux arm64, Mesa V3DV Vulkan, one renderer, requires vulkan-tools), with the Pi's limits and graphics profile; page: one web page file that plays the game in a browser (rules in JavaScript only); ios: iPhone and iPad; tvos: Apple TV"}})),
        tool("pi_check", "Build the game for a Raspberry Pi 5, run it there for some seconds and tell its frame time and its largest fragment shaders (Mesa's V3D_DEBUG=shaderdb: instructions, threads, spills:fills), with a warning over the budget",
            json!({"seconds": {"type": "integer", "description": "Seconds of frame times it measures, after the first three (20)"}, "budget": {"type": "integer", "description": "Instructions a fragment shader may have before a warning (3000)"},
                "bake": {"type": "boolean", "description": "Keep what Mesa compiled in the first run, to be shipped with the next build (true)"}, "second": {"type": "boolean", "description": "Also run it a second time, as the next time it is played (true)"}, "gles": {"type": "boolean", "description": "Draw with OpenGL ES instead of Vulkan, to compare"}, "host": {"type": "string", "description": "The Pi, as ssh knows it (COMMAND_PI, else pi5-command)"},
                "strict": {"type": "boolean", "description": "Fail when a shader is over the Pi's budget (instructions, spills)"}, "shaders": {"type": "string", "enum": ["lite", "keep"]},
                "scale": {"type": "number"}, "shadows": {"type": "string", "enum": ["off", "low", "medium"]}, "effects": {"type": "string", "enum": ["off", "low"]}, "graphics": {"type": "string", "enum": ["pi", "keep"]}})),
        tool("stop", "Stop the running game", json!({})),
    ]
}

pub fn project(args: &Value) -> Result<PathBuf, String> {
    let path = args["project"].as_str().unwrap_or(".");
    let whole: PathBuf = std::path::absolute(path).map(|path| path.components().collect()).map_err(|error| format!("{path}: {error}"))?;
    // as it is without links, so that any in it are the game's own (own.rs); a new game's folder may not be there yet
    let there = whole.ancestors().find(|up| up.exists()).unwrap_or(&whole);
    let real = there.real().map_err(|error| format!("{path}: {error}"))?;
    Ok(real.join(whole.strip_prefix(there).unwrap_or(Path::new(""))).components().collect())
}

const STEP: [&str; 29] = ["do", "same", "far", "at", "drag", "touch", "to", "scroll", "wait", "press", "hold", "release", "click", "move", "type", "eval", "expect", "until", "film", "poke", "explore",
    "profile", "drawing", "frames", "button", "most", "shots", "who", "in"];

/// "2d|3d|js"
pub fn choices(how: &Value) -> String {
    how["enum"].as_array().into_iter().flatten().filter_map(Value::as_str).collect::<Vec<_>>().join("|")
}

/// What a tool takes, on one line.
pub fn takes(tool: &Value) -> String {
    tool["inputSchema"]["properties"].as_object().into_iter().flatten().map(|(key, how)| match choices(how) {
        all if all.is_empty() => key.clone(),
        all => format!("{key} ({all})"),
    }).collect::<Vec<_>>().join(", ")
}

/// What is not understood is said, not passed over.
fn understood(name: &str, args: &Value) -> Result<(), String> {
    let tools = list();
    let Some(tool) = tools.iter().find(|tool| tool["name"] == name) else { return Ok(()) };
    let Some(takes) = tool["inputSchema"]["properties"].as_object() else { return Ok(()) };
    for (key, value) in args.as_object().into_iter().flatten() {
        let Some(how) = takes.get(key) else {
            return Err(format!("{name} takes no \"{key}\", only: {}", self::takes(tool)));
        };
        let kind = how["type"].as_str().unwrap_or("");
        let fits = match kind {
            "string" => value.is_string(),
            "boolean" => value.is_boolean(),
            "integer" => value.is_u64() || value.is_i64(),
            "number" => value.is_number(),
            "array" => value.is_array(),
            _ => true,
        };
        if !fits && !value.is_null() {
            return Err(format!("{name}: \"{key}\" is to be {} {kind}, not {value}", if kind.starts_with(['a', 'i']) { "an" } else { "a" }));
        }
    }
    if matches!(name, "build" | "pi_check") && (args.get("frame_queue").is_some() || args.get("swapchain").is_some()) {
        if name == "build" && !matches!(args["kind"].as_str(), Some("pi" | "all")) {
            return Err("frame_queue and swapchain require build kind pi or all".into());
        }
        // Validate before an all-target build can start another export.
        super::kits::pi::Profile::from(args)?;
    }
    known(args["steps"].as_array().map_or(&[], Vec::as_slice))
}

/// What a step does; the rest of STEP say how.
const DOES: [&str; 20] = ["same", "at", "drag", "touch", "scroll", "wait", "press", "hold", "release", "click", "move", "type", "eval", "expect", "until", "film", "poke", "explore", "profile", "drawing"];

fn known(steps: &[Value]) -> Result<(), String> {
    for step in steps {
        if let Some(key) = step.as_object().into_iter().flatten().map(|(key, _)| key.as_str()).find(|key| !STEP.contains(key)) {
            return Err(format!("no step has a \"{key}\": {step}. They have: {}", STEP.join(", ")));
        }
        // (only one of them would be done, and an `expect` might be the other)
        let does: Vec<&str> = DOES.iter().copied().filter(|key| step.get(key).is_some()).collect();
        if does.len() > 1 {
            return Err(format!("a step does one thing, and {step} does {}: make them steps of their own", does.join(" and ")));
        }
    }
    Ok(())
}

/// How long steps may take: the game runs many times faster than real time, but an endless loop must end.
fn limit(steps: &[Value]) -> Duration {
    let frames: u64 = steps.iter().map(|step| ["wait", "frames", "profile", "drawing", "film", "poke", "explore", "most"].iter().filter_map(|key| step[*key].as_u64()).sum::<u64>()).sum();
    Duration::from_secs((15 + frames / 30).min(240))
}

impl Tools {
    pub fn call(&mut self, name: &str, args: &Value) -> Answer {
        if let Err(text) = understood(name, args) {
            return Answer { text, picture: None, failed: true };
        }
        let mut first = String::new();
        let result = match name {
            "gameplay" => super::gameplay::call(args),
            "new_game" => new_game(args),
            "check" => check(args),
            "play" => {
                // first, where nothing of the game's can come
                if let Ok(project) = project(args) {
                    first = super::person::heard(&project).iter().map(|said| format!("a person playing said: {said}\n")).collect();
                }
                self.play(args)
            }
            "state" => self.state(args),
            "lookup" => reference::find(args["about"].as_str().unwrap_or("")).map(|text| (Value::String(text), None, false)),
            "model" => model(args),
            "make" => make_one(args),
            "build" => project(args).and_then(|project| match args["kind"].as_str().unwrap_or(HOST_EXPORT) {
                kind if kind != "windows" && args.get("windows_pack_sha256").is_some() =>
                    Err("windows_pack_sha256 requires kind windows".into()),
                kind @ ("glb" | "gltf" | "tiles") => super::world_export::build(&project, args, kind),
                kind if kind != "all" && args.get("world").is_some() => Err("world requires glb, gltf, tiles or all".into()),
                "all" => super::kits::all(&project, args),
                kind @ ("mac" | "mac-intel") => super::kits::mac(&project, kind),
                "app" => super::build::build(&project),
                "page" => super::page::build(&project),
                kind @ ("ios" | "tvos") => super::kits::apple(&project, kind),
                "windows" => super::kits::windows(&project, args.get("windows_pack_sha256")),
                kind @ ("linux" | "linux-arm") => super::kits::linux(&project, kind),
                "pi" => super::kits::pi::build(&project, args),
                other => Err(format!("a game is built as an app, a page, ios, tvos, windows, linux, linux-arm or pi, not {other}")),
            }).map(|value| {
                let wrong = value["problems"].as_array().is_some_and(|rows| !rows.is_empty());
                (value, None, wrong)
            }),
            "pi_check" => project(args).and_then(|project| super::kits::pi::check(&project, args)).map(|value| {
                let wrong = value["warnings"].as_array().is_some_and(|rows| !rows.is_empty());
                (value, None, wrong)
            }),
            "stop" => {
                let text = if self.game.take().is_some() { "stopped" } else { "nothing was running" };
                Ok((json!({ "ok": text }), None, false))
            }
            other => Err(format!("no tool named {other}")),
        };
        match result {
            Ok((value, picture, failed)) => Answer { text: if name == "gameplay" { value.to_string() } else { first + &show(&value) }, picture, failed },
            Err(text) => Answer { text: first + &text, picture: None, failed: true },
        }
    }

    fn play(&mut self, args: &Value) -> Reply {
        let project = project(args)?;
        let options = Options {
            headless: args["headless"].as_bool().unwrap_or(false),
            live: args["live"].as_bool().unwrap_or(false),
            seed: args["seed"].as_u64().unwrap_or(1),
            copies: Game::copies(args["steps"].as_array().map_or(&[], Vec::as_slice)).max(match &self.game {
                Some(game) if game.project == project => game.options.copies,
                _ => 1,
            }),
            ..Options::default()
        };
        let again = args["again"].as_bool().unwrap_or(false);
        let fresh = args["fresh"].as_bool().unwrap_or(false);
        let begin = if fresh { Begin::Fresh } else if again { Begin::Again } else { Begin::On };
        let mut steps = args["steps"].as_array().cloned().unwrap_or_default();
        let when = args["when"].as_str();
        let watch = args["watch"].as_array().cloned().unwrap_or_default();
        let why = match &self.game {
            None => "started".into(),
            Some(game) if game.project != project => "started".into(),
            Some(game) if game.options != options => format!("started anew, as `{}` changed", game.options.differs(&options)),
            Some(_) if fresh => "started anew, with nothing saved".into(),
            Some(_) if again => "started anew, and did its steps again".into(),
            Some(_) if args["restart"].as_bool().unwrap_or(false) => "started anew".into(),
            Some(game) if game.stale() => "started anew, as its files changed".into(),
            Some(_) => format!("went on from frame {}", self.frame),
        };
        let anew = !why.starts_with("went on");
        let kept = anew && begin == Begin::On && super::game::saved(&project);
        if anew {
            let done = std::mem::take(&mut self.done);
            if !done.is_empty() {
                self.before = done;
            }
            let before = if again { self.before.clone() } else { Vec::new() };
            self.game = None;
            let game = self.game.insert(Game::start(&project, options.clone(), begin)?);
            if when.is_some() || !watch.is_empty() {
                // all of it in one, to be looked through
                steps.splice(0..0, acts(&before).into_iter().filter(|step| step.get("expect").is_none()));
            } else if !before.is_empty() {
                let acts: Vec<Value> = acts(&before).into_iter().filter(|step| step.get("expect").is_none()).collect();
                let answer = game.ask(&json!({ "steps": acts }), limit(&acts));
                self.done = before;
                if let Err(error) = answer {
                    self.game = None;
                    return Err(format!("doing the steps again: {error}"));
                }
            }
        }
        let game = self.game.as_mut().unwrap();
        let picture = picture(&project, args["picture"].as_str().unwrap_or("look"))?;
        let mut request = json!({ "steps": steps });
        if let Some(when) = when {
            request["when"] = json!(when);
        }
        if !watch.is_empty() {
            request["watch"] = json!(watch);
        }
        let look = !options.headless && args["look"].as_bool().unwrap_or(true);
        if look {
            request["look"] = json!({ "path": picture });
        }
        let mut answer = game.ask(&request, limit(&steps));
        if let (true, Some(frames), Some(at)) = (anew, args["before"].as_u64(), stopped(&answer, "frame")) {
            // once more, to a little earlier
            let game = self.game.insert(Game::start(&project, options.clone(), Begin::Again)?);
            request["stop_at"] = json!(at.saturating_sub(frames).max(1));
            answer = game.ask(&request, limit(&steps));
        }
        self.done.extend(match (stopped(&answer, "step"), stopped(&answer, "into")) {
            (Some(step), Some(into)) => cut_short(&steps, step as usize, into),
            _ => steps.clone(),
        });
        let game = self.game.as_mut().unwrap();
        let (problems, printed) = game.news();
        let mut value = match answer {
            Ok(answer) => answer,
            Err(error) => {
                self.game = None;
                json!({ "error": error })
            }
        };
        if let Some(when) = when {
            let stop = value["stopped"].take();
            value["when"] = json!(match (stop["error"].as_str(), stop["frame"].as_u64()) {
                (Some(error), _) => format!("{when}: {error}"),
                (_, Some(frame)) if args["before"].is_u64() && anew => format!("stopped at frame {frame}, {} frames before {when} is true", args["before"]),
                (_, Some(frame)) => {
                    let step = stop["step"].as_u64().unwrap_or(0);
                    let during = steps.get((step as usize).wrapping_sub(1)).map_or(String::new(), |one| format!(", in step {step} {one}, {} frames into it", stop["into"]));
                    format!("{when} is first true at frame {frame}{during}")
                }
                _ => format!("{when} is never true"),
            });
            value.as_object_mut().map(|fields| fields.remove("stopped"));
        }
        self.frame = value["frame"].as_u64().unwrap_or(0);
        let on = if kept { ", with what it saved before (`fresh` forgets it)" } else { "" };
        value["game"] = json!(format!("{why}{on}"));
        put(&mut value, "problems", &problems);
        put(&mut value, "the game printed", &printed);
        let wrong = value.get("error").is_some() || !failures(&value).is_empty();
        if let Some(name) = args["save_test"].as_str() {
            value["test"] = json!(if wrong { "not saved: a step failed".to_string() } else { save_test(&project, name, options.seed, &self.done).unwrap_or_else(|error| error) });
        }
        let shown = look && value["look"].get("size").is_some();
        Ok((value, shown.then_some(picture), wrong))
    }

    fn state(&mut self, args: &Value) -> Reply {
        let Some(game) = self.game.as_mut() else {
            return Err("no game is running: call play first".into());
        };
        if args["project"].is_string() && project(args)? != game.project {
            return Err(format!("the game that is running is {}: call play first", game.project.display()));
        }
        let answer = game.ask(&json!({"state": args}), Duration::from_secs(30))?;
        Ok((answer["state"].clone(), None, false))
    }

    /// Until a person closes the window.
    pub fn wait(&mut self) {
        if let Some(game) = &mut self.game {
            game.wait();
        }
    }
}

type Reply = Result<(Value, Option<PathBuf>, bool), String>;

/// Text as it is; anything else one JSON line a field, without the empty ones.
fn show(value: &Value) -> String {
    match value {
        Value::String(text) => text.clone(),
        // (a line at the margin is ces's; more of a text, which may be the game's, is not)
        Value::Object(fields) => fields.iter().filter(|(_, value)| !value.as_array().is_some_and(Vec::is_empty))
            .map(|(key, value)| match value {
                Value::String(text) => format!("{}: {}", inner(key), inner(text)),
                Value::Array(rows) => format!("{}:\n{}", inner(key), rows.iter()
                    .map(|row| format!("  {}", row.as_str().map_or_else(|| row.to_string(), inner))).collect::<Vec<_>>().join("\n")),
                other => format!("{}: {other}", inner(key)),
            }).collect::<Vec<_>>().join("\n"),
        other => other.to_string(),
    }
}

fn inner(text: &str) -> String {
    text.replace('\r', "").replace('\n', "\n  ")
}

fn put(value: &mut Value, key: &str, lines: &[String]) {
    if !lines.is_empty() {
        value[key] = json!(lines);
    }
}

/// Whether a test's steps can fail.
fn expects(steps: &[Value]) -> bool {
    steps.iter().any(|step| ["expect", "until", "same"].iter().any(|key| step.get(key).is_some()))
}

/// Of where the game stopped, if it did.
fn stopped(answer: &Result<Value, String>, key: &str) -> Option<u64> {
    answer.as_ref().ok().and_then(|answer| answer["stopped"][key].as_u64())
}

/// The steps that were done when it stopped `into` frames into one (the first is 1).
fn cut_short(steps: &[Value], step: usize, into: u64) -> Vec<Value> {
    let mut done: Vec<Value> = steps.iter().take(step).cloned().collect();
    if let Some(last) = done.last_mut() {
        let into = into.max(1);
        for key in ["wait", "poke", "explore", "profile", "film"] {
            if let Some(all) = last[key].as_u64() {
                last[key] = json!(into.min(all));
            }
        }
        if last.get("press").is_some() || last.get("click").is_some() {
            last["frames"] = json!(into.min(last["frames"].as_u64().unwrap_or(1)));
        }
        if last.get("until").is_some() {
            last["most"] = json!(into.min(last["most"].as_u64().unwrap_or(600)));
        }
    }
    done
}

fn failures(value: &Value) -> Vec<String> {
    value["results"].as_array().into_iter().flatten()
        .filter(|result| result.get("error").is_some() || result["ok"] == json!(false))
        .map(|result| result["error"].as_str().map_or_else(
            || {
                let place = format!("step {}, frame {}", result["step"], result["frame"]);
                let found = result["found"].as_str().map_or(String::new(), |found| format!("; it is {found}"));
                format!("expected {} but it is {}{found} ({place})", result["expect"].as_str().unwrap_or(""), result["value"])
            }, String::from))
        .collect()
}

fn new_game(args: &Value) -> Reply {
    if args["project"].as_str().is_none() {
        return Err("say where (`project`, the new game's folder) and what `kind`: 2d, 3d, world or js".into());
    }
    let folder = project(args)?;
    if folder.join("project.godot").exists() {
        return Err(format!("{} already holds a game", folder.display()));
    }
    let name = args["name"].as_str().filter(|name| !name.trim().is_empty()).map_or_else(
        || folder.file_name().unwrap_or_default().to_string_lossy().to_string(), String::from).replace(['"', '\n', '\\'], "");
    let me = std::env::current_exe().map_err(|error| error.to_string())?;
    let me = json!(me);
    let connect = [
        (".mcp.json".to_string(), format!("{}\n", json!({"mcpServers": {"engine": {"command": me, "args": ["mcp"]}}}))),
        (".codex/config.toml".to_string(), format!("[mcp_servers.engine]\ncommand = {me}\nargs = [\"mcp\"]\ntool_timeout_sec = 600\n")),
    ];
    let own: &[(&str, &str)] = match args["kind"].as_str().unwrap_or("2d") {
        "2d" => &TEMPLATE_2D,
        "3d" => &TEMPLATE_3D,
        "world" => &[("main.tscn", "[gd_scene format=3]\n\n[node name=\"WorldBuilder\" type=\"CommandWorldBuilder\"]\n")],
        "js" => &TEMPLATE_JS,
        other => return Err(format!("choose 2d, 3d, world or js instead of {other}")),
    };
    let files = TEMPLATE.iter().chain(own).map(|(path, text)| ((*path).to_string(), text.replace("{NAME}", &name))).chain(connect);
    let mut made = Vec::new();
    for (path, text) in files {
        let place = folder.join(&path);
        if place.exists() {
            continue; // never over someone's file
        }
        own::write(&place, text)?;
        made.push(path);
    }
    let next = match args["kind"].as_str() {
        Some("world") => "make with what=world, name=main, words and seed, then play. Look up CommandWorldBuilder for controls.",
        Some("js") => "read AGENTS.md and JAVASCRIPT.md, edit scene.json and game.js, then play",
        _ => "read AGENTS.md, edit main.gd and main.tscn, then play",
    };
    Ok((json!({"made": folder, "files": made, "kind": args["kind"].as_str().unwrap_or("2d"), "next":next}), None, false))
}

fn picture(project: &Path, name: &str) -> Result<PathBuf, String> {
    if name.is_empty() || !name.chars().all(|c| c.is_ascii_alphanumeric() || "-_".contains(c)) {
        return Err("a picture's name is letters, digits, - and _".into());
    }
    Ok(project.join(format!(".command/{name}.png")))
}

fn model(args: &Value) -> Reply {
    let project = project(args)?;
    let headless = args["headless"].as_bool().unwrap_or(false);
    let files: Vec<&str> = args["file"].as_str().unwrap_or("").split_whitespace().collect();
    let (mut value, mut first, mut wrong) = (json!({}), None, false);
    for file in &files {
        let (told, picture, bad) = one_model(&project, file, args["do"].as_str().unwrap_or(""), headless)?;
        if files.len() == 1 {
            return Ok((told, picture, bad));
        }
        let mut rows: Vec<String> = show(&told).lines().map(String::from).collect();
        rows.extend(picture.iter().map(|picture| format!("picture: {}", picture.display())));
        value[*file] = json!(rows);
        wrong |= bad;
        first = first.or(picture);
    }
    if files.is_empty() { Err("say which model: `file`, for example models/tree.gd".into()) } else { Ok((value, first, wrong)) }
}

/// Something new made by the AI programs of this Mac.
fn make_one(args: &Value) -> Reply {
    let project = project(args)?;
    if !project.join("project.godot").is_file() {
        return Err(format!("{} is not a game: new_game makes one", project.display()));
    }
    let name = args["name"].as_str().unwrap_or("");
    if name.is_empty() || !name.chars().all(|c| c.is_ascii_alphanumeric() || "-_".contains(c)) {
        return Err("say its `name`: letters, digits, - and _".into());
    }
    let from = args["picture"].as_str().map(|file| inside(&project, file)).transpose()?.map(|file| project.join(file));
    let words = args["words"].as_str().unwrap_or("").trim();
    if words.is_empty() && from.is_none() {
        return Err("say in `words` what it is".into());
    }
    let asked = make::Asked { project: &project, words, name, seed: args["seed"].as_u64().unwrap_or(1) };
    if args["what"] != "world" && (args.get("detail").is_some() || args.get("triangle_limit").is_some() || args.get("skirmish").is_some()) {
        return Err("detail, triangle_limit and skirmish require a world".into());
    }
    if args.get("generator").is_some() && (args["what"] != "model" || !args["generator"].is_string()) {
        return Err("generator needs a model and a generator name".into());
    }
    if args.get("resolution").is_some() && (!matches!(args["generator"].as_str(),Some("trellis2" | "pixal3d"))
        || !matches!(args["resolution"].as_u64(),Some(512 | 1024))) {
        return Err("resolution is 512 or 1024 with trellis2 or pixal3d".into());
    }
    let start = std::time::Instant::now();
    let (file, (mut value, picture, wrong)) = match args["what"].as_str().unwrap_or("") {
        "model" => {
            let size = args["size"].as_f64().unwrap_or(1.0).clamp(0.01, 10000.0);
            let faces = args["faces"].as_u64().unwrap_or(20000).clamp(500, 200_000);
            let file = if let Some(generator) = args["generator"].as_str() {
                make::native_model(&asked, from.as_deref(), size, faces, generator, args["resolution"].as_u64().unwrap_or(512))?
            } else {
                make::model(&asked,from.as_deref(),size,faces)?
            };
            let shown = one_model(&project, &file, "", false)?;
            (file, shown)
        }
        "picture" => {
            let file = make::picture(&asked, args["clear"].as_bool().unwrap_or(false))?;
            let shown = project.join(&file);
            (file, (json!({}), Some(shown), false))
        }
        "sound" => {
            let (file, lasts) = make::sound(&asked, args["seconds"].as_f64().unwrap_or(3.0).clamp(1.0, 30.0))?;
            (file, (json!({"lasts": format!("{lasts:.1} s")}), None, false))
        }
        "world" => {
            let options = super::world::Options::read(args)?;
            let (file, told, about) = make::world(&asked, options)?;
            let things: Vec<&String> = about["models"].as_object().into_iter().flatten().map(|(name, _)| name).collect();
            let next = format!("in a 3D scene: var map := CommandMap.new(); add_child(map); map.watch(\"res://{file}\"). Its middle is (0, 0); its light and sky are its own");
            (file, (json!({"metres": about["metres"], "things": things, "steps": told, "detail":about["detail"],
                "geometry":about["geometry"], "next": next}), None, false))
        }
        other => return Err(format!("what: a model, picture, sound or world, not {other:?}")),
    };
    value["made"] = json!(format!("{file}, in {} s", start.elapsed().as_secs()));
    Ok((value, picture, wrong))
}

/// A file of the game's, by its place in it.
fn inside(project: &Path, file: &str) -> Result<String, String> {
    let file = file.trim_start_matches("res://");
    let real = |path: &Path| path.real().ok();
    match (real(&project.join(file)), real(project)) {
        (Some(path), Some(project)) if path.is_file() && path.starts_with(&project) => Ok(file.into()),
        _ => Err(format!("{file} is not in {}", project.display())),
    }
}

fn one_model(project: &Path, file: &str, change: &str, headless: bool) -> Reply {
    let file = &inside(project, file)?;
    let name: String = Path::new(file).file_stem().unwrap_or_default().to_string_lossy().chars().map(|c| if c.is_ascii_alphanumeric() { c } else { '_' }).collect();
    let picture = picture(project, &format!("model-{name}"))?;
    let mut game = Game::start(project, Options { seed: 1, headless, show: Some(format!("res://{file}\n{change}").trim_end().to_string()), ..Options::default() }, Begin::On)?;
    let answer = game.ask(&json!({"steps": [{"wait": 3}], "look": {"path": picture}}), Duration::from_secs(60))?;
    let problems = game.news().0;
    let about = &answer["model"];
    let mut value = json!({});
    for (key, part) in about.as_object().into_iter().flatten() {
        value[key] = if key == "size" || key == "animations" { json!(part.to_string()) } else { part.clone() };
    }
    put(&mut value, "problems", &problems);
    let wrong = about.get("error").is_some() || !problems.is_empty();
    Ok((value, (about.get("error").is_none() && !headless).then_some(picture), wrong))
}

/// What steps do to the game, without what only looks at it. An eval may change something.
fn acts(steps: &[Value]) -> Vec<Value> {
    steps.iter().map(|step| {
        let frames = step["profile"].as_u64().or_else(|| step["drawing"].as_u64()).or_else(|| {
            let shots = step["shots"].as_u64().unwrap_or(6).clamp(2, 12);
            step["film"].as_u64().map(|frames| (frames / shots).max(1) * shots)
        });
        frames.map_or_else(|| step.clone(), |frames| json!({ "wait": frames }))
    }).collect()
}

fn save_test(project: &Path, name: &str, seed: u64, steps: &[Value]) -> Result<String, String> {
    if name.is_empty() || !name.chars().all(|c| c.is_ascii_alphanumeric() || "-_".contains(c)) {
        return Err("a test's name is letters, digits, - and _".into());
    }
    let steps = acts(steps);
    if !expects(&steps) {
        return Err("not saved: the steps expect nothing. Add an {\"expect\":\"...\"} step".into());
    }
    let rows: Vec<String> = steps.iter().map(|step| format!("    {step}")).collect();
    own::write(&project.join(format!("tests/{name}.play.json")), format!("{{\"seed\": {seed}, \"steps\": [\n{}\n]}}\n", rows.join(",\n")))?;
    Ok(format!("saved tests/{name}.play.json"))
}

fn test_name(name: &str) -> Option<&str> {
    name.to_ascii_lowercase().strip_suffix(".play.json").map(|stem| &name[..stem.len()])
}

fn require_saved_tests(args: &Value, count: usize) -> Result<(), String> {
    if count == 0 && args["require_tests"].as_bool() == Some(true) {
        return Err("no saved tests: play with save_test first".into());
    }
    Ok(())
}

fn check(args: &Value) -> Reply {
    let project = project(args)?;
    let mut game = Game::start(&project, Options { headless: true, check: true, test: true, seed: 1, ..Options::default() }, Begin::Fresh)?;
    let mut value = game.hear(Duration::from_secs(240))?;
    game.end();
    let mut problems = game.news().0;
    drop(game);
    for (path, _) in super::game::all_files(&project).into_iter().filter(|(path, _)| super::game::ends(path, &["ink"])) {
        if let Err(wrong) = crate::talk::compiled(&own::read_text(&path).unwrap_or_default()) {
            problems.push(format!("ERROR: {}: {wrong}", path.strip_prefix(&project).unwrap_or(&path).display()));
        }
    }
    let only = args["only"].as_str().unwrap_or("");
    let mut paths = Vec::new();
    let mut names = Vec::new();
    let tests = project.join("tests");
    for (path, _) in super::game::all_files(&tests) {
        let name = path.strip_prefix(&tests).unwrap_or(&path).to_string_lossy();
        match test_name(&name).map(str::to_owned) {
            Some(name) if name.contains(only) => paths.push((name, path)),
            Some(name) => names.push(name),
            // one that would never be run
            None if super::game::ends(&path, &["json"]) && own::read_text(&path).is_ok_and(|text| text.contains("\"steps\"")) =>
                problems.push(format!("ERROR: tests/{name} is not run: a test's name ends in .play.json")),
            None => {}
        }
    }
    let wrong = !problems.is_empty() || value["bad"].as_array().is_some_and(|bad| !bad.is_empty());
    put(&mut value, "problems", &problems);
    if wrong {
        value["tests"] = json!("not run: mend the mistakes first");
        value["ok"] = json!(false);
        return Ok((value, None, true));
    }
    if paths.is_empty() && !only.is_empty() {
        return Err(format!("no test has \"{only}\" in its name; there are: {}", names.join(", ")));
    }
    require_saved_tests(args, paths.len())?;
    if paths.is_empty() {
        // at least it starts
        let (found, odd) = run_steps(&project, &json!({"steps": [{"wait": 90}]}))?;
        put(&mut value, "perhaps wrong", &odd);
        put(&mut value, "problems", &found);
        value["tests"] = json!("none yet: play with save_test makes one");
        value["ok"] = json!(found.is_empty());
        return Ok((value, None, !found.is_empty()));
    }
    let (mut passed, mut perhaps) = (0, std::collections::BTreeSet::new());
    for (name, path) in &paths {
        let (found, odd) = run_test(&project, path).unwrap_or_else(|error| (vec![error], Vec::new()));
        perhaps.extend(odd);
        passed += usize::from(found.is_empty());
        value[format!("test {name}")] = if found.is_empty() { json!("pass") } else { json!(found) };
    }
    let wrong = passed < paths.len();
    put(&mut value, "perhaps wrong", &perhaps.into_iter().collect::<Vec<_>>());
    value["tests"] = json!(format!("{passed} of {} passed", paths.len()));
    value["ok"] = json!(!wrong);
    Ok((value, None, wrong))
}

fn run_test(project: &Path, path: &Path) -> Result<(Vec<String>, Vec<String>), String> {
    let text = own::read_text(path).map_err(|error| error.to_string())?;
    let plan: Value = serde_json::from_str(&text).map_err(|error| format!("not JSON: {error}"))?;
    let steps = plan["steps"].as_array().cloned().unwrap_or_default();
    if !expects(&steps) {
        return Err("it expects nothing: add an {\"expect\":\"...\"} step".into());
    }
    known(&steps)?;
    run_steps(project, &plan)
}

/// Plays it: what went wrong, and what perhaps is.
fn run_steps(project: &Path, plan: &Value) -> Result<(Vec<String>, Vec<String>), String> {
    let steps = plan["steps"].as_array().cloned().unwrap_or_default();
    let pictures: Vec<&str> = steps.iter().filter_map(|step| step["same"].as_str()).collect();
    if let Some(name) = pictures.iter().find(|name| !project.join(format!("tests/{name}.png")).is_file()) {
        return Err(format!("tests/{name}.png is not there: play the test's steps to make it"));
    }
    let mut game = Game::start(project, Options { headless: pictures.is_empty(), seed: plan["seed"].as_u64().unwrap_or(1), copies: Game::copies(&steps), test: true, ..Options::default() }, Begin::Fresh)?;
    let answer = game.ask(&json!({ "steps": steps }), limit(&steps));
    game.end();
    let (problems, _) = game.news();
    let mut odd = Vec::new();
    let mut wrong = match answer {
        Ok(answer) => {
            odd.extend(answer["perhaps wrong"].as_array().into_iter().flatten().filter_map(Value::as_str).map(String::from));
            failures(&answer)
        }
        Err(error) => vec![error],
    };
    wrong.extend(problems.into_iter().filter(|line| !line.starts_with("WARNING") && !line.starts_with("USER WARNING")));
    Ok((wrong, odd))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_names_keep_their_original_spelling() {
        assert_eq!(test_name("K.PLAY.JSON"), Some("K"));
        assert_eq!(test_name("sub/İ.play.json"), Some("sub/İ"));
        assert_eq!(test_name("test.json"), None);
    }

    #[test]
    fn a_step_does_one_thing() {
        assert!(known(&[json!({"wait": 10, "expect": "false"})]).unwrap_err().contains("wait and expect"));
        assert!(known(&[json!({"until": "a", "do": "b()"}), json!({"press": "a", "frames": 3}), json!({"drag": [0, 0], "to": [1, 1]})]).is_ok());
    }

    #[test]
    fn what_is_not_understood_is_said() {
        let wrong = |args: Value| understood("play", &args).unwrap_err();
        assert!(wrong(json!({"scene": "a"})).contains("takes no \"scene\", only: "));
        assert!(wrong(json!({"headless": "yes"})).contains("a boolean"));
        assert!(wrong(json!({"steps": [{"pres": "a"}]})).contains("\"pres\""));
        assert!(understood("play", &json!({"steps": [{"until": "a", "do": "b()", "most": 9}], "seed": 3, "look": false})).is_ok());
    }
}

#[test]
fn saved_tests_are_required_only_on_request() {
    let strict = json!({"require_tests": true});
    assert!(understood("check", &strict).is_ok());
    assert!(understood("check", &json!({"require_tests": "true"})).is_err());
    assert!(require_saved_tests(&strict, 0).is_err());
    assert!(require_saved_tests(&strict, 1).is_ok());
    assert!(require_saved_tests(&json!({}), 0).is_ok());
    assert!(require_saved_tests(&json!({"require_tests": false}), 0).is_ok());
}

#[test]
fn cooker_options_are_available_to_both_pi_tools() {
    let args = json!({"target":"pi5","max_texture":1024,"texture_format":"etc2_astc","chunk_size":512,"chunk_range":0,"impostor_px":15});
    for tool in ["build", "pi_check"] {
        understood(tool, &args).unwrap();
        assert!(understood(tool, &json!({"max_texture":1.25})).is_err());
    }
}

#[test]
fn validate_pi_presentation_before_export() {
    for kind in ["pi", "all"] {
        assert!(understood("build", &json!({"kind":kind,"frame_queue":2,"swapchain":2})).is_ok());
        assert!(understood("build", &json!({"kind":kind,"swapchain":5})).is_err());
    }
    assert!(understood("build", &json!({"kind":"app","frame_queue":2})).is_err());
    assert!(understood("pi_check", &json!({"frame_queue":3,"swapchain":4})).is_ok());
    for bad in [
        json!({"frame_queue":4}), json!({"swapchain":1}), json!({"frame_queue":null}),
        json!({"swapchain":2.5}), json!({"frame_queue":"2"}), json!({"swapchain":-1}),
        json!({"graphics":"keep","frame_queue":2}), json!({"gles":true,"swapchain":3}),
    ] {
        assert!(understood("pi_check", &bad).is_err(), "{bad}");
    }
}
