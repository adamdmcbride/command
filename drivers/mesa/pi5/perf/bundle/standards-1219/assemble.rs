// SPDX-License-Identifier: MIT
//! Build a reversible development patch from a local Mesa repository.
//! All writes go to a newly created private directory. No checkout needed.
use std::{env, fs, os::unix::fs::DirBuilderExt, path::PathBuf, process::Command};

const MESA: &str = "5040b58efe5f8b3894ef58aafa6b9ea67698f25f";
const FOLLOWUP_INPUT: &str = "0a51120b097cd656d5f2e92d6d56785ec2dad50fec987e5104e7ab81f479cdae";
const FOLLOWUP_BASE: &str = "8a841925552212aa83e080b89f4aae5d8c81be63";
const FOLLOWUP_TREE: &str = "2f11e2aa0a1cdd722032d8972a3132bc3f67400f";
const FOLLOWUP_SERIES: &str = include_str!("followup/series.sha256");
const EXTENDED_INPUT: &str = "bdf3de10bd1847a3e144836084ce0498528a5bf6add087ad035de2b7faf7d7cf";
const EXTENDED_TREE: &str = "ff89281e4f5bb5e347062c7b236b433aea6b5869";
const EXTENDED_SERIES: &str = include_str!("extended/series.sha256");
const BINDINGS_INPUT: &str = "95da6a7968eb3644fe5f1ce698d5ab3128652a20c11b5ee96c45d79770199a12";
const BINDINGS_TREE: &str = "4857725c8b24f67ffee4fc50cf92beeae64252f2";
const BINDINGS_SERIES: &str = include_str!("bindings/series.sha256");
const RESIDENT_INPUT: &str = "6bbe808eeb97f7645cbb6f501d019969dadcfcbfe4ff65cab6882350c04f9d95";
const RESIDENT_TREE: &str = "5337dd7594c6eab8733c9248c53335d9ed15ecce";
const RESIDENT_SERIES: &str = include_str!("resident/series.sha256");
const FOCUS_INPUT: &str = "9359d8ca7354e15c8ae058c65fac45cd6d7304bccce75da1a1f7ab1be6e733d9";
const FOCUS_TREE: &str = "2da6f6c71e1fc8e0ba1822c5b56c1bdb50e608eb";
const FOCUS_SERIES: &str = include_str!("focus/series.sha256");
const MUTABLE_INPUT: &str = "f43abe85e138da43e6e1cf10ec6f39de9ef59c9d4d501cf3bb0271659cdd3e35";
const MUTABLE_TREE: &str = "bb63cbc3477ee287452cfdc7f91b6c5207bd4f2b";
const MUTABLE_SERIES: &str = include_str!("mutable/series.sha256");
const LIFETIME_INPUT: &str = "ae7487c033375142099a5cc75be29a8a97831df89d46ef046b3d009ca6b18770";
const LIFETIME_TREE: &str = "7992b1f6f577430f4cf5ec173627051f0c393244";
const LIFETIME_SERIES: &str = include_str!("lifetime/series.sha256");
const PARENT: &str = "68d194718c09e9206c5040c0f04f271123a0d79d";
const EXPECTED: &str = "885a1fce23618108781ec4eca0b68ee0694c4bbf";
const BUNDLE: &str = "0c101fb8c06d98e5cfc81a8aed309f0d4e90ce90961b2e0272bb55eb563e03ba";
const SERIES: &str = include_str!("series.sha256");

fn checked(c: &mut Command) -> String {
    let out = c.output().expect("cannot start command");
    if !out.stderr.is_empty() {
        eprint!("{}", String::from_utf8_lossy(&out.stderr));
    }
    assert!(out.status.success(), "{c:?} failed");
    String::from_utf8(out.stdout).expect("non-UTF8 response")
}
fn main() {
    let args: Vec<_> = env::args_os().skip(1).map(PathBuf::from).collect();
    assert_eq!(
        args.len(),
        4,
        "assemble MESA_REPO BASELINE_PATCH PI5_DIR NEW_DIR"
    );
    for k in [
        "GIT_DIR",
        "GIT_WORK_TREE",
        "GIT_INDEX_FILE",
        "GIT_OBJECT_DIRECTORY",
        "GIT_ALTERNATE_OBJECT_DIRECTORIES",
        "GIT_COMMON_DIR",
    ] {
        assert!(env::var_os(k).is_none(), "unset {k} for private assembly");
    }
    let repo = args[0].canonicalize().unwrap();
    let baseline = args[1].canonicalize().unwrap();
    let pi = args[2].canonicalize().unwrap();
    let objects = checked(Command::new("git").current_dir(&repo).args([
        "rev-parse",
        "--path-format=absolute",
        "--git-path",
        "objects",
    ]));
    let hash = |path: &std::path::Path| {
        let mut cmd = if cfg!(target_os = "macos") {
            let mut sh = Command::new("shasum");
            sh.args(["-a", "256"]);
            sh
        } else {
            Command::new("sha256sum")
        };
        checked(cmd.arg(path))[..64].to_owned()
    };
    // An exact input digest selects one complete plan. Never mix plans.
    let (parent, expected, series, root) = match hash(&baseline).as_str() {
        BUNDLE => (PARENT, EXPECTED, SERIES, pi),
        FOLLOWUP_INPUT => (
            FOLLOWUP_BASE,
            FOLLOWUP_TREE,
            FOLLOWUP_SERIES,
            pi.join("perf/bundle/standards-1219/followup"),
        ),
        EXTENDED_INPUT => (
            FOLLOWUP_TREE,
            EXTENDED_TREE,
            EXTENDED_SERIES,
            pi.join("perf/bundle/standards-1219/extended"),
        ),
        BINDINGS_INPUT => (
            EXTENDED_TREE,
            BINDINGS_TREE,
            BINDINGS_SERIES,
            pi.join("perf/bundle/standards-1219/bindings"),
        ),
        RESIDENT_INPUT => (
            BINDINGS_TREE,
            RESIDENT_TREE,
            RESIDENT_SERIES,
            pi.join("perf/bundle/standards-1219/resident"),
        ),
        LIFETIME_INPUT => (
            RESIDENT_TREE,
            LIFETIME_TREE,
            LIFETIME_SERIES,
            pi.join("perf/bundle/standards-1219/lifetime"),
        ),
        MUTABLE_INPUT => (
            LIFETIME_TREE,
            MUTABLE_TREE,
            MUTABLE_SERIES,
            pi.join("perf/bundle/standards-1219/mutable"),
        ),
        FOCUS_INPUT => (
            MUTABLE_TREE,
            FOCUS_TREE,
            FOCUS_SERIES,
            pi.join("perf/bundle/standards-1219/focus"),
        ),
        other => panic!("unrecognized Mesa baseline {other}"),
    };
    let mut plan = vec![(false, baseline)];
    for line in series.lines() {
        let (want, rel) = line.split_once("  ").unwrap();
        let path = root.join(rel);
        assert_eq!(hash(&path), want, "{rel}");
        plan.push((rel == "opencl/patches/opencl-b2aee6c.patch", path));
    }
    fs::DirBuilder::new()
        .mode(0o700)
        .create(&args[3])
        .expect("require a new directory");
    let out = args[3].canonicalize().unwrap();
    fs::create_dir(out.join("objects")).unwrap();
    let git = || {
        let mut c = Command::new("git");
        c.current_dir(&repo)
            .env("GIT_INDEX_FILE", out.join("index"))
            .env("GIT_OBJECT_DIRECTORY", out.join("objects"))
            .env("GIT_ALTERNATE_OBJECT_DIRECTORIES", objects.trim_end())
            .env("GIT_OPTIONAL_LOCKS", "0");
        c
    };
    let tree = || checked(git().arg("write-tree")).trim_end().to_owned();
    let apply = |p: &std::path::Path, reverse: bool, strict: bool| {
        let mut c = git();
        c.args(["apply", "--cached"]);
        if reverse {
            c.arg("-R");
        }
        if strict {
            c.arg("--whitespace=error-all");
        }
        checked(c.arg(p));
    };
    checked(git().args(["read-tree", MESA]));
    let original = tree();
    for (i, (rev, path)) in plan.iter().enumerate() {
        apply(path, *rev, i > 0 && !rev);
        if i == 0 {
            assert_eq!(tree(), parent);
        }
    }
    assert_eq!(tree(), expected, "wrong candidate");
    let patch = out.join("pending.patch");
    checked(
        git()
            .args([
                "diff",
                "--binary",
                "--full-index",
                "--no-ext-diff",
                "--no-textconv",
                "--cached",
                MESA,
                "--output",
            ])
            .arg(&patch),
    );
    for (rev, path) in plan.iter().rev() {
        apply(path, !rev, false);
    }
    assert_eq!(tree(), original);
    apply(&patch, false, false);
    assert_eq!(tree(), expected);
    apply(&patch, true, false);
    assert_eq!(tree(), original);
    fs::rename(patch, out.join("combined.patch")).unwrap();
    println!("ASSEMBLY_OK tree={expected} restored={original}");
}
