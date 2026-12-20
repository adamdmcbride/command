//! Builds Box3D, lists the core's calls for scripts, and puts in what web pages are made of.
use std::path::{Path, PathBuf};
use std::process::{Child, Command};

fn main() {
    let out = PathBuf::from(std::env::var_os("OUT_DIR").unwrap());
    calls(&out);
    parts(&out);
    box3d(&out);
    // web/build.sh makes these; without them, everything but making pages works
    for name in ["command.wasm", "stage.js"] {
        let from = format!("target/web/{name}");
        println!("cargo:rerun-if-changed={from}");
        std::fs::write(out.join(name), std::fs::read(&from).unwrap_or_default()).unwrap();
    }
}

/// The scripts of parts/, for src/tools/parts.rs.
fn parts(out: &Path) {
    println!("cargo:rerun-if-changed=parts");
    let mut list: Vec<String> = std::fs::read_dir("parts").unwrap().flatten().map(|entry| entry.path()).filter(|path| path.extension().is_some_and(|end| end == "gd"))
        .map(|path| format!("({:?}, include_str!({:?})),\n", path.file_stem().unwrap(), path.canonicalize().unwrap())).collect();
    list.sort();
    // the shaders of parts (parts/Part_name.gdshader belongs to Part): real files, so that the checks on shaders see them
    let mut shaders: Vec<String> = std::fs::read_dir("parts").unwrap().flatten().map(|entry| entry.path()).filter(|path| path.extension().is_some_and(|end| end == "gdshader"))
        .map(|path| format!("({:?}, include_str!({:?})),\n", path.file_stem().unwrap(), path.canonicalize().unwrap())).collect();
    shaders.sort();
    std::fs::write(out.join("parts.rs"), format!("const PARTS: &[(&str, &str)] = &[{}];\nconst PART_SHADERS: &[(&str, &str)] = &[{}];\n", list.concat(), shaders.concat())).unwrap();
}

/// Every `extern "C"` function of the core's becomes a call that scripts can make (src/script.rs), so that none is listed by hand.
fn calls(out: &Path) {
    println!("cargo:rerun-if-changed=src");
    let mut some = Vec::new();
    let mut folders = vec![PathBuf::from("src")];
    while let Some(folder) = folders.pop() {
        for entry in std::fs::read_dir(folder).unwrap().flatten() {
            let path = entry.path();
            if path.is_dir() {
                folders.push(path);
            } else if path.extension().is_some_and(|end| end == "rs") && !path.ends_with("script.rs") && !path.ends_with("web.rs") {
                some.push(std::fs::read_to_string(path).unwrap());
            }
        }
    }
    let (mut plain, mut big) = (Vec::new(), Vec::new());
    for text in &some {
        for line in text.split("#[no_mangle]").skip(1).filter_map(|rest| rest.trim_start().lines().next()) {
            let Some((name, rest)) = line.split_once("extern \"C\" fn ").and_then(|(_, rest)| rest.split_once('(')) else { continue };
            let (given, got) = rest.rsplit_once(')').unwrap();
            let got = got.trim().trim_end_matches('{').trim().trim_start_matches("->").trim();
            let kinds: Option<Vec<char>> = given.split(", ").filter(|one| !one.is_empty()).map(|one| kind(one.split_once(": ")?.1)).collect();
            match (kinds, got) {
                (Some(kinds), "u64") if kinds == ['w'] => big.push(name.to_string()),
                (Some(kinds), _) if name != "command_tools" => {
                    let Some(got) = result(got) else { continue };
                    let kinds: Vec<String> = kinds.iter().map(char::to_string).collect();
                    plain.push(format!("{name}({}) {got};", kinds.join(" ")));
                }
                _ => {} // what a script could not give or read
            }
        }
    }
    plain.sort();
    big.sort();
    std::fs::write(out.join("calls.rs"), format!("calls! {{\n{}\n}}\nbig_calls! {{ {} }}\n", plain.join("\n"), big.join(" "))).unwrap();
}

/// The letters of src/script.rs.
fn kind(of: &str) -> Option<char> {
    Some(match of {
        "f32" => 'f',
        "f64" => 'd',
        "u32" => 'u',
        "i32" => 'i',
        "usize" => 'z',
        "bool" => 't',
        pointer => match pointer.strip_prefix("*const ").or(pointer.strip_prefix("*mut "))? {
            "f32" | "f64" | "u8" | "u32" | "i32" | "bool" | "usize" | "c_char" | "*const u8" | "[f32; 3]" | "[f32; 2]" => 'p',
            other if other.starts_with('*') => return None,
            _ => 'w',
        },
    })
}
fn result(of: &str) -> Option<char> {
    match of {
        "" => Some('o'),
        "*const c_char" => Some('s'),
        "*const u8" => Some('w'), // only told apart from nothing: what it points at is read by another call
        of => kind(of).filter(|kind| *kind != 'p'),
    }
}

/// Box3D (box3d/) and our calls to it (src/physics/box3d.c), built with clang, for the machine or for a page.
fn box3d(room: &Path) {
    let page = std::env::var("CARGO_CFG_TARGET_FAMILY").is_ok_and(|family| family == "wasm");
    let clang = std::env::var("CLANG").unwrap_or_else(|_| "clang".into());
    for at in ["build.rs", "box3d", "src/physics/box3d.c", "src/physics/libc"] {
        println!("cargo:rerun-if-changed={at}");
    }
    // for a phone and others, what clang is to be told (../build.sh)
    let flags = std::env::var("BOX3D_FLAGS").unwrap_or_default();
    println!("cargo:rerun-if-env-changed=BOX3D_FLAGS");
    println!("cargo:rerun-if-env-changed=CLANG");
    println!("cargo:rerun-if-env-changed=MACOSX_DEPLOYMENT_TARGET");
    // a page's clock and threads are in our box3d.c
    let left_out = |path: &Path| page && path.ends_with("timer.c");
    let mut files: Vec<PathBuf> = std::fs::read_dir("box3d/src").expect("box3d").filter_map(|file| Some(file.ok()?.path())).collect();
    files.retain(|path| path.extension().is_some_and(|kind| kind == "c") && !left_out(path));
    files.sort();
    files.push("src/physics/box3d.c".into());
    // a save of physics is only for what made it: one number for all of that
    let mut build = 0xcbf2_9ce4_8422_2325_u64;
    let mut note = |bytes: &[u8]| bytes.iter().for_each(|byte| build = (build ^ u64::from(*byte)).wrapping_mul(0x0100_0000_01b3));
    note(std::env::var("TARGET").unwrap_or_default().as_bytes());
    files.iter().for_each(|file| note(&std::fs::read(file).expect("source")));
    println!("cargo:rustc-env=PHYSICS_BUILD={:08x}", (build ^ build >> 32) as u32);
    let mut objects = Vec::new();
    let mut going: Vec<(PathBuf, Child)> = Vec::new();
    let jobs: usize = std::env::var("NUM_JOBS").ok().and_then(|jobs| jobs.parse().ok()).unwrap_or(4);
    let end = |(file, mut job): (PathBuf, Child)| assert!(job.wait().is_ok_and(|done| done.success()), "clang could not build {}", file.display());
    for file in files {
        if going.len() >= jobs {
            end(going.remove(0));
        }
        let object = room.join(file.file_stem().expect("a name")).with_extension("o");
        let mut job = Command::new(&clang);
        // -ffp-contract=off: the same bits on every machine
        job.args(["-std=gnu17", "-O2", "-DNDEBUG", "-ffp-contract=off", "-fno-math-errno", "-ffunction-sections", "-fvisibility=hidden", "-w"]);
        job.env("MACOSX_DEPLOYMENT_TARGET", std::env::var("MACOSX_DEPLOYMENT_TARGET").unwrap_or_else(|_| "11.0".into()));
        job.args(flags.split_whitespace());
        if page {
            job.args(["--target=wasm32-unknown-unknown", "-nostdlib", "-fno-builtin-printf", "-fno-builtin-fprintf", "-DBOX3D_DISABLE_SIMD", "-Isrc/physics/libc"]);
        }
        job.args(["-Ibox3d/include", "-Ibox3d/src", "-c"]).arg(&file).arg("-o").arg(&object);
        going.push((file, job.spawn().expect("clang")));
        objects.push(object);
    }
    going.into_iter().for_each(end);
    let library = room.join("libbox3d.a");
    let _ = std::fs::remove_file(&library);
    // Linux and Windows must index with the target archiver. Apple's ranlib can discard foreign members.
    let os = std::env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    let index = matches!(os.as_str(), "linux" | "windows");
    println!("cargo:rerun-if-env-changed=AR");
    let ar = std::env::var_os("AR").unwrap_or_else(|| {
        assert!(os != "windows", "set AR to the Windows target archiver (see build.sh)");
        "ar".into()
    });
    let made = Command::new(&ar).arg(if index { "-qcs" } else { "-qcS" }).arg(&library).args(&objects).status();
    assert!(made.is_ok_and(|done| done.success()), "ar could not make {}", library.display());
    if index {
        let list = Command::new(&ar).arg("t").arg(&library).output().expect("list Box3D archive");
        let names = std::str::from_utf8(&list.stdout).expect("Box3D member names");
        assert!(list.status.success() && names.lines().eq(objects.iter().map(|p| p.file_name().unwrap().to_str().unwrap())),
            "wrong members in {}", library.display());
    } else if !page {
        let _ = Command::new("ranlib").args(["-no_warning_for_no_symbols", "-q"]).arg(&library).status();
    }
    println!("cargo:rustc-link-search=native={}", room.display());
    println!("cargo:rustc-link-lib=static=box3d");
}
