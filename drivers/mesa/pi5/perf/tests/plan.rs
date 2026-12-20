// Offline from perf/: rustc --test tests/plan.rs -o /tmp/plan-test && /tmp/plan-test
use std::{collections::HashSet, env, fs, path::Path, process::Command};

fn write(path: &Path, data: &str) {
    fs::create_dir_all(path.parent().unwrap()).unwrap();
    fs::write(path, data).unwrap();
}

#[test]
fn separate_vulkan_groups_and_reject_shared_results() {
    let home = env::temp_dir().join(format!("command-cts-plan-{}", std::process::id()));
    fs::create_dir(&home).unwrap();
    let suite = home.join("cts-combined/suite");
    let run = home.join("run");
    let invoke = |script: &str, args: &[&str]| {
        Command::new("python3")
            .arg("-I")
            .arg(format!("bundle/pi/{script}.py"))
            .arg(&run)
            .args(args)
            .env("HOME", &home)
            .output()
            .unwrap()
    };
    let groups = "vk-default/api.txt\nvk-default/shader-object/api.txt\nvk-default/ray-query.txt\n";
    write(&suite.join("vk-default.txt"), groups);
    for path in groups.lines() {
        write(&suite.join(path), &format!("{path}\ndEQP-VK.device_lost\n"));
    }
    write(
        &home
            .join("claude-combined/glcts/gl_cts/data/mustpass/egl/aosp_mustpass/main/mustpass.xml"),
        "<Mustpass/>",
    );
    let generated = invoke("plan", &[]);
    assert!(
        generated.status.success(),
        "{}",
        String::from_utf8_lossy(&generated.stderr)
    );
    let plan = fs::read_to_string(run.join("plan.tsv")).unwrap();
    assert_eq!(
        plan.lines().count(),
        plan.lines().collect::<HashSet<_>>().len()
    );
    for (id, file) in ["vk-api", "vk-shader-object+api", "vk-ray-query"]
        .iter()
        .zip(groups.lines())
    {
        let dir = run.join("items").join(id);
        assert_eq!(
            fs::read_to_string(dir.join("cases.txt")).unwrap(),
            format!("{file}\n")
        );
        assert_eq!(
            fs::read_to_string(dir.join("held.tsv")).unwrap(),
            "dEQP-VK.device_lost\tHELD\n"
        );
        assert_eq!(
            fs::read_to_string(dir.join("env"))
                .unwrap()
                .contains("V3DV_RT=1"),
            *id == "vk-ray-query"
        );
    }
    write(&run.join("items/vk-api/DONE"), "");
    assert!(invoke("summary", &["--check-plan"]).status.success());
    let summary = invoke("summary", &[]);
    assert!(summary.status.success());
    assert!(String::from_utf8_lossy(&summary.stdout).contains("vk\t3\t1\t3\tHELD=3"));
    write(&run.join("failures.tsv"), "preserve\n");
    for invalid in ["", "vk-api\nvk-api\n"] {
        write(&run.join("plan.tsv"), invalid);
        assert!(!invoke("summary", &["--check-plan"]).status.success());
        assert!(!invoke("summary", &[]).status.success());
        assert_eq!(
            fs::read_to_string(run.join("failures.tsv")).unwrap(),
            "preserve\n"
        );
    }
    write(
        &suite.join("vk-default.txt"),
        &format!("{groups}vk-default/api.txt\n"),
    );
    assert!(!invoke("plan", &[]).status.success());
    fs::remove_dir_all(home).unwrap();
}
