//! What the engine has: every class, its properties, functions and signals, a line each (reference.txt, made by engine/reference.py).
const TEXT: &str = include_str!("reference.txt");
/// The studio's own classes, and how to use them: sections, each with the classes it is about in its heading.
const OWN_CLASSES: &str = include_str!("own.txt");
const GUIDE: &str = include_str!("guide.md");
const ARTIST: &str = include_str!("artist.md");
const GUIDES: [(&str, &str); 5] = [("CommandCraft", ARTIST), ("CommandScenery", ARTIST), ("CommandCharacters", include_str!("../anim/README.md")), ("CommandMinds", include_str!("../minds/README.md")), ("CommandPaths", include_str!("../paths/README.md"))];
/// Names of older Godots and of other engines, and today's.
const RENAMED: [(&str, &str); 28] = [("instance", "instantiate"), ("deg2rad", "deg_to_rad"), ("rad2deg", "rad_to_deg"), ("rand_range", "randf_range"),
    ("stepify", "snapped"), ("yield", "await"), ("export", "@export"), ("onready", "@onready"), ("KinematicBody2D", "CharacterBody2D"),
    ("KinematicBody", "CharacterBody3D"), ("Spatial", "Node3D"), ("Sprite", "Sprite2D"), ("RigidBody", "RigidBody3D"), ("Area", "Area3D"), ("Camera", "Camera3D"),
    ("MeshInstance", "MeshInstance3D"), ("Position2D", "Marker2D"), ("Particles2D", "GPUParticles2D"), ("CubeMesh", "BoxMesh"), ("Quat", "Quaternion"),
    ("PoolVector2Array", "PackedVector2Array"), ("PoolStringArray", "PackedStringArray"), ("SpatialMaterial", "StandardMaterial3D"), ("translation", "position"),
    ("empty", "is_empty"), ("move_and_slide_with_snap", "move_and_slide"), ("is_network_master", "is_multiplayer_authority"), ("OS.get_ticks_msec", "Time.get_ticks_msec")];

struct Class<'a> {
    name: &'a str,
    parent: &'a str,
    head: &'a str,
    rows: Vec<&'a str>,
}

static CLASSES: std::sync::LazyLock<Vec<Class<'static>>> = std::sync::LazyLock::new(|| {
    let mut found: Vec<Class> = Vec::new();
    for line in TEXT.lines().chain(OWN_CLASSES.lines()) {
        if line.trim().is_empty() { continue; } // Empty names could otherwise become their own parent.
        if let Some(row) = line.strip_prefix('\t') {
            if let Some(class) = found.last_mut() {
                class.rows.push(row);
            }
        } else {
            let heading = line.split(':').next().unwrap_or("");
            let (name, parent) = heading.split_once(" < ").unwrap_or((heading, ""));
            found.push(Class { name, parent, head: line, rows: Vec::new() });
        }
    }
    found
});

/// The name a line is about.
fn name(row: &str) -> &str {
    let row = row.strip_prefix("signal ").or_else(|| row.strip_prefix("enum ")).unwrap_or(row);
    &row[..row.find(|c: char| !c.is_alphanumeric() && c != '_').unwrap_or(row.len())]
}

/// How a class of the studio's is used.
fn guide(class: &str) -> Option<&'static str> {
    GUIDE.split("\n## ").skip(1).find(|part| part.lines().next().unwrap_or("").split(|c: char| !c.is_alphanumeric()).any(|word| word == class)).map(str::trim_end)
}

fn how(class: &str) -> Option<&'static str> {
    GUIDES.iter().find(|(name, _)| *name == class).map(|(_, text)| *text).or_else(|| guide(class))
}

/// How several classes are used, with spaces between; a class with all its own, one thing of a class or its parents, or the lines with these words.
pub fn find(about: &str) -> Result<String, String> {
    let about = about.trim().trim_end_matches("()");
    if about.is_empty() {
        return Err("say what: `about` is a class, Class.name, or words".into());
    }
    let class = |name: &str| CLASSES.iter().find(|class| class.name.eq_ignore_ascii_case(name));
    let parents = |first: &'static str| std::iter::successors(class(first), |one| class(one.parent)).collect::<Vec<_>>();
    let several: Vec<&str> = about.split([' ', ',']).filter(|word| !word.is_empty()).collect();
    if several.len() > 1 && several.iter().all(|one| class(one.split('.').next().unwrap_or("")).is_some()) {
        let mut told: Vec<String> = Vec::new();
        let mut all_of: Vec<(&str, String)> = Vec::new();
        for one in several {
            let text = match (class(one), how(class(one).map_or("", |class| class.name))) {
                (Some(one), Some(how)) => {
                    all_of.push((one.name, format!("{}\n{}", one.head, one.rows.join("\n"))));
                    how.into()
                }
                _ => find(one).unwrap_or_else(|wrong| wrong),
            };
            if !told.contains(&text) {
                told.push(text);
            }
        }
        // then all that each has, as far as there is room
        let mut room = 12_000_usize.saturating_sub(told.iter().map(String::len).sum());
        let mut left = Vec::new();
        for (one, text) in all_of {
            if text.len() > room {
                left.push(one);
            } else if !told.contains(&text) {
                room -= text.len();
                told.push(text);
            }
        }
        if !left.is_empty() {
            told.push(format!("(all that {} has: `lookup` it alone)", left.join(", or ")));
        }
        return Ok(told.join("\n\n"));
    }
    if let Some(one) = class(about) {
        let up: Vec<&str> = parents(one.name).iter().skip(1).map(|class| class.name).collect();
        let more = if up.is_empty() { String::new() } else { format!("\n(and all of {})", up.join(", ")) };
        let how = how(one.name).map_or(String::new(), |text| format!("{text}\n\n"));
        return Ok(cut(&format!("{how}{}\n{}{more}", one.head, one.rows.join("\n"))));
    }
    if let Some((of, thing)) = about.rsplit_once('.') {
        if let Some(one) = class(of) {
            let line = parents(one.name).into_iter().find_map(|class| class.rows.iter().find(|row| name(row) == thing).map(|row| format!("{}.{row}", class.name)));
            return line.ok_or_else(|| {
                let names = parents(one.name).into_iter().flat_map(|class| class.rows.iter().map(|row| name(row)));
                format!("{} has no {thing}{}", one.name, nearest(thing, names).map_or(String::new(), |better| format!("; did you mean {better}?")))
            });
        }
    }
    if about.split_whitespace().any(|word| ["art", "artist", "world", "worlds", "village", "scenery"].contains(&word.to_lowercase().as_str())) {
        return Ok(ARTIST.into());
    }
    let lower = about.to_lowercase();
    let words: Vec<_> = lower.split_whitespace().collect();
    let mut hits: Vec<(usize, String)> = Vec::new();
    for class in CLASSES.iter() {
        for (row, text) in std::iter::once((class.head, class.head.to_string())).chain(class.rows.iter().map(|row| (*row, format!("{}.{row}", class.name)))) {
            let low = text.to_lowercase();
            if words.iter().all(|word| low.contains(*word)) {
                let key = name(row).to_lowercase();
                let in_name = words.iter().filter(|word| key.contains(**word)).count();
                hits.push((words.len() - in_name, text));
            }
        }
    }
    hits.sort_by_key(|(far, text)| (*far, text.len()));
    let mut lines: Vec<String> = hits.into_iter().map(|(_, text)| text).take(30).collect();
    for part in GUIDE.split("\n## ").skip(1) {
        let name = part.lines().next().unwrap_or("").rsplit(": ").next().unwrap_or("");
        lines.extend(part.lines().filter(|line| { let low = line.to_lowercase(); words.iter().all(|word| low.contains(*word)) }).map(|line| format!("({name}) {}", line.trim())).take(2));
    }
    if lines.is_empty() { Err(format!("nothing about {about}")) } else { Ok(cut(&lines.join("\n"))) }
}

fn cut(text: &str) -> String {
    match text.char_indices().nth(12_000) {
        Some((at, _)) => format!("{}\n... more: ask for Class.name", &text[..at]),
        None => text.into(),
    }
}

/// A better name for one that a script error says does not exist.
pub fn meant(problem: &str) -> Option<String> {
    if problem.contains("Cannot get class") {
        let class = problem.split('\'').nth(1)?;
        return Some(format!(" | {class} is a script, or nothing: no node type for a .tscn. Make it in code: add_child({class}.new())"));
    }
    if problem.contains("Cannot infer the type of") || problem.contains("base object of type 'Dictionary'") {
        return None;
    }
    let says = ["not found in base", "Nonexistent function", "not declared", "Cannot find member", "Could not find type", "Invalid access to property", "Could not resolve"];
    if !says.iter().any(|text| problem.contains(text)) {
        return None;
    }
    // the first thing in quotation marks
    let mark = problem.find(['"', '\''])?;
    let wrong = problem[mark + 1..].split(['"', '\'', '(']).next().filter(|text| text.len() > 2)?;
    if let Some((_, better)) = RENAMED.iter().find(|(old, _)| *old == wrong) {
        return Some(format!(" | it is {better} here"));
    }
    let names = CLASSES.iter().flat_map(|class| class.rows.iter().map(|row| name(row)).chain(std::iter::once(class.name)));
    nearest(wrong, names).filter(|better| *better != wrong).map(|better| format!(" | did you mean {better}?"))
}

/// The right name, if nothing has this one.
pub fn better(wrong: &str) -> Option<&'static str> {
    let names = || CLASSES.iter().flat_map(|class| class.rows.iter().map(|row| name(row)).chain(std::iter::once(class.name)));
    if wrong.len() < 3 || names().any(|name| name == wrong) { None } else { nearest(wrong, names()) }
}

fn nearest<'a>(wrong: &str, names: impl Iterator<Item = &'a str>) -> Option<&'a str> {
    let plain = |text: &str| text.to_lowercase().replace('_', "");
    let goal = plain(wrong);
    let most = 1 + goal.len() / 8;
    names.filter(|name| name.len().abs_diff(wrong.len()) <= most + 2).map(|name| (distance(&goal, &plain(name)), name))
        .filter(|(far, _)| *far <= most).min_by_key(|(far, name)| (*far, name.starts_with('_'))).map(|(_, name)| name)
}

/// How many letters to change, add or take away.
fn distance(a: &str, b: &str) -> usize {
    let (a, b) = (a.as_bytes(), b.as_bytes());
    let mut row: Vec<usize> = (0..=b.len()).collect();
    for (i, x) in a.iter().enumerate() {
        let mut corner = row[0];
        row[0] = i + 1;
        for (j, y) in b.iter().enumerate() {
            let next = (corner + usize::from(x != y)).min(row[j] + 1).min(row[j + 1] + 1);
            corner = row[j + 1];
            row[j + 1] = next;
        }
    }
    row[b.len()]
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn classes_things_and_words() {
        assert!(find("node2d").unwrap().starts_with("Node2D < CanvasItem"));
        assert!(find("CharacterBody3D.add_child").unwrap().starts_with("Node.add_child(node: Node"));
        assert!(find("Node3D.lookat").unwrap_err().contains("did you mean look_at"));
        assert!(find("raycast 3d").unwrap().contains("RayCast3D"));
        assert!(find("bevel").unwrap().contains("(CommandModel"));
        let both = find("CommandLand CommandMinds").unwrap();
        assert!(both.contains("land.hills(") && both.contains("mind guard") && find("CommandMinds").unwrap().contains("CommandMinds < "));
        assert!(find("lerp").unwrap().contains("@GlobalScope"));
        assert!(find("zzqqx").is_err());
    }

    #[test]
    fn every_call_of_our_classes_is_there() {
        for (class, code) in [("CommandPhysics", include_str!("../../binding/command_physics.cpp")), ("CommandModel", include_str!("../../binding/command_model.cpp")), ("CommandGarage", include_str!("../../binding/command_garage.cpp")),
            ("CommandLand", include_str!("../../binding/command_land.cpp")), ("CommandPaths", include_str!("../../binding/command_paths.cpp")),
            ("CommandMinds", include_str!("../../binding/command_minds.cpp")), ("CommandCharacters", include_str!("../../binding/command_characters.cpp")),
            ("CommandCrowd", include_str!("../../graphics/world/native/crowd.cpp")), ("CommandMotion", include_str!("../../graphics/world/native/motion.cpp")),
            ("CommandFog", include_str!("../../graphics/world/native/fog.cpp")), ("CommandGround", include_str!("../../graphics/world/native/ground.cpp")),
            ("CommandIcons", include_str!("../../graphics/world/native/icons.cpp")), ("CommandPlantMaterial", include_str!("../../graphics/world/native/plants.cpp")),
            ("CommandSound", include_str!("../../binding/command_sound.cpp")), ("CommandSurface", include_str!("../../binding/command_surface.cpp")),
            ("CommandFlight", include_str!("../../binding/command_flight.cpp")),
            ("CommandCamera", include_str!("../../binding/command_camera.cpp")), ("CommandRubble", include_str!("../../binding/command_rubble.cpp")), ("CommandCar", include_str!("../../binding/command_car.cpp")),
            ("CommandWorldBuilder", include_str!("../../binding/command_world_builder.cpp")),
            ("CommandSoft", include_str!("../../binding/command_soft.cpp")), ("CommandMap", include_str!("../../binding/command_map.cpp")), ("CommandDetail", include_str!("../../binding/command_detail.cpp")), ("CommandEarth", include_str!("../../binding/command_earth.cpp")), ("CommandPlaces", include_str!("../../binding/command_places.cpp")), ("CommandPowers", include_str!("../../binding/command_powers.cpp")), ("CommandVoices", include_str!("../../binding/command_voices.cpp")), ("CommandTalk", include_str!("../../binding/command_talk.cpp")), ("CommandBattle", include_str!("../../binding/command_battle.cpp"))] {
            for rest in code.split("D_METHOD(\"").skip(1) {
                let call = rest.split('"').next().unwrap();
                let told = find(&format!("{class}.{call}")).unwrap();
                let names: Vec<&str> = rest.split(')').next().unwrap().split('"').skip(2).step_by(2).collect();
                assert!(told.starts_with(&format!("{class}.{call}(")), "{told}");
                assert!(names.iter().all(|name| told.contains(&format!("{name}:"))), "{told}: {names:?}");
            }
        }
        for rest in include_str!("../../graphics/effects/native/classes.cpp").split("register_class<").skip(1) {
            let class = rest.split('>').next().unwrap();
            assert!(find(class).unwrap().contains(&format!("{class} < ")), "{class}");
        }
        // and of the parts that are scripts, but what is for themselves (_)
        for (class, script) in crate::tools::parts::all() {
            assert!(script.lines().any(|line| line.trim() == format!("class_name {class}")), "{class}.gd has no class_name {class}");
            for line in script.lines() {
                let line = line.strip_prefix("static ").unwrap_or(line);
                let Some(call) = line.strip_prefix("func ").or_else(|| line.strip_prefix("signal ")).map(name).filter(|call| !call.starts_with('_')) else { continue };
                assert!(find(&format!("{class}.{call}")).is_ok(), "own.txt has no {class}.{call}");
            }
        }
        assert_eq!(meant("SCRIPT ERROR: Nonexistent function 'add_bx' in base 'CommandPhysics'").unwrap(), " | did you mean add_box?");
    }

    #[test]
    fn better_names() {
        assert_eq!(meant("SCRIPT ERROR: Parse Error: Function \"deg2rad()\" not found in base self.").unwrap(), " | it is deg_to_rad here");
        assert_eq!(meant("SCRIPT ERROR: Invalid call. Nonexistent function 'get_nod' in base 'Node2D (main.gd)'.").unwrap(), " | did you mean get_node?");
        assert!(meant("SCRIPT ERROR: Division by zero").is_none());
    }
}
