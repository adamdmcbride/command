//! Focused packaging check. No graphics library is loaded by this test.
#![allow(dead_code)]
#[path = "../src/tools/graphics.rs"]
mod graphics;
#[path = "../src/tools/own.rs"]
mod own;
use std::path::Path;
use std::process::Command;
fn hash(path: &Path) -> String {
    let out = Command::new("/usr/bin/shasum")
        .args(["-a", "256"])
        .arg(path)
        .output()
        .unwrap();
    assert!(out.status.success());
    String::from_utf8(out.stdout).unwrap()[..64].to_string()
}
fn main() {
    let fixture = std::env::args_os().nth(1).unwrap();
    let graph = Path::new(&fixture);
    let b = own::Bench::new().unwrap();
    let root = b.path("Preview.app/Contents");
    let player = root.join("MacOS/Studio");
    let out = b.path("Export.app/Contents");
    let project = b.path("project");
    let meta = root.join("Resources/command-graphics.json");
    let icd = root.join("Resources/vulkan/icd.d/kosmic.json");
    let driver = root.join(graphics::DRIVER);
    let read = || graphics::Kit::read(&player, &project);
    assert!(read().unwrap().is_none());
    own::copy(graph, &project.join("foundation/render_graph_v1.gd")).unwrap();
    own::write(&driver, "driver bytes").unwrap();
    assert!(read().is_err());
    let loader = root.join(graphics::LOADER);
    let notice = root.join("Resources/command-graphics-notices.txt");
    own::write(&loader, "loader bytes").unwrap();
    own::write(&notice, "test notices").unwrap();
    let pin = |name: &str| {
        own::write(
            &icd,
            serde_json::json!({"ICD":{"library_path":name}}).to_string(),
        )
        .unwrap();
        own::write(&meta, serde_json::json!({"schema":"command.graphics.mac.1","driver":hash(&driver),
            "layer":hash(&loader),"manifest":hash(&icd),"notices":hash(&notice),"graph":hash(graph)}).to_string()).unwrap();
    };
    pin("/tmp/driver.dylib");
    assert!(read().is_err());
    pin("../../../Frameworks/libvulkan_kosmickrisp.dylib");
    let kit = read().unwrap().unwrap();
    kit.export(&out).unwrap();
    assert!(graphics::Kit::read(&out.join("MacOS/Skirmish"), &project)
        .unwrap()
        .is_some());
    assert!(kit.export(&out).is_err());
    own::write(&project.join("foundation/render_graph_v1.gd"), "stale").unwrap();
    assert!(read().is_err());
    own::copy(graph, &project.join("foundation/render_graph_v1.gd")).unwrap();
    own::write(&driver, "changed").unwrap();
    assert!(read().is_err() && kit.export(&b.path("changed")).is_err());
    println!(
        "PASS preview/export pins, missing, relocation, collision, graph and driver corruption"
    );
}
