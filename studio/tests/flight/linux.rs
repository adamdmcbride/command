// Run from the Intel Mac results folder. Keep profiling separate from FPS.
use serde_json::Value;
use std::{env, fs};

fn value<'a>(line: &'a str, key: &str) -> &'a str {
    line.split_whitespace()
        .find_map(|field| field.strip_prefix(key))
        .expect(key)
}

fn check_graph(graph: &Value, draws: u64) -> bool {
    graph["state"] == "active"
        && graph["driver"] == "vulkan"
        && graph["render"]["mesa_vulkan"] == true
        && graph["throughput"] == true
        && graph["calls"].as_u64().is_some_and(|n| n >= draws)
        && graph["adjustments"] == 0
        && graph["geometry"]["grass_lod"] == 0
        && graph["geometry"]["wave_grid_scale"].as_f64() == Some(1.)
        && graph["passes"]["depth"] == "prepass"
        && graph["passes"]["sun_shadows"] == "raster"
        && graph["passes"]["volumetric_fog"] == "full"
        // Both screen-space effects run at half size in the original project.
        && graph["requests"] == serde_json::json!({"ssil_scale":0.5,"ssao_scale":0.5})
        && graph["requested_upscale"] == "off"
        && graph["scale"].as_f64() == Some(1.)
}

fn full_frames(log: &str, draws: usize) -> bool {
    let mut previous: Option<u64> = None;
    let mut count = 0;
    for line in log.lines().filter_map(|l| l.strip_prefix("ONE_FRAME ")) {
        let Ok(v) = serde_json::from_str::<Value>(line) else {
            return false;
        };
        let Some(id) = v["frame"].as_u64() else {
            return false;
        };
        if v["target"] != "(1920, 1080)"
            || v["world"] != v["target"]
            || v["core"] != "full"
            || v["scaled_blit"] != false
            || !v["driver"]
                .as_str()
                .is_some_and(|s| s.contains("Command HasVK"))
        {
            return false;
        }
        if previous.is_some_and(|last| last.checked_add(1) != Some(id)) {
            return false;
        }
        previous = Some(id);
        count += 1;
    }
    count >= draws && draws > 1
}

#[test]
fn reject_repeated_and_scaled_draws() {
    let frame = |n| {
        format!(
            r#"ONE_FRAME {{"frame":{n},"target":"(1920, 1080)","world":"(1920, 1080)","core":"full","scaled_blit":false,"driver":"Command HasVK"}}"#
        )
    };
    let good = format!("{}\n{}", frame(1), frame(2));
    assert!(full_frames(&good, 2));
    assert!(!full_frames(&format!("{}\n{}", good, frame(2)), 2));
    assert!(!full_frames(&format!("{}\n{}", frame(1), frame(3)), 2));
    assert!(!full_frames(&good.replace("\"frame\":2", "\"frame\":1"), 2));
    assert!(!full_frames(
        &good.replace("\"world\":\"(1920, 1080)", "\"world\":\"(1280, 720)"),
        2
    ));
}

#[test]
fn initial_trace_is_not_a_completed_flight() {
    let mut graph = serde_json::json!({"state":"active","driver":"vulkan","throughput":true,
        "calls":1,"adjustments":0,"requested_upscale":"off","scale":1,"render":{"mesa_vulkan":true},
        "geometry":{"grass_lod":0,"wave_grid_scale":1},
        "passes":{"depth":"prepass","sun_shadows":"raster","volumetric_fog":"full"},
        "requests":{"ssil_scale":0.5,"ssao_scale":0.5}});
    assert!(!check_graph(&graph, 40));
    graph["calls"] = 43.into();
    assert!(check_graph(&graph, 40));
    for (key, value) in [
        ("adjustments", 1.into()),
        ("scale", 0.77.into()),
        ("throughput", false.into()),
        ("requests", serde_json::json!({"shadows":0.7})),
        ("render", Value::Null),
    ] {
        let mut changed = graph.clone();
        changed[key] = value;
        assert!(!check_graph(&changed, 40));
    }
}

fn main() {
    println!(
        "run\tdraws\tseconds\tavg_fps\tp95_ms\tp99_ms\tover_budget\tpeak_c\tmax_mhz\tmin_scale\tgraph_calls\tnative_graph_60"
    );
    for arg in env::args().skip(1) {
        let (mode, name) = arg
            .split_once('=')
            .expect("use specialized=stem, graph=stem, native=stem or diagnostic=stem");
        assert!(matches!(
            mode,
            "specialized" | "graph" | "native" | "diagnostic"
        ));
        let graph_required = matches!(mode, "specialized" | "graph");
        let read = |ext| fs::read_to_string(format!("{name}.{ext}")).unwrap();
        let log = read("log");
        assert_eq!(read("exit.txt").trim(), "STUDIO_CHILD_EXIT 0");
        let throttle = |key| read(key).trim().parse::<u64>().unwrap();
        assert_eq!(throttle("before"), throttle("after"));
        let display = read("display");
        assert!(display.contains("WAYLAND_DISPLAY=gamescope-"));
        assert!(display.contains("GODOT_ONE_MODE=full"));
        assert!(!display.contains("GODOT_VULKAN_WITHOUT"));
        let dir = value(&display, "VK_DRIVER_FILES=")
            .strip_suffix("/icd.json")
            .unwrap();
        for file in ["maps", "gs-maps"] {
            assert!(read(file).contains(&format!("{dir}/libvulkan_intel_hasvk.so")));
        }
        assert!(read("maps").contains("/libflight.so"));
        for text in [
            "gamescope version",
            "Iris(R) Graphics 5100",
            "One mode: full core",
            "pauses=0 held_ms=0 rc=0",
        ] {
            assert!(log.contains(text), "{name} missing {text}");
        }
        for text in [
            "ERROR:",
            "MESA-INTEL: error",
            "jumps do not fit",
            "GPU PROFILE (",
            "Device lost",
            "Segmentation fault",
        ] {
            assert!(!log.contains(text), "{name} contains {text}");
        }
        let engine = read("engine.log");
        assert!(!engine.contains("ERROR:") && !engine.contains("GPU PROFILE ("));
        let mut reports = engine.lines().filter(|l| l.starts_with("FLIGHT frames="));
        let row = reports.next().unwrap();
        assert!(reports.next().is_none());
        assert!(row.contains("size=(1920.0, 1080.0)"));
        assert_eq!(value(row, "focused="), "true");
        let number = |key| value(row, key).parse::<f64>().unwrap();
        let draws = value(row, "drawn=").parse::<u32>().unwrap() as f64;
        assert_eq!(draws, number("frames="));
        assert!(draws > 1.);
        let sec = number("measured_ms=") / 1000.;
        assert!(sec.is_finite() && sec >= 16.);
        let scale = number("scale_min=");
        assert!(scale > 0. && scale <= 1.);
        if mode != "diagnostic" {
            assert_eq!(scale, 1.);
        }
        let mut graphs = engine
            .lines()
            .filter_map(|l| l.strip_prefix("FLIGHT_GRAPH "));
        let graph: Value = graphs
            .next()
            .map(|s| serde_json::from_str(s).unwrap())
            .unwrap_or_default();
        assert!(graphs.next().is_none());
        if mode == "specialized" {
            assert!(engine
                .lines()
                .any(|l| l == "FLIGHT_MATERIAL terrain=true grass=true"));
        }
        if graph_required {
            assert!(check_graph(&graph, draws as u64), "{name}: {graph}");
            assert!(
                full_frames(
                    engine.split_once("FLIGHT frames=").unwrap().0,
                    draws as usize
                ),
                "{name} world size or provider changed"
            );
            assert_eq!(number("scale_end="), 1.);
            assert_eq!(number("mode_end="), 0.);
        }
        assert_eq!(number("cap="), 60.);
        let fps = draws / sec;
        assert!((fps - number("fps=")).abs() < 0.001);
        let mhz = read("freq.tsv")
            .lines()
            .map(|s| s.split_whitespace().nth(2).unwrap().parse::<u32>().unwrap())
            .max()
            .unwrap();
        let temp = value(&log, "peak_mc=").parse::<u32>().unwrap() / 1000;
        let late = number("over_budget=");
        println!(
            "{name}\t{draws}\t{sec:.3}\t{fps:.3}\t{}\t{}\t{late}\t{temp}\t{mhz}\t{scale:.2}\t{}\t{}",
            number("p95_ms="),
            number("p99_ms="),
            graph["calls"], graph_required && late == 0. && fps >= 60.
        );
    }
}
