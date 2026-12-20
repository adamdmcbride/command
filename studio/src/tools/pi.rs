//! Games for a Raspberry Pi 5 (Linux arm64, drawn with Vulkan by Mesa's V3DV), and a check that runs one there.
//! What the Pi's GPU cannot do is handled here, in the game's files and settings: nothing in the engine knows any game.
use super::target::Target as AssetTarget;
use super::{build, game, none, own, pack, size, start};
use serde_json::{json, Value};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

/// The largest picture V3DV can hold (VkPhysicalDeviceLimits::maxImageDimension2D): a bigger one fails to be made.
pub const MOST_TEXTURE: u32 = 7680;
/// A picture whose smaller side is this many dots or more is made as ETC2 blocks for the Pi (smaller ones are interface art, kept as they were).
pub const ETC2_FROM: u32 = 256;
/// The outputs of a vertex shader that V3DV passes on to the fragment shader, in slots of four numbers (Godot's count: a `mat3` is 3).
const VARYINGS: u32 = 16;
/// What the engine's own shader takes of them first (its base_varying_index), by the renderer and the kind of shader: the Mobile renderer
/// takes 15 of 16 for a mesh and 9 for the canvas's drawing, so a mesh shader may have one `varying` of its own. The "one" renderer's lean core
/// packs the shader's own first.
fn engine_varyings(kind: &str, renderer: &str) -> u32 {
    match (kind, renderer) {
        ("spatial", "one") => 0,
        ("spatial", _) => 15,
        ("canvas_item", _) => 9,
        ("sky" | "particles", _) => 10,
        _ => 0,
    }
}

/// What a kind of machine can take of a shader: the numbers a target is held to (the Pi 5 first; the others are other numbers).
#[derive(Debug, PartialEq)]
#[allow(dead_code)] // (the other numbers are for the checks of other targets)
pub struct Target {
    pub name: &'static str,
    /// the most instructions a fragment shader may have, and whether it may spill registers
    pub instructions: u32,
    pub spills: bool,
    /// varying slots the GPU passes from vertex to fragment shader
    pub varyings: u32,
    /// whether shaders are made simpler (`lite`) and in half precision where that is safe (`half`)
    pub lite: bool,
}

pub fn target(name: &str) -> Option<Target> {
    match name {
        "pi5" => Some(Target { name: "pi5", instructions: 3000, spills: false, varyings: VARYINGS, lite: true }),
        _ => None,
    }
}

/// The same shader for a weak GPU: the light worked out at the corners, no highlights, the engine's simplest light (a shader with its
/// own light() or none that is lit is left alone), and half precision for the colours it passes on. Text in, text out.
pub fn lite(code: &str) -> String {
    if !code.contains("shader_type spatial") || code.contains("void light(") || code.contains("unshaded") {
        return code.to_string();
    }
    const MODES: [&str; 3] = ["vertex_lighting", "specular_disabled", "diffuse_lambert"];
    let own = |mode: &str| !(mode.starts_with("specular_") || mode.starts_with("diffuse_") || mode == "vertex_lighting");
    let made = if let Some(at) = code.find("render_mode") {
        let Some(end) = code[at..].find(';').map(|end| at + end) else { return code.to_string() };
        let mut modes: Vec<&str> = code[at + "render_mode".len()..end].split(',').map(str::trim).filter(|mode| !mode.is_empty() && own(mode)).collect();
        modes.extend(MODES);
        format!("{}render_mode {};{}", &code[..at], modes.join(", "), &code[end + 1..])
    } else if let Some(at) = code.find("shader_type spatial") {
        let Some(end) = code[at..].find(';').map(|end| at + end + 1) else { return code.to_string() };
        format!("{}\nrender_mode {};{}", &code[..end], MODES.join(", "), &code[end..])
    } else {
        return code.to_string();
    };
    half(&made)
}

/// `varying`s that carry colours and texture coordinates in half precision (a colour has no use for more; positions and directions keep theirs).
pub fn half(code: &str) -> String {
    const SAFE: [&str; 8] = ["color", "colour", "uv", "tint", "fade", "glow", "flash", "alpha"];
    code.lines().map(|line| {
        let words: Vec<&str> = line.split_whitespace().collect();
        let Some(at) = words.iter().position(|word| *word == "varying") else { return line.to_string() };
        let mut rest = at + 1;
        while words.get(rest).is_some_and(|word| ["flat", "smooth"].contains(word)) {
            rest += 1;
        }
        let (Some(kind), Some(name)) = (words.get(rest), words.get(rest + 1)) else { return line.to_string() };
        let name = name.trim_end_matches(';').to_lowercase();
        if ["float", "vec2", "vec3", "vec4"].contains(kind) && SAFE.iter().any(|word| name.contains(word)) && !name.contains("pos") {
            // (before the type, after the qualifiers)
            let spot = line.find(kind).unwrap_or(0);
            return format!("{}mediump {}", &line[..spot], &line[spot..]);
        }
        line.to_string()
    }).collect::<Vec<_>>().join("\n") + if code.ends_with('\n') { "\n" } else { "" }
}

/// What the Pi is asked to draw: Vulkan's V3DV has a fraction of a desktop GPU, so the picture is smaller and has fewer things in it.
#[derive(Debug, PartialEq)]
pub struct Profile {
    /// The 3D picture's size against the screen's (2/3 to 1 at 1080p).
    pub scale: f64,
    /// off, low or medium
    pub shadows: String,
    /// one (the engine's own that fits Vulkan 1.0's limits, and the Pi's) or mobile (Godot's Mobile renderer, which has few varyings)
    pub renderer: String,
    /// off or low: ambient occlusion, indirect light, glow's quality and the rest of what a screen's worth of a second pass costs
    pub effects: String,
    /// make the game's own shaders simpler (`lite`) for the target
    pub lite: bool,
    /// vertex (the light worked out at the corners, Lambert: for every material, the engine's own too) or pixel
    pub shading: String,
    frame_queue: Option<u64>,
    swapchain: Option<u64>,
    pub assets: AssetTarget,
}

impl Profile {
    /// From a build's arguments, which may name each; `graphics: "keep"` is none at all (None).
    pub fn from(args: &Value) -> Result<Option<Profile>, String> {
        if args.get("graphics").is_some_and(|g| g != "pi" && g != "keep") {
            return Err("graphics must be pi or keep".into());
        }
        if args.get("renderer").is_some_and(|r| r != "one" && r != "mobile") {
            return Err("Pi 5 requires Vulkan with renderer one or mobile".into());
        }
        let scale = match args.get("scale") {
            None => 1.0,
            Some(value) => value.as_f64().filter(|v| (720.0 / 1080.0..=1.0).contains(v))
                .ok_or("Pi world scale must be 2/3 to 1 at 1080p")?,
        };
        let count = |key: &str, max: u64| {
            args.get(key).map(|v| {
                v.as_u64().filter(|n| (2..=max).contains(n))
                    .ok_or_else(|| format!("{key} must be an integer from 2 to {max}"))
            }).transpose()
        };
        let frame_queue = count("frame_queue", 3)?;
        let swapchain = count("swapchain", 4)?;
        if (frame_queue.is_some() || swapchain.is_some()) && (args["graphics"] == "keep" || args["gles"] == true) {
            return Err("frame_queue and swapchain require the Pi Vulkan profile".into());
        }
        if args["graphics"].as_str() == Some("keep") {
            if ["target", "texture_format", "max_texture", "chunk_size", "chunk_range", "impostor_px"].iter().any(|k| args.get(*k).is_some()) {
                return Err("graphics keep cannot apply asset overrides".into());
            }
            if args["renderer"] == "mobile" {
                return Err("graphics keep requires the default one renderer on Pi 5".into());
            }
            return Ok(None);
        }
        let pick = |key: &str, ones: &[&str], at: &str| -> Result<String, String> {
            let one = args[key].as_str().unwrap_or(at);
            if ones.contains(&one) { Ok(one.to_string()) } else { Err(format!("{key} is one of {}, not {one}", ones.join(", "))) }
        };
        let mut assets = AssetTarget::from(args, "pi5")?;
        if let Some(legacy) = args.get("textures") {
            if args.get("texture_format").is_some() {
                return Err("choose textures or texture_format".into());
            }
            assets.texture_format = match legacy.as_str() {
                Some("keep") => {
                    if args.get("max_texture").is_none() { assets.max_texture = MOST_TEXTURE; }
                    "none"
                },
                Some("etc2") => "etc2_astc",
                _ => return Err("textures must be keep or etc2".into()),
            };
        }
        assets.max_texture = match assets.max_texture {
            0 => MOST_TEXTURE,
            n => n.min(MOST_TEXTURE),
        };
        Ok(Some(Profile { frame_queue, swapchain, renderer: pick("renderer", &["one", "mobile"], "one")?, scale, shadows: pick("shadows", &["off", "low", "medium"], "low")?, lite: pick("shaders", &["lite", "keep"], "lite")? == "lite", assets, shading: pick("shading", &["vertex", "pixel"], "vertex")?, effects: pick("effects", &["off", "low"], "low")? }))
    }

    /// The text of an override.cfg: settings that are the game's own anywhere else, and lower for the Pi.
    pub fn cfg(&self) -> String {
        let mut text = route_cfg(&self.renderer);
        let mut set = |key: &str, value: String| text.push_str(&format!("{key}={value}\n"));
        // the first frame waits until every shader and pipeline asked for is made, with the game's time stopped
        set("shader_compiler/warmup/enabled", "true".into());
        set("scaling_3d/mode", "0".into());
        set("scaling_3d/scale", format!("{:.2}", self.scale));
        set("anti_aliasing/quality/msaa_3d", "0".into());
        set("anti_aliasing/quality/msaa_2d", "0".into());
        set("anti_aliasing/quality/screen_space_aa", "0".into());
        let (directional, positional, filter) = match self.shadows.as_str() {
            "off" => (512, 512, 0),
            "low" => (1024, 1024, 0),
            _ => (2048, 2048, 1),
        };
        set("lights_and_shadows/directional_shadow/size", directional.to_string());
        set("lights_and_shadows/positional_shadow/atlas_size", positional.to_string());
        set("lights_and_shadows/directional_shadow/soft_shadow_filter_quality", filter.to_string());
        set("lights_and_shadows/positional_shadow/soft_shadow_filter_quality", filter.to_string());
        if self.shadows == "off" {
            set("lights_and_shadows/positional_shadow/atlas_16_bits", "true".into());
        }
        // a Pi's GPU has little to spare for filtering a texture's far side
        set("textures/default_filters/anisotropic_filtering_level", "0".into());
        let steps = if self.effects == "off" { "0" } else { "1" };
        set("environment/ssao/quality", steps.into());
        set("environment/ssil/quality", steps.into());
        set("environment/screen_space_reflection/roughness_quality", "0".into());
        set("environment/subsurface_scattering/subsurface_scattering_quality", "0".into());
        set("environment/volumetric_fog/volume_size", "16".into());
        set("environment/volumetric_fog/volume_depth", "16".into());
        set("environment/glow/upscale_mode", "0".into());
        // what is read of the shadow map and the sky is held to what a tile GPU's memory bears: 16-bit shadow depth, no occlusion terms
        set("lights_and_shadows/directional_shadow/16_bits", "true".into());
        set("lights_and_shadows/positional_shadow/atlas_16_bits", "true".into());
        set("lights_and_shadows/multi_bounce_occlusion/enabled", "false".into());
        set("reflections/specular_occlusion/enabled", "false".into());
        // (a model's triangles change to its coarser ones at 2 dots of difference: every vertex is run again to bin it, in every pass)
        set("mesh_lod/lod_change/threshold_pixels", "2.0".into());
        if self.shading == "vertex" {
            // the engine's own material shaders as the game's `lite` ones: light at the corners, Lambert (the fork's clustered shader reads both)
            set("shading/overrides/force_vertex_shading", "true".into());
            set("shading/overrides/force_lambert_over_burley", "true".into());
        }
        if let Some(n) = self.frame_queue {
            set("rendering_device/vsync/frame_queue_size", n.to_string());
        }
        if let Some(n) = self.swapchain {
            set("rendering_device/vsync/swapchain_image_count", n.to_string());
        }
        text.push_str(&self.assets.rendering());
        text.push_str(&self.assets.section());
        text.push_str("\n[command]\n\n");
        if self.lite {
            // (the studio's own shaders read this: command/shaders/lite)
            text.push_str("shaders/lite=true\n");
        }
        // the studio's effects: real lights, ground marks, the share of rain and snow, and no effect that reads the screen; the governor's
        // timestamp queries around each pass (jobs the Pi's driver makes the processor wait for) are left out
        text.push_str("limits/lamps=4\nlimits/scars=256\nlimits/weather=0.4\nlimits/screen_reads=false\nsteady/gpu_time=false\ndetail/plain=true\n");
        text
    }
}

/// A picture's width and height from its header, for the kinds the engine loads: png, jpeg and webp.
pub fn image_size(path: &Path) -> Option<(u32, u32)> {
    use std::io::Read;
    let mut head = Vec::new();
    // jpeg's size comes after other things: a megabyte is enough for those that are not mad
    own::file(path).ok()?.take(1 << 20).read_to_end(&mut head).ok()?;
    sized(&head)
}

fn sized(bytes: &[u8]) -> Option<(u32, u32)> {
    let be = |at: usize| Some(u32::from_be_bytes(bytes.get(at..at + 4)?.try_into().ok()?));
    let le24 = |at: usize| Some(u32::from_le_bytes([*bytes.get(at)?, *bytes.get(at + 1)?, *bytes.get(at + 2)?, 0]));
    if bytes.starts_with(b"\x89PNG") {
        return Some((be(16)?, be(20)?));
    }
    if bytes.starts_with(&[0xFF, 0xD8]) {
        let mut at = 2;
        while at + 9 < bytes.len() {
            if bytes[at] != 0xFF {
                at += 1;
                continue;
            }
            let marker = bytes[at + 1];
            if marker == 0xFF || marker == 0x01 || (0xD0..=0xD8).contains(&marker) {
                at += if marker == 0xFF { 1 } else { 2 };
                continue;
            }
            if (0xC0..=0xCF).contains(&marker) && ![0xC4, 0xC8, 0xCC].contains(&marker) {
                let high = u16::from_be_bytes([bytes[at + 5], bytes[at + 6]]) as u32;
                let wide = u16::from_be_bytes([bytes[at + 7], bytes[at + 8]]) as u32;
                return Some((wide, high));
            }
            at += 2 + u16::from_be_bytes([bytes[at + 2], bytes[at + 3]]) as usize;
        }
        return None;
    }
    if bytes.starts_with(b"RIFF") && bytes.get(8..12) == Some(b"WEBP") {
        return match bytes.get(12..16)? {
            b"VP8X" => Some((le24(24)? + 1, le24(27)? + 1)),
            b"VP8L" => {
                let bits = u32::from_le_bytes(bytes.get(21..25)?.try_into().ok()?);
                Some(((bits & 0x3FFF) + 1, ((bits >> 14) & 0x3FFF) + 1))
            }
            b"VP8 " => Some((u16::from_le_bytes(bytes.get(26..28)?.try_into().ok()?) as u32 & 0x3FFF, u16::from_le_bytes(bytes.get(28..30)?.try_into().ok()?) as u32 & 0x3FFF)),
            _ => None,
        };
    }
    None
}

/// Inspect each source header only once. Keep narrow UI art lossless.
fn picture_plan(project: &Path, cap: u32, gpu: bool) -> (Vec<String>, Vec<String>) {
    let mut remade = Vec::new();
    let mut limited = Vec::new();
    for (path, _) in game::all_files(project) {
        if !game::ends(&path, &["png", "jpg", "jpeg", "webp"]) || path.starts_with(project.join("tests")) || game::as_it_is(project, &path) {
            continue;
        }
        let Some((w, h)) = image_size(&path) else { continue };
        let resize = w.max(h) > cap;
        if resize || (gpu && w.min(h) >= ETC2_FROM) {
            let place = path.strip_prefix(project).unwrap_or(&path).display().to_string();
            if resize { limited.push(format!("{place}: {w}x{h}")); }
            remade.push(place);
        }
    }
    (remade, limited)
}

/// How many slots a shader's `varying`s take (and of which kind of shader): `varying vec3 a, b;` is two, a `mat3` three, an array its length times.
pub fn varying_numbers(source: &str) -> (String, u32) {
    let mut kind = String::new();
    let mut total = 0;
    for line in source.lines() {
        let line = line.split("//").next().unwrap_or("").trim();
        if let Some(rest) = line.strip_prefix("shader_type ") {
            kind = rest.trim_end_matches(';').trim().to_string();
        }
        let mut words = line.split_whitespace().peekable();
        while words.peek().is_some_and(|word| ["flat", "smooth"].contains(word)) {
            words.next();
        }
        if words.next() != Some("varying") {
            continue;
        }
        // Godot places interpolation after "varying", before precision.
        // The bundled grass shader defines HALF as mediump or empty.
        while matches!(words.peek(), Some(&("flat" | "smooth" | "lowp" | "mediump" | "highp" | "HALF"))) {
            words.next();
        }
        let rest: Vec<&str> = words.collect();
        let Some((&what, names)) = rest.split_first() else { continue };
        let each = match what.trim_end_matches(';') {
            "float" | "int" | "uint" | "bool" | "vec2" | "ivec2" | "uvec2" | "bvec2" | "vec3" | "ivec3" | "uvec3" | "bvec3" | "vec4" | "ivec4" | "uvec4" | "bvec4" => 1,
            "mat2" => 2,
            "mat3" => 3,
            "mat4" => 4,
            _ => continue,
        };
        for name in names.join(" ").trim_end_matches(';').split(',').filter(|name| !name.trim().is_empty()) {
            let count = name.split_once('[').and_then(|(_, rest)| rest.split(']').next()?.trim().parse::<u32>().ok()).unwrap_or(1);
            total += each * count;
        }
    }
    (kind, total)
}

/// What a game's shaders pass between a vertex and a fragment shader, against what the Pi's GPU takes.
pub fn varyings(project: &Path, renderer: &str) -> Vec<String> {
    let mut wrong = Vec::new();
    for (path, _) in game::all_files(project).into_iter().filter(|(path, _)| game::ends(path, &["gdshader"]) && !path.starts_with(project.join("tests"))) {
        let (kind, own) = varying_numbers(&own::read_text(&path).unwrap_or_default());
        let first = engine_varyings(&kind, renderer);
        let all = first + own;
        let name = path.strip_prefix(project).unwrap_or(&path).display();
        if all > VARYINGS {
            wrong.push(format!("ERROR: {name} has {own} varying slots of its own and the {renderer} renderer takes {first} first, over the {VARYINGS} the Pi's GPU passes from vertex to fragment shader (\"Too many varyings\" when it loads): use fewer `varying`s, or compute the value in the fragment shader{}",
                if renderer == "one" { "" } else { "; or build with renderer \"one\", which leaves more" }));
        } else if all + 2 > VARYINGS {
            wrong.push(format!("WARNING: {name} uses {all} of the {VARYINGS} varying slots the Pi's GPU has ({own} its own, {first} the {renderer} renderer's): near the limit"));
        }
    }
    wrong
}

/// What in one file's text breaks the single pass a tile GPU draws a picture in, or turns early depth testing off (the Pi's V3D 7.1 stores
/// and reloads the whole frame when a shader reads the screen or the depth half way, and runs every hidden pixel of a shader that has a
/// `discard`): Command's godot/foundation/tile_pass_v1.gd, read from files instead of a running scene. `name`: the file, `text`: what is in it.
pub fn tile_notes(name: &str, text: &str, renderer: &str) -> Vec<String> {
    let mut notes = Vec::new();
    let is_shader = text.contains("shader_type ");
    if is_shader {
        let code: String = text.lines().map(|line| line.split("//").next().unwrap_or("")).collect::<Vec<_>>().join("\n");
        let sky = code.contains("shader_type sky");
        for (word, what) in [("hint_screen_texture", "the screen"), ("hint_depth_texture", "the depth"), ("hint_normal_roughness_texture", "every normal")] {
            if code.contains(word) {
                notes.push(format!("WARNING: {name} reads {what} (`{word}`): the Pi's GPU draws the picture in tiles held on the chip, and has to write out everything drawn so far and read it back to give a shader that; use fog, shading or an alpha in the shader itself"));
            }
        }
        let discards = code.matches("discard").count();
        if discards > 0 && !sky && code.contains("shader_type spatial") {
            notes.push(format!("WARNING: {name} has `discard`: on the Pi's GPU that turns early depth testing off for what it draws (every hidden pixel is shaded first); use alpha blending, or keep cut-outs to few and small ones"));
        }
        if sky && (code.contains("for (") || code.contains("for(")) {
            notes.push(format!("WARNING: {name} is a sky shader with a loop: the sky is drawn every frame and again for the light of the sky, 7 shader variants of it, each as large as the loop makes it (the Pi spills registers over a few thousand instructions)"));
        }
    }
    for (flag, what) in [("glow_enabled", "reads the picture back in several sizes"), ("ssao_enabled", "needs the depth and normals first"), ("ssil_enabled", "needs the last picture"), ("ssr_enabled", "needs the picture and normals"),
        ("sdfgi_enabled", "does compute work every frame"), ("volumetric_fog_enabled", "does compute work every frame"), ("adjustment_enabled", "is one more pass over the picture")] {
        let set = text.lines().any(|line| {
            let line = line.split(['#', ';']).next().unwrap_or("");
            line.contains(flag) && line.contains('=') && !line.contains("false") && !line.contains("==")
        });
        if set {
            notes.push(if renderer == "one" {
                format!("NOTE: {name} sets `{flag}`: the one renderer's lean core leaves it out on the Pi (the picture differs from other machines' by it)")
            } else {
                format!("WARNING: {name} sets `{flag}`, which {what}: on the Pi's GPU that splits the picture into more passes")
            });
        }
    }
    if text.contains("CompositorEffect") {
        notes.push(format!("NOTE: {name} has a CompositorEffect: the one renderer leaves compositor effects out"));
    }
    notes
}

/// The surfaces a game's scripts ask for by name, as far as the script says them in plain numbers: `CommandSurface.make("stone")` or
/// `CommandSurface.make("planks", Color(0.6, 0.4, 0.2))` (name, colour with alpha 0 for the surface's own). Those are baked as ETC2 for the Pi; one
/// asked for by a variable is made when the game runs.
pub fn surface_calls(code: &str) -> Vec<(String, [f64; 4])> {
    let mut found = Vec::new();
    for part in code.split("CommandSurface.make(").skip(1) {
        let Some(rest) = part.trim_start().strip_prefix('"') else { continue };
        let Some((name, rest)) = rest.split_once('"') else { continue };
        let rest = rest.trim_start();
        let color = if let Some(after) = rest.strip_prefix(',') {
            let Some(after) = after.trim_start().strip_prefix("Color(") else { continue };
            let Some((numbers, tail)) = after.split_once(')') else { continue };
            if !tail.trim_start().starts_with(')') {
                continue;
            }
            let values: Vec<f64> = numbers.split(',').filter_map(|one| one.trim().parse().ok()).collect();
            if values.len() < 3 || values.len() != numbers.split(',').count() {
                continue;
            }
            [values[0], values[1], values[2], values.get(3).copied().unwrap_or(1.0)]
        } else if rest.starts_with(')') {
            [0.0; 4]
        } else {
            continue;
        };
        if !found.iter().any(|(old, at)| old == name && *at == color) {
            found.push((name.to_string(), color));
        }
    }
    found
}

// Match CommandMap::land exactly. The colour's alpha selects the material's
// original colour, but all four channels contribute to the runtime cache key.
fn surface_jobs(project: &Path, folder: &Path, etc2: bool) -> Vec<Value> {
    let mut jobs = Vec::new();
    let mut add = |name: &str, color: [f64; 4], worn: f64| {
        let job = json!({"name":name, "color":color, "worn":worn, "seed":1, "side":1024, "folder":folder, "etc2":etc2});
        if !jobs.contains(&job) {
            jobs.push(job);
        }
    };
    for (path, _) in game::all_files(project) {
        if path.starts_with(project.join("tests")) {
            continue;
        }
        if path.file_name().is_some_and(|s| s == "world.json") {
            let Ok(world) = serde_json::from_slice::<Value>(&own::read(&path).unwrap_or_default()) else { continue };
            if world["schema"] == "command.world.v1" {
                if let Some(names) = world["surfaces"].as_array().filter(|a| a.len() == 4) {
                    for name in names.iter().filter_map(Value::as_str) {
                        add(name, [1., 1., 1., 0.], 0.5);
                    }
                }
            }
        } else if etc2 && game::ends(&path, &["gd"]) {
            for (name, color) in surface_calls(&own::read_text(&path).unwrap_or_default()) {
                add(&name, color, 0.3);
            }
        }
    }
    jobs
}

/// The notes of `tile_notes` for a game's shaders, scenes and scripts.
pub fn tile_pass(project: &Path, renderer: &str) -> Vec<String> {
    let mut all = Vec::new();
    for (path, _) in game::all_files(project).into_iter().filter(|(path, _)| game::ends(path, &["gdshader", "gd", "tscn", "tres"]) && !path.starts_with(project.join("tests"))) {
        let name = path.strip_prefix(project).unwrap_or(&path).display().to_string();
        all.extend(tile_notes(&name, &own::read_text(&path).unwrap_or_default(), renderer));
    }
    all
}

// Even graphics=keep must select the requested backend. Mesa owns the cache on
// this route because loading the engine pipeline cache crashed V3DV on restart.
pub(super) fn route_cfg(method: &str) -> String {
    format!(r#"; made by ces build pi
[rendering]
renderer/rendering_method="{method}"
rendering_device/driver.linuxbsd="vulkan"
rendering_device/fallback_to_opengl3=false
rendering_device/pipeline_cache/enable=false
"#)
}

fn launcher(name: &str, method: &str) -> String {
    include_str!("pi-play.sh").replace("@GAME@", name).replace("@METHOD@", method)
}

fn cache_key(log: &str) -> Result<&str, String> {
    if let Some(error) = log.lines().find(|line| line.starts_with("ERROR: Pi 5")) {
        return Err(error.into());
    }
    let key = log.lines().find(|line| line.starts_with("Pi Vulkan ")).and_then(|line| line.split_once(" cache="))
        .map(|(_, key)| key).filter(|key| key.len() == 64 && key.bytes().all(|b| b.is_ascii_hexdigit()));
    if !log.lines().any(|line| line.starts_with("Vulkan ") && line.contains("V3D 7.1.")) {
        return Err("Pi 5 game did not report Vulkan on V3D 7.1. Check run.log".into());
    }
    key.ok_or_else(|| "Missing Pi 5 Vulkan cache identity in run.log".into())
}

/// A game for the Pi: a folder with its program and pack, and a tar of it. Its pictures are kept to what the GPU holds, and its
/// settings are the Pi's profile.
pub fn build(project: &Path, args: &Value) -> Result<Value, String> {
    build_from(project, args, &program()?)
}

fn program() -> Result<PathBuf, String> {
    super::linux_program(&super::kit_root(), "pi")?.ok_or_else(|| none("pi"))
}

pub(super) fn build_from(project: &Path, args: &Value, program: &Path) -> Result<Value, String> {
    export(project, args, program).map(|built| built.report)
}

struct PiExport {
    report: Value,
    archive: std::fs::File,
}

fn handoff(tar: &Path, report: Value) -> Result<PiExport, String> {
    // Keep the private archive open across Bench cleanup. The displayed path
    // includes a size label and the published copy can change independently.
    let archive = own::file(tar).map_err(|error| format!("{}: {error}", tar.display()))?;
    Ok(PiExport { report, archive })
}

fn export(project: &Path, args: &Value, program: &Path) -> Result<PiExport, String> {
    let profile = Profile::from(args)?;
    let (folder, bench, end, mut problems) = start(project, "pi")?;
    let out = bench.path("out");
    let name: String = build::name(project).chars().filter(|c| c.is_ascii_alphanumeric() || "-_ ".contains(*c)).collect::<String>().trim().replace(' ', "-");
    let name = if name.is_empty() { "game".to_string() } else { name };
    let cap = profile.as_ref().map_or(MOST_TEXTURE, |one| one.assets.max_texture);
    let format = match profile.as_ref().map(|one| one.assets.texture_format) {
        Some("etc2_astc") => "etc2",
        Some("s3tc_bptc") => "s3tc",
        _ => "",
    };
    let (remade, limited) = picture_plan(project, cap, !format.is_empty());
    if !remade.is_empty() {
        problems.extend(game::import_at_most(project, &folder, &remade, cap, format, ETC2_FROM)?);
    }
    problems.extend(varyings(project, profile.as_ref().map_or("one", |one| one.renderer.as_str())));
    problems.extend(tile_pass(project, profile.as_ref().map_or("one", |one| one.renderer.as_str())));
    let game_folder = out.join(&name);
    let profiles = super::stage_linux(program, &game_folder.join(&name), &end.join(&name).join(&name), "a76")?;
    // the game's own shaders, made simpler for the Pi, take the place of the originals in the pack (the files are as they were)
    let mut simpler: Vec<(String, PathBuf)> = Vec::new();
    if profile.as_ref().is_some_and(|one| one.lite) {
        for (path, _) in game::all_files(project).into_iter().filter(|(path, _)| game::ends(path, &["gdshader"]) && !path.starts_with(project.join("tests"))) {
            let code = own::read_text(&path).unwrap_or_default();
            let made = lite(&code);
            if made != code {
                let place = path.strip_prefix(project).unwrap_or(&path).display().to_string();
                let file = bench.path(&format!("lite-{}", simpler.len()));
                own::write(&file, &made)?;
                simpler.push((place, file));
            }
        }
    }
    // A private folder prevents old ETC2 output leaking into a lossless build.
    let scratch = own::Bench::in_folder(&folder)?;
    let baked = scratch.path("surfaces");
    let wanted = surface_jobs(project, &baked, format == "etc2");
    let mut baked_files: Vec<(String, PathBuf)> = Vec::new();
    if !wanted.is_empty() {
        let (ok, said) = game::job(project, &folder, &json!({"surfaces": wanted}))?;
        if !ok {
            return Err(format!("Pi surface bake failed: {}", said.join("\n")));
        }
        problems.extend(said.into_iter().filter(|line| line.starts_with("ERROR")));
        // The engine checks every write. Two colour literals can have the
        // same 8-bit HTML colour and therefore the same runtime file name.
        for name in own::list(&baked).map_err(|e| e.to_string())? {
            baked_files.push((format!(".command_surfaces/{}", name.to_string_lossy()), baked.join(name)));
        }
        if baked_files.is_empty() {
            return Err("Pi surface bake produced no textures".into());
        }
    }
    let mut more: Vec<(&str, PathBuf)> = simpler.iter().map(|(place, file)| (place.as_str(), file.clone())).collect();
    more.extend(baked_files.iter().map(|(place, file)| (place.as_str(), file.clone())));
    pack(project, &folder, &game_folder.join(format!("{name}.pck")), &more, &mut problems)?;
    let prebaked = game::prebake(project, &folder, &game_folder.join("prebaked"))?;
    // what Mesa compiled for this game on a Pi (pi_check makes it) goes with it: the first start then has nothing to compile
    let baked = end.join(&name).join("mesa-cache");
    if baked.is_dir() {
        own::copy_all(&baked, &game_folder.join("mesa-cache"))?;
    }
    // beside the program, not in the pack: that one the engine reads there (an override.cfg inside a pack was not read on the Pi)
    let method = profile.as_ref().map_or("one", |p| p.renderer.as_str());
    own::write(&game_folder.join("override.cfg"), profile.as_ref().map_or_else(|| route_cfg(method), Profile::cfg))?;
    own::write(&game_folder.join("play.sh"), launcher(&name, method))?;
    // The tar is what pi_check and the player receive. Set modes before archiving.
    for file in [game_folder.join(&name), game_folder.join("play.sh")] {
        own::make_runnable(&file)?;
    }
    profiles.check(&game_folder.join(&name))?;
    let tar = out.join(format!("{name}.tar.gz"));
    let mut tool = Command::new("tar");
    tool.args(["--no-xattrs", "-czf"]).arg(&tar).arg("-C").arg(&out).arg(&name);
    tool.env("COPYFILE_DISABLE", "1");
    if !tool.status().map_err(|error| format!("tar: {error}"))?.success() {
        return Err("tar could not pack the game".into());
    }
    // (made executable where it was made: a tar keeps it)
    own::copy_all(&out, &end)?;
    let now = end.join(&name);
    profiles.check(&now.join(&name))?;
    handoff(&tar, json!({"folder": now, "tar": format!("{} ({})", end.join(format!("{name}.tar.gz")).display(), size(&tar)), "name": name,
        "pi profile": profile.as_ref().map_or(json!("Vulkan one, game quality settings kept"), |one| json!({"renderer": one.renderer, "scale": one.scale, "shadows": one.shadows, "effects": one.effects, "assets": one.assets.describe()})),
        "prebaked": prebaked, "surfaces baked": baked_files.len(), "pictures reimported": remade.len(),
        "pictures made smaller": limited, "shaders made simpler": simpler.iter().map(|(place, _)| place.clone()).collect::<Vec<_>>(), "problems": problems}))
}

/// One fragment or vertex shader of Mesa's `V3D_DEBUG=shaderdb`.
#[derive(Debug, PartialEq, Clone)]
pub struct Shader {
    pub stage: String,
    pub instructions: u32,
    pub threads: u32,
    pub spills: u32,
    pub fills: u32,
}

/// The shaders of a run's output, by the lines Mesa's V3D driver writes:
/// `MESA-SHADER-FRAGMENT shader: 2830 inst, 4 threads, 0 loops, 12 uniforms, 3 max-temps, 0:0 spills:fills, ...`
pub fn shaders(text: &str) -> Vec<Shader> {
    let mut list = Vec::new();
    for line in text.lines() {
        let Some((head, rest)) = line.split_once(" shader: ") else { continue };
        // (MESA_SHADER_FRAGMENT in what Mesa writes now; MESA-SHADER-FRAGMENT before)
        let Some(stage) = head.rsplit(['_', '-']).next().filter(|_| head.contains("MESA_SHADER") || head.contains("MESA-SHADER")) else { continue };
        let number = |word: &str| rest.split(',').find_map(|part| part.trim().strip_suffix(word)?.trim().parse::<u32>().ok());
        let Some(instructions) = number(" inst") else { continue };
        let (spills, fills) = rest.split(',').find_map(|part| part.trim().strip_suffix(" spills:fills")?.split_once(':')).and_then(|(a, b)| Some((a.trim().parse().ok()?, b.trim().parse().ok()?))).unwrap_or((0, 0));
        list.push(Shader { stage: stage.to_lowercase(), instructions, threads: number(" threads").unwrap_or(0), spills, fills });
    }
    list
}

/// The frame times of `--print-fps` lines (`Project FPS: 42 (23.81 mspf)`), milliseconds, one a second.
pub fn frame_times(text: &str) -> Vec<f64> {
    text.lines().filter_map(|line| {
        let rest = line.strip_prefix("Project FPS:")?;
        rest.split('(').nth(1)?.split_whitespace().next()?.parse().ok()
    }).collect()
}

/// What a run of a game on the Pi found, as text and numbers; the budget's warnings come with it.
pub fn report(text: &str, budget: u32, wanted: usize) -> Value {
    let mut times = frame_times(text);
    // (the first seconds are the game starting, and its shaders being made)
    let start = if times.len() > 3 { 3 } else { 0 };
    let used = &mut times[start..];
    let mean = (!used.is_empty()).then(|| used.iter().sum::<f64>() / used.len() as f64);
    let worst = used.iter().copied().reduce(f64::max);
    used.sort_unstable_by(f64::total_cmp);
    let median = used.get(used.len() / 2).copied();
    let all = shaders(text);
    let mut largest: Vec<_> = all.iter().filter(|one| one.stage == "fragment").collect();
    largest.sort_by_key(|one| std::cmp::Reverse(one.instructions));
    let mut warnings = Vec::new();
    let over = largest.iter().filter(|one| one.instructions > budget).count();
    if over > 0 {
        warnings.push(format!("WARNING: {over} fragment shaders are over {budget} instructions (the largest {}): the Pi's GPU is bound by its pixels, which is what makes Vulkan slow there", largest[0].instructions));
    }
    let spilling = all.iter().filter(|one| one.spills > 0 || one.fills > 0).count();
    if spilling > 0 {
        warnings.push(format!("WARNING: {spilling} shaders spill registers to memory (spills:fills over 0): each is much slower than its size says"));
    }
    if let Some(mean) = median {
        if mean > 16.7 {
            warnings.push(format!("WARNING: {mean:.1} ms a frame is under 60 frames a second (16.7 ms)"));
        }
    }
    if used.is_empty() {
        warnings.push("WARNING: the game printed no frame times (did it start? see the log)".into());
    }
    let row = |one: &Shader| json!(format!("{} instructions, {} threads, spills:fills {}:{}", one.instructions, one.threads, one.spills, one.fills));
    json!({
        "frame ms": median.map(|one| (one * 100.0).round() / 100.0), "mean frame ms": mean.map(|mean| (mean * 100.0).round() / 100.0), "worst second ms": worst.map(|worst| (worst * 100.0).round() / 100.0),
        "seconds measured": used.len(), "shaders": all.len(), "fragment shaders": largest.len(),
        "largest fragment shaders": largest.iter().copied().take(wanted).map(row).collect::<Vec<_>>(), "budget": format!("{budget} instructions, no spills"),
        "warnings": warnings,
    })
}

/// What the Pi's address is: the argument, `COMMAND_PI`, or the one the studio's maker uses.
fn host(args: &Value) -> String {
    args["host"].as_str().map(str::to_string).or_else(|| std::env::var("COMMAND_PI").ok()).unwrap_or_else(|| "pi5-command".into())
}

fn word(text: &str) -> bool {
    !text.is_empty() && text.chars().all(|c| c.is_ascii_alphanumeric() || "-_.@".contains(c))
}

/// Makes the game for the Pi, runs it there for `seconds` and tells its frame time and its largest shaders. Holds the game lock
/// the Pi's own launcher holds, so that two games are not timed at once.
pub fn check(project: &Path, args: &Value) -> Result<Value, String> {
    let host = host(args);
    if !word(&host) {
        return Err(format!("{host} is not a place ssh can reach"));
    }
    let seconds = args["seconds"].as_u64().unwrap_or(20).clamp(5, 300);
    let most = seconds + 240; // (the warm-up of a game with much to compile takes a minute)
    let budget = args["budget"].as_u64().unwrap_or(target("pi5").map_or(3000, |one| one.instructions as u64)).min(1_000_000) as u32;
    let gles = args["gles"].as_bool() == Some(true);
    let driver = if gles { "opengl3" } else { "vulkan" };
    let PiExport { report: made, archive } = export(project, args, &program()?)?;
    let name = made["name"].as_str().ok_or("no name")?.to_string();
    // The explicit comparison runs the binary directly and never bakes a Vulkan cache.
    let way = if gles { format!("./{name} --rendering-method gl_compatibility --rendering-driver opengl3") } else { "./play.sh".into() };
    // the game's files go in, and its run comes out, in the Pi's ~/studio-pi
    let put = Command::new("ssh").args(["-o", "BatchMode=yes", &host, &format!("rm -rf ~/studio-pi/{name} && mkdir -p ~/studio-pi/{name} && tar -xzf - -C ~/studio-pi/{name}")])
        .stdin(archive).output().map_err(|error| format!("ssh: {error}"))?;
    if !put.status.success() {
        return Err(format!("could not put the game on {host}: {}", String::from_utf8_lossy(&put.stderr).trim()));
    }
    // Two runs of one way: the first as the game is just installed (no pipeline cache of its own, none of Mesa's), the second as the next
    // time it is played. Each runs until it has printed the seconds' worth of frame times (the first come late: shaders are made as they
    // are first needed), or `most` seconds. It waits for the Pi's other games (the lock, and any Godot running); what it stops is
    // the process it started.
    let wanted = seconds + 3;
    let run_once = |fresh: bool, shaderdb: bool| -> Result<(String, bool), String> {
        let script = format!(
            "set -u; D=~/studio-pi/{name}/{name}; L=\"${{XDG_RUNTIME_DIR:-/run/user/$(id -u)}}/command-game.lock\"; \
             [ -S /tmp/.X11-unix/X0 ] || {{ mkdir -p ~/.local/state/command-os; touch ~/.local/state/command-os/show-game-once; sudo systemctl start command-hdmi-x11; sleep 6; }}; \
             {clean} cd $D && flock -w 600 \"$L\" sh -c 'env DISPLAY=:0 XAUTHORITY=/run/command-hdmi/Xauthority XDG_DATA_HOME=$HOME/studio-pi/{name}/data MESA_SHADER_CACHE_DIR=$HOME/studio-pi/{name}/mesa {debug} \
             timeout {limit} stdbuf -oL -eL {way} --disable-vsync --print-fps --report-slow-frames 20 > ../run.log 2>&1 & P=$!; T=0; \
             while kill -0 $P 2>/dev/null && [ $T -lt {most} ] && [ $(awk \"/Warm-up done/{{w=1;next}} w&&/Project FPS/{{c++}} END{{print c+0}}\" ../run.log) -lt {wanted} ]; do sleep 1; T=$((T+1)); done; \
             kill $P 2>/dev/null; sleep 1; kill -9 $P 2>/dev/null; echo \"ran $T s\" >> ../run.log'; \
             grep -E '^Pi Vulkan |^Vulkan |^ERROR: Pi 5' ../run.log; \
             grep -E 'inst,|Project FPS|Slow frame|ERROR|WARNING|ran |OpenGL|One mode|Warm-up' ../run.log | tail -n 4000",
            clean = if fresh { format!("rm -rf ~/studio-pi/{name}/data ~/studio-pi/{name}/mesa;") } else { String::new() },
            debug = if shaderdb { "V3D_DEBUG=shaderdb" } else { "" }, limit = most + 20);
        // The script is put on the Pi and run through the bench's fair queue (~/bench-q.sh: one at a time, in turn, then the game lock) when it has one.
        let mut put = Command::new("ssh").args(["-o", "BatchMode=yes", &host, &format!("mkdir -p ~/studio-pi/{name} && cat > ~/studio-pi/{name}/runner.sh")])
            .stdin(Stdio::piped()).stdout(Stdio::null()).spawn().map_err(|error| format!("ssh: {error}"))?;
        if let Some(mut pipe) = put.stdin.take() {
            use std::io::Write;
            pipe.write_all(script.as_bytes()).map_err(|error| error.to_string())?;
        }
        let sent = put.wait_with_output().map_err(|error| format!("ssh: {error}"))?;
        if !sent.status.success() {
            return Err("could not put the run's script on the Pi".into());
        }
        let go = format!("if [ -x ~/bench-q.sh ]; then ~/bench-q.sh bash ~/studio-pi/{name}/runner.sh; else bash ~/studio-pi/{name}/runner.sh; fi");
        let run = Command::new("ssh").args(["-o", "BatchMode=yes", &host, &go]).stdin(Stdio::null()).output().map_err(|error| format!("ssh: {error}"))?;
        let log = String::from_utf8_lossy(&run.stdout).into_owned();
        if !gles {
            cache_key(&log)?;
        }
        Ok((log, run.status.success()))
    };
    // (the run that reads the shaders' sizes does not keep Mesa's cache: V3D_DEBUG=shaderdb leaves it empty, so it is its own run)
    let (text, good) = run_once(true, true)?;
    let mut value = report(&text, budget, 8);
    let (first, _) = run_once(true, false)?;
    value["first run, as installed"] = frames(&first);
    value["warm-up in the first run"] = json!(first.lines().find(|line| line.starts_with("Warm-up done")).unwrap_or("none"));
    // what Mesa compiled in that run is kept for the game (build/pi/NAME/mesa-cache), so that the next `build` ships it
    if !gles && args["bake"].as_bool() != Some(false) {
        let key = cache_key(&first)?;
        let bake = Command::new("ssh").args(["-o", "BatchMode=yes", &host, &format!("tar -czf - -C ~/studio-pi/{name}/mesa/{key} .")]).output().map_err(|error| format!("ssh: {error}"))?;
        let place = project.join("build/pi").join(&name).join("mesa-cache").join(key);
        if bake.status.success() && !bake.stdout.is_empty() {
            let bench = own::Bench::new()?;
            let file = bench.path("mesa.tar.gz");
            own::write(&file, &bake.stdout)?;
            own::remove(&place)?;
            own::make_folder(&place)?;
            let done = Command::new("tar").arg("-xzf").arg(&file).arg("-C").arg(&place).status().map_err(|error| format!("tar: {error}"))?;
            value["baked shaders"] = json!(if done.success() { format!("{} ({:.1} MB), shipped by the next build", place.display(), bake.stdout.len() as f64 / 1e6) } else { "tar could not unpack them".to_string() });
        }
    }
    if args["second"].as_bool() != Some(false) {
        let (again, _) = run_once(false, false)?;
        value["second run"] = frames(&again);
    }
    value["host"] = json!(host);
    value["driver"] = json!(driver);
    if args["strict"].as_bool() == Some(true) && value["warnings"].as_array().is_some_and(|rows| rows.iter().any(|row| row.as_str().is_some_and(|text| text.contains("instructions") || text.contains("spill")))) {
        return Err(format!("over the Pi's shader budget:\n{}", value["warnings"].as_array().map_or(String::new(), |rows| rows.iter().filter_map(Value::as_str).collect::<Vec<_>>().join("\n"))));
    }
    value["log"] = json!(format!("{host}:studio-pi/{name}/run.log"));
    value["problems"] = made["problems"].clone();
    let lines: Vec<&str> = text.lines().filter(|line| line.contains("ERROR") || line.starts_with("ran ") || line.contains("One mode") || line.contains("Warm-up")).take(6).collect();
    value["game's errors, renderer and time"] = json!(lines);
    if !good && text.is_empty() {
        if let Some(list) = value["warnings"].as_array_mut() {
            list.push(json!("WARNING: ssh gave nothing: is the Pi on?"));
        }
    }
    Ok(value)
}

/// The slow frames of a run, after the engine said its warm-up was done (before that, behind its loading screen, nothing counts):
/// how many were over 33 ms, the worst one, and the worst second.
pub fn frames(text: &str) -> Value {
    let after = text.lines().find_map(|line| line.strip_prefix("Warm-up done at ")?.split(" s").next()?.parse::<f64>().ok()).unwrap_or(0.0);
    let slow: Vec<(f64, f64)> = text.lines().filter_map(|line| {
        let rest = line.strip_prefix("Slow frame ")?;
        // (with no warm-up, the first frames are the game starting)
        if after == 0.0 && rest.split(' ').next()?.parse::<u32>().ok()? <= 20 {
            return None;
        }
        let at = rest.split(" at ").nth(1)?.split(" s").next()?.parse::<f64>().ok()?;
        let ms = rest.split(": ").nth(1)?.split(" ms").next()?.parse::<f64>().ok()?;
        Some((at, ms))
    }).filter(|(at, _)| *at > after).collect();
    let times = frame_times(text);
    let worst_second = times.iter().skip(3).copied().fold(0.0, f64::max);
    json!({"worst frame ms": slow.iter().map(|one| one.1).fold(0.0, f64::max), "frames over 33 ms": slow.iter().filter(|one| one.1 > 33.0).count(),
        "frames over 20 ms": slow.len(), "worst second ms (average of its frames)": worst_second, "median frame ms": report(text, 3000, 0)["frame ms"], "warm-up done at s": after})
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn transfer_uses_private_archive_after_bench_cleanup() {
        use std::io::Read;
        let output = own::Bench::new().unwrap();
        let published = output.path("Demo (copy)/build/pi/Demo.tar.gz");
        own::write(&output.path("Demo"), "unrelated prefix").unwrap();
        let display = format!("{} (0.1 MB)", published.display());
        let mut built = {
            let bench = own::Bench::new().unwrap();
            let tar = bench.path("Demo.tar.gz");
            own::write(&tar, "archive bytes").unwrap();
            own::copy(&tar, &published).unwrap();
            handoff(&tar, json!({"tar": display})).unwrap()
        };
        own::write(&published, "replacement").unwrap();
        assert_eq!(built.report["tar"], display);
        let mut bytes = Vec::new();
        built.archive.read_to_end(&mut bytes).unwrap();
        assert_eq!(bytes, b"archive bytes");
    }

    #[test]
    fn pi5_launcher_checks_the_device_before_starting_and_keys_only_its_cache() {
        use std::os::unix::fs::PermissionsExt;
        let tmp = own::Bench::new().unwrap();
        let file = |path: &str, text: &str| {
            own::write(&tmp.path(path), text).unwrap();
            std::fs::set_permissions(tmp.path(path), std::fs::Permissions::from_mode(0o755)).unwrap();
        };
        file("play.sh", &launcher("Game", "one"));
        file("Game", "#!/bin/sh\necho \"$@\"; echo \"$MESA_SHADER_CACHE_DIR\"; echo 'Vulkan 1.4 - V3D 7.1.10.2'\n");
        std::os::unix::fs::symlink("/usr/bin/dirname", tmp.path("dirname")).unwrap();
        let missing = Command::new("./play.sh").current_dir(tmp.path("")).env("PATH", tmp.path("")).output().unwrap();
        assert!(!missing.status.success() && String::from_utf8_lossy(&missing.stderr).contains("Install vulkan-tools"));
        file("vulkaninfo", "#!/bin/sh\nprintf '%s\\n' \"$SUMMARY\"; exit \"$RC\"\n");
        let valid = "vendorID = 0x14e4\ndeviceName = V3D 7.1.10.2\ndriverName = V3DV Mesa\ndriverInfo = Mesa 27.0.0-devel (git-123)";
        let run = |summary: &str, rc: &str, args: &[&str]| {
            let out = Command::new("./play.sh").current_dir(tmp.path("")).args(args)
                .env("PATH", format!("{}:/usr/bin:/bin:/sbin", tmp.path("").display()))
                .env("SUMMARY", summary).env("RC", rc).env("MESA_SHADER_CACHE_DIR", tmp.path("cache")).output().unwrap();
            let log = String::from_utf8(out.stdout).unwrap();
            if !out.status.success() {
                assert!(log.is_empty(), "{log}");
                assert!(String::from_utf8_lossy(&out.stderr).contains("ERROR: Pi 5"), "{:?}", out.stderr);
                return None;
            }
            Some(log)
        };
        for bad in ["".into(), valid.replace("7.1", "4.2"), valid.replace("V3DV Mesa", "llvmpipe"),
                    valid.replace("14e4", "1234"), valid.replace("driverInfo", "other"), format!("{valid}\n{valid}")] {
            assert!(run(&bad, "0", &[]).is_none());
        }
        assert!(run(valid, "1", &[]).is_none());
        for arg in ["--rendering-driver", "--rendering-method=mobile", "--headless", "--gpu-index"] {
            assert!(run(valid, "0", &[arg]).is_none());
        }
        assert!(!tmp.path("cache").exists());
        let first = run(valid, "0", &[]).unwrap();
        assert!(first.contains("--rendering-driver vulkan --rendering-method one --\n"));
        let key = cache_key(&first).unwrap();
        assert!(first.contains(&format!("/cache/{key}\n")));
        assert!(cache_key(&first.replace("V3D 7.1", "llvmpipe")).is_err());
        assert!(cache_key(&first.replace(key, "../bad")).is_err());
        let bench = run(valid, "0", &["--disable-vsync", "--print-fps", "--report-slow-frames", "20"]).unwrap();
        assert_eq!(cache_key(&bench).unwrap(), key);
        let next = run(&valid.replace("git-123", "git-456"), "0", &["--", "--headless"]).unwrap();
        assert!(next.contains("one -- --headless"));
        assert_ne!(cache_key(&next).unwrap(), key);
        assert!(tmp.path(&format!("cache/{key}")).is_dir());
    }


    #[test]
    fn shaderdb_lines_are_read() {
        let text = "MESA_SHADER_FRAGMENT shader: 2830 inst, 4 threads, 0 loops, 12 uniforms, 3 max-temps, 0:0 spills:fills, 0 sfu-stalls, 10345 inst-and-stalls, 24 nops\n\
            MESA-SHADER-FRAGMENT shader: 13800 inst, 1 threads, 2 loops, 30 uniforms, 60 max-temps, 212:340 spills:fills, 0 sfu-stalls, 20000 inst-and-stalls, 9 nops\n\
            MESA-SHADER-VERTEX shader: 90 inst, 2 threads, 0 loops, 1 uniforms, 3 max-temps, 0:0 spills:fills\nProject FPS: 20 (50.00 mspf)\nProject FPS: 20 (50.00 mspf)\nProject FPS: 20 (50.00 mspf)\nProject FPS: 20 (50.00 mspf)\nProject FPS: 10 (100.00 mspf)\n";
        let list = shaders(text);
        assert_eq!(list.len(), 3);
        assert_eq!(list[1], Shader { stage: "fragment".into(), instructions: 13800, threads: 1, spills: 212, fills: 340 });
        let value = report(text, 3000, 5);
        assert_eq!(value["frame ms"], json!(100.0));
        assert_eq!(value["largest fragment shaders"][0], json!("13800 instructions, 1 threads, spills:fills 212:340"));
        assert_eq!(value["warnings"].as_array().unwrap().len(), 3);
        assert_eq!(frame_times(text), vec![50.0, 50.0, 50.0, 50.0, 100.0]);
    }

    #[test]
    fn slow_frames_count_only_after_the_warm_up() {
        let text = "Slow frame 1 at 30.00 s: 14000.0 ms (pipelines: surface 5)\nWarm-up done at 52.00 s (9 frames)\nSlow frame 5 at 51.90 s: 90.0 ms\nSlow frame 900 at 60.00 s: 34.0 ms\nSlow frame 901 at 60.10 s: 21.0 ms\n";
        let value = frames(text);
        assert_eq!(value["frames over 33 ms"], json!(1));
        assert_eq!(value["frames over 20 ms"], json!(2));
        assert_eq!(value["worst frame ms"], json!(34.0));
    }

    #[test]
    fn shaders_are_made_simpler_for_a_weak_gpu() {
        let code = "shader_type spatial;\nrender_mode cull_disabled, specular_schlick_ggx;\nvarying vec3 tint_a;\nvarying vec3 rest_at;\nvoid fragment() { ALBEDO = tint_a; }\n";
        let made = lite(code);
        assert!(made.contains("render_mode cull_disabled, vertex_lighting, specular_disabled, diffuse_lambert;"), "{made}");
        assert!(made.contains("varying mediump vec3 tint_a;") && made.contains("varying vec3 rest_at;"), "{made}");
        assert_eq!(lite("shader_type spatial;\nvoid light() {}\n"), "shader_type spatial;\nvoid light() {}\n");
        assert_eq!(lite("shader_type canvas_item;\n"), "shader_type canvas_item;\n");
        assert!(lite("shader_type spatial;\nvoid fragment() {}").contains("\nrender_mode vertex_lighting"));
        assert_eq!(target("pi5").map(|one| one.instructions), Some(3000));
    }

    #[test]
    fn a_good_run_has_no_warnings() {
        let text = "MESA-SHADER-FRAGMENT shader: 900 inst, 4 threads, 0 loops, 1 uniforms, 3 max-temps, 0:0 spills:fills\nProject FPS: 60 (16.67 mspf)\nProject FPS: 60 (16.67 mspf)\nProject FPS: 60 (16.67 mspf)\n";
        assert!(report(text, 3000, 5)["warnings"].as_array().unwrap().is_empty());
    }

    #[test]
    fn what_breaks_a_tile_pass_is_found() {
        let shader = "shader_type spatial;\nuniform sampler2D screen : hint_screen_texture;\nuniform sampler2D deep : hint_depth_texture; // not hint_normal_roughness_texture\nvoid fragment() { if (ALPHA < 0.1) { discard; } }\n";
        let notes = tile_notes("a.gdshader", shader, "one");
        assert_eq!(notes.len(), 3, "{notes:?}");
        assert!(notes.iter().any(|note| note.contains("hint_screen_texture")) && notes.iter().any(|note| note.contains("discard")) && !notes.iter().any(|note| note.contains("normal_roughness")));
        assert!(tile_notes("b.gdshader", "shader_type spatial;\nvoid fragment() { ALBEDO = vec3(1.0); }\n", "one").is_empty());
        assert_eq!(tile_notes("s.gdshader", "shader_type sky;\nvoid sky() { for (int i = 0; i < 5; i++) { COLOR += vec3(0.1); } }\n", "one").len(), 1);
        let env = tile_notes("main.gd", "env.glow_enabled = true\nenv.ssao_enabled = false\n", "one");
        assert_eq!(env.len(), 1);
        assert!(env[0].starts_with("NOTE") && tile_notes("main.gd", "env.glow_enabled = true\n", "mobile")[0].starts_with("WARNING"));
    }

    #[test]
    fn world_surfaces_match_the_native_map_and_keep_the_original_texels() {
        let root = own::Bench::new().unwrap();
        let scene = r#"{"schema":"command.world.v1","surfaces":["stone","dirt","stone","snow"]}"#;
        for path in ["worlds/one/world.json", "worlds/two/world.json"] {
            own::write(&root.path(path), scene).unwrap();
        }
        own::write(&root.path("worlds/one/.gdignore"), "").unwrap();
        own::write(&root.path("tests/world.json"), scene.replace("stone", "grass")).unwrap();
        own::write(&root.path("foreign/world.json"), scene.replace("command.", "other.").replace("stone", "grass")).unwrap();
        own::write(&root.path("sample.gd"), r#"CommandSurface.make("stone")"#).unwrap();
        let jobs = |etc| surface_jobs(&root.path(""), Path::new("out"), etc);
        let plain = jobs(false);
        assert_eq!(plain.len(), 3);
        assert_eq!(plain[0], json!({"name":"stone","color":[1.0,1.0,1.0,0.0],"worn":0.5,"seed":1,"side":1024,"folder":"out","etc2":false}));
        let compressed = jobs(true);
        assert_eq!(compressed.len(), 4);
        assert!(compressed.iter().all(|j| j["etc2"] == true));
        assert!(compressed.iter().any(|j| j["worn"] == 0.3));
    }

    #[test]
    fn surfaces_asked_for_in_plain_numbers_are_found() {
        let code = "a = CommandSurface.make(\"stone\")\nb = CommandSurface.make(\"planks\", Color(0.6, 0.4, 0.2))\nc = CommandSurface.make(kind, color)\nd = CommandSurface.make(\"stone\")\ne = CommandSurface.make(\"sand\", c)";
        let found = surface_calls(code);
        assert_eq!(found, vec![("stone".to_string(), [0.0; 4]), ("planks".to_string(), [0.6, 0.4, 0.2, 1.0])]);
    }

    #[test]
    fn the_pi_numbers_are_commands() {
        // Command's godot/foundation/shader_targets_v1.json is the table; this is its copy for the studio (skipped where only the studio is checked out)
        let file = Path::new(env!("CARGO_MANIFEST_DIR")).join("../godot/foundation/shader_targets_v1.json");
        let Ok(text) = std::fs::read_to_string(file) else { return };
        let table: Value = serde_json::from_str(&text).unwrap();
        let one = target("pi5").unwrap();
        assert_eq!(table["pi5"]["instructions"], json!(one.instructions));
        assert_eq!(table["pi5"]["spills"], json!(one.spills));
        assert_eq!(table["pi5"]["varyings"], json!(one.varyings));
        assert_eq!(table["pi5"]["lite"], json!(one.lite));
    }

    #[test]
    fn terrain_shaders_fit_mobile_on_v3d() {
        // The project scanner only sees shader files. These are embedded in the player.
        for (name, source) in [
            ("earth", include_str!("../../binding/command_earth.cpp")),
            ("detail", include_str!("../../binding/command_detail.cpp")),
        ] {
            let (_, used) = varying_numbers(source);
            assert!(engine_varyings("spatial", "mobile") + used <= VARYINGS, "{name} uses {used} extra slots");
        }
    }

    #[test]
    fn embedded_materials_need_the_one_renderer_on_v3d() {
        // Both folders feed graphics/embed.py. Count source declarations
        // across all branches, including mutually exclusive water variants.
        // The final packed GPU layout still needs a device test.
        let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("graphics");
        let world = [
            ("blip", 2), ("finish", 4), ("ghost", 2), ("grass", 5), ("ground", 2), ("icon", 2), ("model", 4),
            ("outline", 1), ("plant", 2), ("puff", 0), ("ring", 1), ("under", 0), ("veil", 0), ("water", 5),
        ];
        let effects = [
            ("debris", 2), ("fall", 3), ("flame", 6), ("ground", 0), ("haze", 4), ("line", 5),
            ("orb", 8), ("scar", 7), ("shield", 9), ("sprite", 6), ("trail", 4),
        ];
        for (folder, expected) in [("world/native/shaders", &world[..]), ("effects/shaders", &effects[..])] {
            let mut remaining: std::collections::BTreeMap<_, _> = expected.iter().copied().collect();
            for file in std::fs::read_dir(root.join(folder)).unwrap() {
                let path = file.unwrap().path();
                if path.extension().is_none_or(|ext| ext != "gdshader") { continue; }
                let text = std::fs::read_to_string(&path).unwrap();
                let (kind, used) = varying_numbers(&text);
                assert_eq!(kind, "spatial", "{}", path.display());
                assert!(engine_varyings(&kind, "one") + used <= VARYINGS, "{} uses {used} slots", path.display());
                let name = path.file_stem().unwrap().to_str().unwrap();
                assert_eq!(remaining.remove(name), Some(used), "{}", path.display());
            }
            assert!(remaining.is_empty(), "{folder} missing {remaining:?}");
        }
        let (_, finish) = varying_numbers(include_str!("../../graphics/world/native/shaders/finish.gdshader"));
        assert!(engine_varyings("spatial", "mobile") + finish > VARYINGS);
    }

    #[test]
    fn varyings_are_counted() {
        let (kind, all) = varying_numbers("shader_type spatial;\nvarying vec3 a, b;\nflat varying mat3 m; // x\nvarying float w[4];\nvoid vertex() {}\n");
        assert_eq!((kind.as_str(), all), ("spatial", 2 + 3 + 4));
        assert_eq!(varying_numbers("varying flat mediump vec3 a[4];\nvarying smooth highp mat3 b;").1, 7);
    }

    #[test]
    fn sizes_come_from_headers() {
        let mut png = b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR".to_vec();
        png.extend(8192u32.to_be_bytes());
        png.extend(4096u32.to_be_bytes());
        assert_eq!(sized(&png), Some((8192, 4096)));
        let jpeg = [0xFF, 0xD8, 0xFF, 0xE0, 0, 4, 0, 0, 0xFF, 0xC0, 0, 11, 8, 0x10, 0, 0x20, 0, 3, 0, 0, 0];
        assert_eq!(sized(&jpeg), Some((0x2000, 0x1000)));
    }

    #[test]
    fn presentation_settings_are_independent_and_opt_in() {
        let config = |args: Value| Profile::from(&args).unwrap().unwrap().cfg();
        let original = config(json!({}));
        assert!(!original.contains("rendering_device/vsync/"));
        for (args, line) in [
            (json!({"frame_queue":3}), "rendering_device/vsync/frame_queue_size=3"),
            (json!({"swapchain":4}), "rendering_device/vsync/swapchain_image_count=4"),
        ] {
            let cfg = config(args);
            assert!(cfg.split('[').find(|s| s.starts_with("rendering]")).unwrap().lines().any(|l| l == line));
            assert_eq!(cfg.replacen(&format!("{line}\n"), "", 1), original);
        }
    }

    #[test]
    fn the_profile_is_asked_for_and_checked() {
        let default = Profile::from(&json!({})).unwrap().unwrap().cfg();
        assert!(default.contains("renderer/rendering_method=\"one\""));
        assert!(default.contains("scaling_3d/scale=1.00"));
        assert!(default.contains("rendering_device/fallback_to_opengl3=false"));
        assert!(default.contains("rendering_device/pipeline_cache/enable=false"));
        assert!(Profile::from(&json!({"renderer": "gles"})).is_err());
        assert!(Profile::from(&json!({"renderer": false})).is_err());
        assert!(Profile::from(&json!({"graphics": "unknown"})).is_err());
        assert!(Profile::from(&json!({"graphics": "keep", "renderer": "mobile"})).is_err());
        assert!(Profile::from(&json!({"renderer": "mobile"})).unwrap().unwrap().cfg().contains("method=\"mobile\""));
        assert!(Profile::from(&json!({"graphics": "keep"})).unwrap().is_none());
        assert!(Profile::from(&json!({"scale": 2.0})).is_err());
        assert!(Profile::from(&json!({"shadows": "huge"})).is_err());
        assert!(Profile::from(&json!({"scale": 0.5})).is_err());
        let cfg = Profile::from(&json!({"scale": 720.0 / 1080.0, "shadows": "off", "effects": "off"})).unwrap().unwrap().cfg();
        assert!(cfg.contains("scaling_3d/scale=0.67") && cfg.contains("environment/ssao/quality=0") && cfg.contains("directional_shadow/size=512"));
    }
}

#[cfg(test)]
mod cooker {
    use super::*;

    #[test]
    fn profile_preserves_quality_and_asset_limits() {
        let pi = |args: Value| Profile::from(&args).unwrap().unwrap();
        let default = pi(json!({}));
        assert_eq!(default.assets.max_texture, 2048);
        assert!(default.lite && default.shading == "vertex");
        let cfg = default.cfg();
        assert!(cfg.contains("textures/vram_compression/import_etc2_astc=true"));
        assert!(cfg.contains("[board_assets]") && cfg.contains("[command]") && cfg.contains("shaders/lite=true"));
        let other = pi(json!({"target":"windows","chunk_size":256,"chunk_range":3000,"impostor_px":12}));
        assert_eq!(other.assets.max_texture, MOST_TEXTURE);
        assert!(other.cfg().contains("import_s3tc_bptc=true"));
        assert!(other.cfg().contains("chunk_size=256.0\nchunk_range=3000.0\nimpostor_px=12.0"));
        let keep = pi(json!({"textures":"keep"}));
        assert_eq!((keep.assets.texture_format, keep.assets.max_texture), ("none", MOST_TEXTURE));
        assert_eq!(pi(json!({"max_texture":0})).assets.max_texture, MOST_TEXTURE);
        for bad in [json!({"scale":0.66}), json!({"scale":"0.5"}), json!({"max_texture":1.5}), json!({"max_texture":-1}),
            json!({"texture_format":"none","textures":"etc2"}), json!({"graphics":"keep","target":"pi5"}), json!({"target":false}), json!({"chunk_size":63}), json!({"impostor_px":0})] {
            assert!(Profile::from(&bad).is_err(), "{bad}");
        }
    }

    #[test]
    fn single_pass_keeps_narrow_art_and_caps_large_pictures() {
        let bench = own::Bench::new().unwrap();
        let root = bench.path("");
        let png = |name: &str, w: u32, h: u32| {
            let mut header = vec![0u8; 24];
            header[..4].copy_from_slice(b"\x89PNG");
            header[16..20].copy_from_slice(&w.to_be_bytes());
            header[20..24].copy_from_slice(&h.to_be_bytes());
            own::write(&root.join(name), header).unwrap();
        };
        png("a.png", 256, 256);
        png("b.png", 2048, 255);
        png("c.png", 2049, 512);
        png("d.png", 100, 9000);
        png("tests/skip.png", 9000, 9000);
        let (all, limited) = picture_plan(&root, 2048, true);
        assert_eq!(all, ["a.png", "c.png", "d.png"]);
        assert_eq!(limited, ["c.png: 2049x512", "d.png: 100x9000"]);
        assert_eq!(picture_plan(&root, 2048, false).0, ["c.png", "d.png"]);
        assert_eq!(picture_plan(&root, 64, true).0.len(), 4);
    }
}
