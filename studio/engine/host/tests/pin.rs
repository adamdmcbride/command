//! Run with COMMAND_FORK_SOURCE pointing at a local complete checkout of
//! GodotRevision. The source checkout is read only, including its index.
use std::{env, fs, path::Path, process::Command};

const FORK: &str = include_str!("../../../../tools/command-godot/GodotRevision");
fn run(c: &mut Command) {
    let out = c.output().unwrap();
    assert!(
        out.status.success(),
        "{c:?} failed: {}",
        String::from_utf8_lossy(&out.stderr)
    );
}
fn pin(root: &Path, action: &str, target: &str, success: bool) {
    let mut cmd = Command::new(env!("CARGO_BIN_EXE_studio-host"));
    cmd.current_dir(root).args(["pin", action, target]);
    if success {
        run(&mut cmd)
    } else {
        assert!(
            !cmd.output().unwrap().status.success(),
            "{cmd:?} unexpectedly succeeded"
        )
    }
}
#[test]
#[ignore = "needs COMMAND_FORK_SOURCE and a local checkout"]
fn switch_all_platforms() {
    let source = env::var_os("COMMAND_FORK_SOURCE").expect("set COMMAND_FORK_SOURCE");
    let root = env::temp_dir().join(format!("kit-pin-test-{}", std::process::id()));
    fs::create_dir(&root).unwrap();
    run(Command::new("git")
        .args(["clone", "-q", "--no-checkout", "--local"])
        .arg(source)
        .arg(&root));
    let git = || {
        let mut g = Command::new("git");
        g.current_dir(&root).env("GIT_NO_LAZY_FETCH", "1");
        g
    };
    run(git().args(["checkout", "-q", "--detach", FORK.trim()]));
    fs::create_dir_all(root.join("bin")).unwrap();
    let server = root.join("servers/rendering/rendering_server.cpp");
    let stock = fs::read(&server).unwrap();
    let index = root.join(".git/index");
    fs::write(&server, "preserve unrelated changes").unwrap();
    pin(&root, "apply", "mac", false);
    assert_eq!(fs::read(&server).unwrap(), b"preserve unrelated changes");
    fs::write(&server, &stock).unwrap();
    pin(&root, "apply", "unknown", false);
    for target in [
        "mac",
        "linux",
        "pi",
        "windows",
        "ios",
        "ios-simulator",
        "tvos",
        "tvos-simulator",
    ] {
        // git diff at the end of each trial may refresh cached file timestamps.
        let original = fs::read(&index).unwrap();
        eprintln!("testing {target}");
        pin(&root, "apply", target, true);
        pin(&root, "verify", target, true);
        // The storage image in the compute shader must match the texture on Vulkan.
        let rd = root.join("servers/rendering/renderer_rd");
        // The x86 Linux kit alone handles the HasVK shader jump limit.
        // Keep the Pi and desktop kits on their own device policies.
        let mode = fs::read_to_string(rd.join("one_mode.h")).unwrap();
        let main = fs::read_to_string(root.join("main/main.cpp")).unwrap();
        let x11 = fs::read_to_string(root.join("platform/linuxbsd/x11/display_server_x11.cpp")).unwrap();
        assert_eq!(x11.contains("if (!monitors && count == 0)"), matches!(target, "linux" | "pi"));
        assert_eq!(mode.contains("Iris(R) Graphics 5100 (HSW GT3)"), target == "linux");
        assert_eq!(main.contains("OneMode::allow_default_method()"), target == "linux");
        assert_eq!(main.contains("inferred_vulkan_method"), target == "pi");
        assert_eq!(mode.contains("RD::LIMIT_MAX_SHADER_VARYINGS) <= 16"), target == "pi");
        if target == "pi" {
            // Driver validation needs a concrete method. Resolve the project's
            // One renderer only after active feature overrides are registered.
            let infer = main.find("inferred_vulkan_method = rendering_driver == \"vulkan\"").unwrap();
            let defaults = main.find("GLOBAL_DEF_RST_BASIC(\"rendering/renderer/rendering_method.mobile\"").unwrap();
            let project = main.find("if (inferred_vulkan_method && String(GLOBAL_GET(\"rendering/renderer/rendering_method\")) == \"one\")").unwrap();
            let recover = main.find("GraphicsRecovery::begin(").unwrap();
            assert!(infer < defaults && defaults < project && project < recover);
        }
        let shader =
            fs::read_to_string(rd.join("shaders/effects/rt_shadow_denoiser.glsl")).unwrap();
        let allocator = fs::read_to_string(rd.join("effects/rt_shadow_denoiser.cpp")).unwrap();
        assert!(shader.contains(
            "layout(rgba16f, set = 0, binding = 3) uniform restrict writeonly image2D out_normal;"
        ));
        assert!(allocator.contains(
            r#"create_texture(scope, SNAME("normal"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT,"#
        ));
        let edited = fs::read_to_string(&server).unwrap();
        assert!(edited.contains("screen_space_reflection/ray_traced_half_size\", false)"));
        assert!(edited.contains("ssao/ray_traced_temporal\", false)"));
        if target == "mac" {
            pin(&root, "apply", "mac", false);
            pin(&root, "restore", "windows", false);
            fs::write(&server, "changed while compiling").unwrap();
            pin(&root, "restore", target, false);
            assert_eq!(fs::read(&server).unwrap(), b"changed while compiling");
            fs::write(&server, &edited).unwrap();
        }
        pin(&root, "restore", target, true);
        assert_eq!(fs::read(&server).unwrap(), stock);
        assert!(
            fs::read(&index).unwrap() == original,
            "{target} touched the caller index"
        );
        run(git().args(["diff", "--quiet", "HEAD"]));
        assert!(git()
            .args(["ls-files", "--others", "--exclude-standard"])
            .output()
            .unwrap()
            .stdout
            .is_empty());
    }
    fs::remove_dir_all(root).unwrap();
}
