// Run from the Command-OS root. No package manager, network or graphics API.
use std::{
    env, fs,
    path::Path,
    process::{Command, Stdio},
};

const LAB: &str = "components/mesa/videocore-vii";
const SHA: &str = "ace01e01ab90dffff26fe755256a8df9feb3b9d8a082be6d3e45565e72174f81";
const ROOT: &str = "deckard-mesa-4e819fcaa252b5de6d726d714fe49602a6001f6a";
const PASS: &str = "src/broadcom/compiler/vir_opt_alu.c";
const STOCK: &str = "cf7383d7e1df07da957df604ec720daf92f314cfa23a4ae327a7e74f451d1fb0";
const GUARD: &str = "f412bc9a968d044083abe3aff180e377d4e120fb38684c07dbda1d9776d559b8";
const SIGNED: &str = "4250a679ed385d814598f24bda219da6a3ec569eb3c8672fd4c02e00a50801ae";
const PATCHES: [&str; 2] = [
    "0001-guard-half-extract.patch",
    "0002-v71-signed-half-extract.patch",
];

fn run(cmd: &mut Command) {
    let ok = cmd
        .stdin(Stdio::null())
        .status()
        .expect("local executable missing");
    assert!(ok.success(), "VC7_FAIL {cmd:?} {ok}");
}

fn check(path: &Path, expected: &str) {
    let result = Command::new("/usr/bin/shasum")
        .args(["-a", "256"])
        .arg(path)
        .output()
        .unwrap();
    assert!(
        result.status.success() && result.stdout.starts_with(format!("{expected} ").as_bytes()),
        "VC7_FAIL digest mismatch {path:?}"
    );
}

fn generate() {
    // Invoke only the pinned upstream build generators. Never install dependencies.
    for name in [
        "nir_opcodes",
        "nir_builder_opcodes",
        "nir_intrinsics",
        "nir_intrinsics_indices",
        "builtin_types",
        "u_format",
    ] {
        let mut py = Command::new("/usr/bin/python3");
        py.arg("-B").env_remove("PYTHONPATH");
        if name == "u_format" {
            py.args([
                "src/util/format/u_format_table.py",
                "src/util/format/u_format.yaml",
                "--enums",
            ])
            .stdout(fs::File::create("src/util/format/u_format_gen.h").unwrap());
        } else {
            if let Some(path) = env::var_os("VC7_MAKO") {
                py.arg("-S").env("PYTHONPATH", path);
            }
            if name == "builtin_types" {
                py.args([
                    "src/compiler/builtin_types_h.py",
                    "src/compiler/builtin_types.h",
                ]);
            } else {
                py.arg(format!("src/compiler/nir/{name}_h.py"));
                let out = format!("{name}.h");
                if name.starts_with("nir_intrinsics") {
                    py.arg("--out").arg(out);
                } else {
                    py.stdout(fs::File::create(out).unwrap());
                }
            }
        }
        run(&mut py);
    }
}

fn patch(lab: &Path, i: usize, reverse: bool, hash: &str) {
    let mut p = Command::new("/usr/bin/patch");
    p.args(["-p1", "-f", "-F0"]);
    if reverse {
        p.arg("-R");
    }
    run(p.arg("-i").arg(lab.join("patches").join(PATCHES[i])));
    check(Path::new(PASS), hash);
}

fn suite(lab: &Path, sanitize: bool) {
    let mut flags = vec![
        "-I.",
        "-Iinclude",
        "-Isrc",
        "-Isrc/broadcom",
        "-Isrc/gallium/include",
        "-Isrc/mesa",
        "-Isrc/compiler/nir",
        "-DHAVE_STRUCT_TIMESPEC",
        "-DHAVE_PTHREAD",
        "-DHAVE_TIMESPEC_GET",
        "-DHAVE_FUNC_ATTRIBUTE_PACKED",
        "-DHAVE_GCC_ATOMIC_BUILTINS",
        "-O2",
        "-ffunction-sections",
        "-fdata-sections",
    ];
    let mode = if sanitize { "asan-ubsan" } else { "optimized" };
    if sanitize {
        flags.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]);
    }
    println!("mode={mode}");
    let files = [
        "broadcom/compiler/vir",
        "broadcom/compiler/vir_to_qpu",
        "broadcom/compiler/vir_opt_constant_alu",
        "broadcom/compiler/vir_opt_copy_propagate",
        "broadcom/compiler/vir_opt_dead_code",
        "broadcom/compiler/vir_opt_redundant_flags",
        "broadcom/compiler/vir_opt_redundant_setnnmode",
        "broadcom/compiler/vir_opt_small_immediates",
        "broadcom/qpu/qpu_instr",
        "broadcom/qpu/qpu_pack",
        "util/ralloc",
        "util/half_float",
    ];
    let mut cc = Command::new("/usr/bin/clang");
    cc.args(&flags)
        .args(["-std=gnu11", "-Wno-initializer-overrides", "-c"]);
    run(cc.args(files.map(|file| format!("src/{file}.c"))));
    let objects = files.map(|file| {
        Path::new(file)
            .with_extension("o")
            .file_name()
            .unwrap()
            .to_owned()
    });
    run(Command::new("/usr/bin/clang++")
        .args(&flags)
        .args(["-std=c++20", "-c"])
        .arg(lab.join("probe.cpp"))
        .args(["-o", "probe.o"]));
    for (i, build) in ["stock", "guard", "signed"].iter().enumerate() {
        if i > 0 {
            patch(lab, i - 1, false, [GUARD, SIGNED][i - 1]);
        }
        run(Command::new("/usr/bin/clang")
            .args(&flags)
            .args(["-std=gnu11", "-c", PASS]));
        let binary = format!("./{mode}-{build}");
        run(Command::new("/usr/bin/clang++")
            .args(&flags)
            .args(["-Wl,-dead_strip", "probe.o", "vir_opt_alu.o"])
            .args(&objects)
            .arg("-o")
            .arg(&binary));
        run(Command::new(binary).arg(build));
    }
    patch(lab, 1, true, GUARD);
    patch(lab, 0, true, STOCK);
}

fn main() {
    let lab = fs::canonicalize(LAB).unwrap();
    let archive = fs::canonicalize("work/mesa27/deckard-mesa-4e819fca.tar.gz")
        .expect("local Mesa archive required");
    check(&archive, SHA);
    let scratch = format!("work/vc7-{}", std::process::id());
    fs::create_dir(&scratch).expect("fresh scratch directory required");
    println!("archive={SHA} scratch={scratch}");
    env::set_current_dir(scratch).unwrap();
    let mut tar = Command::new("/usr/bin/tar");
    tar.arg("-xzf")
        .arg(archive)
        .args(["--strip-components", "1"]);
    for dir in [
        "include",
        "src/c11",
        "src/util",
        "src/broadcom",
        "src/compiler",
        "src/gallium/include",
        "src/mesa/main",
        "src/mesa/glapi",
        "src/mesa/program",
    ] {
        tar.arg(format!("{ROOT}/{dir}"));
    }
    run(&mut tar);
    check(Path::new(PASS), STOCK);
    generate();
    suite(&lab, false);
    suite(&lab, true);
    println!("VC7_PASS stock discrepancy reproduced, guard and signed checks passed, source restored. Host only.");
}
