//! Makes a game with JavaScript rules into one web page file: the game, the engine and three.js in it. It opens by itself.
use super::{build, game};
use serde_json::{json, Map, Value};
use std::path::Path;

const ENGINE: &[u8] = include_bytes!(concat!(env!("OUT_DIR"), "/command.wasm"));
const STAGE: &str = include_str!(concat!(env!("OUT_DIR"), "/stage.js"));

/// Where a module's import leads, in names from the top: "game/a/b.js" and "../c.js" give "game/c.js".
fn lead(from: &str, to: &str) -> String {
    let mut parts: Vec<&str> = from.split('/').collect();
    parts.pop();
    for part in to.split('/') {
        match part {
            "." => {}
            ".." => drop(parts.pop()),
            part => parts.push(part),
        }
    }
    parts.join("/").replacen("script/", "engine/", 1)
}

/// The same module, its imports by full names, as the page's import map has them.
fn named(name: &str, text: &str) -> String {
    let mut out = String::new();
    let mut rest = text;
    while let Some(at) = rest.find("from").map(|at| at + 4).into_iter().chain(rest.find("import").map(|at| at + 6)).min() {
        let (before, after) = rest.split_at(at);
        out.push_str(before);
        rest = after;
        let space = rest.len() - rest.trim_start().len();
        let Some(quote) = rest[space..].chars().next().filter(|c| "'\"".contains(*c)) else { continue };
        let path = &rest[space + 1..];
        let Some(end) = path.find(quote).filter(|end| path[..*end].starts_with('.') && path[..*end].ends_with(".js")) else { continue };
        out.push_str(&format!(" {quote}{}{quote}", lead(name, &path[..end])));
        rest = &path[end + 1..];
    }
    out + rest
}

/// The web's name of a key of the engine's.
fn key(code: u64) -> Option<String> {
    Some(match code {
        32 => "Space".into(),
        48..=57 => format!("Digit{}", code - 48),
        65..=90 => format!("Key{}", char::from(code as u8)),
        4_194_305 => "Escape".into(),
        4_194_306 => "Tab".into(),
        4_194_309 => "Enter".into(),
        4_194_319 => "ArrowLeft".into(),
        4_194_320 => "ArrowUp".into(),
        4_194_321 => "ArrowRight".into(),
        4_194_322 => "ArrowDown".into(),
        4_194_325 => "ShiftLeft".into(),
        4_194_326 => "ControlLeft".into(),
        _ => return None,
    })
}

/// The actions of project.godot, by the web's keys: { KeyA: "left" }.
fn keys(settings: &str) -> Map<String, Value> {
    let mut found = Map::new();
    let input = settings.split("[input]").nth(1).unwrap_or("").split("\n[").next().unwrap_or("");
    let mut action = "";
    for line in input.lines() {
        if let Some((name, _)) = line.split_once('=').filter(|(name, _)| name.chars().all(|c| c.is_ascii_alphanumeric() || c == '_')) {
            action = name;
        }
        for part in line.split("keycode\":").skip(1) {
            let code = part.chars().take_while(char::is_ascii_digit).collect::<String>().parse().unwrap_or(0);
            if let Some(key) = key(code) {
                found.entry(key).or_insert_with(|| action.into());
            }
        }
    }
    for (key, way) in [("KeyA", "left"), ("KeyD", "right"), ("KeyW", "up"), ("KeyS", "down")] {
        if found.values().any(|name| name == way) {
            found.entry(key).or_insert_with(|| way.into());
        }
    }
    found
}

fn render(title: &str, modules: &str, engine: &str, scene: &str, about: &str) -> String {
    format!(include_str!("../../web/page.html"), title = title, modules = modules, engine = engine, scene = scene, about = about)
}

pub fn build(project: &Path) -> Result<Value, String> {
    let read = |name: &str| super::own::read_text(&project.join(name)).map_err(|error| format!("{name}: {error}"));
    if ENGINE.is_empty() || STAGE.is_empty() {
        return Err("this ces was built without web pages: run web/build.sh, then build.sh".into());
    }
    read("game.js").map_err(|_| "only a game with its rules in JavaScript (game.js) can be a web page".to_string())?;
    let scene: Value = read("scene.json").ok().map_or(Ok(json!({})), |text| serde_json::from_str(&text)).map_err(|error| format!("scene.json: {error}"))?;
    let mut modules = Map::new();
    let mut add = |name: &str, text: &str| {
        modules.insert(name.into(), format!("data:text/javascript;base64,{}", super::base64(named(name, text).as_bytes())).into());
    };
    add("web/stage.js", STAGE);
    for (name, text) in crate::script::OURS {
        if name != "engine/app.js" {
            add(name, text);
        }
    }
    let tests = project.join("tests");
    for (path, _) in game::all_files(project) {
        if game::ends(&path, &["js"]) && !path.starts_with(&tests) {
            let place = path.strip_prefix(project).unwrap_or(&path).display().to_string();
            add(&format!("game/{place}"), &read(&place)?);
        }
    }
    let name = build::setting(project, "application", "config/name").unwrap_or_else(|| "Game".into());
    let keys = keys(&read("project.godot")?);
    let tap = ["fire", "act", "jump"].iter().find(|name| keys.values().any(|known| known == *name));
    let plain = |value: &Value| value.to_string().replace('<', "\\u003c");
    let about = json!({"name": name, "keys": keys, "tap": tap});
    let page = render(&build::xml(&name), &plain(&json!({"imports": modules})), &super::base64(ENGINE), &plain(&scene), &plain(&about));
    let folder = project.join("build");
    let file = folder.join(format!("{}.html", name.chars().filter(|c| !"/:\\\"".contains(*c)).collect::<String>()));
    super::own::write(&folder.join(".gdignore"), "")?;
    super::own::write(&file, &page)?;
    Ok(json!({"page": file, "size": format!("{:.1} MB", page.len() as f64 / 1e6), "next": "open it in any browser, or put it on any web server", "problems": []}))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn template_words_in_game_data_are_literal() {
        let page = render("SCENE ENGINE", "ENGINE", "bytes", r#""ABOUT""#, "{}");
        assert!(page.contains("<title>SCENE ENGINE</title>"));
        assert!(page.contains(r#"play(rules, "ABOUT", {}, engine)"#));
    }
    #[test]
    fn imports_by_full_names() {
        assert_eq!(named("game/a/b.js", "import { x } from '../c.js';\nimport'./d.js';\nlet from = 'x';"), "import { x } from 'game/c.js';\nimport 'game/a/d.js';\nlet from = 'x';");
    }
    #[test]
    fn keys_of_a_project() {
        let found = keys("[input]\n\nleft={\"events\": [Object(InputEventKey,\"keycode\":4194319)]}\nfire={\"events\": [Object(InputEventKey,\"keycode\":32)]}\n\n[other]\nx=1");
        assert_eq!(json!(found), json!({"ArrowLeft": "left", "KeyA": "left", "Space": "fire"}));
    }
}
