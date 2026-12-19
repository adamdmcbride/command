use super::*;
use std::os::unix::fs::symlink;

const CONFIG_1080: &str = r#"[{"name":"outputs","data":[{"connectorName":"HDMI-A-2","mode":{"width":1920,"height":1080,"refreshRate":60000}}]},{"name":"setups","data":[{"outputs":[{"enabled":true}]}]}]"#;
const EDID: &[u8] = b"display fixture A";
fn mem(free: u64) -> String {
    format!("MemAvailable: 13000000 kB\nCmaTotal: 65536 kB\nCmaFree: {free} kB\n")
}
#[test]
fn real_pressure_samples_and_boundary() {
    assert_eq!(MIN_FREE_KIB, 47628);
    for v in [
        0, 3032, 4336, 25384, 28052, 28980, 31380, 47624, 47629, 65540,
    ] {
        assert!(memory(&mem(v)).is_err(), "{v}");
    }
    for v in [47628, 55000, 65536] {
        assert_eq!(memory(&mem(v)), Ok(v));
    }
}
#[test]
fn malformed_cma() {
    let ok = mem(65536);
    for v in [
        ok.repeat(2),
        ok.replace("CmaFree:", "Cached:"),
        ok.replace("kB", "MB"),
        ok.replace("CmaTotal: 65536", "CmaTotal: 524288"),
        ok.replace("65536", "-1"),
    ] {
        assert!(memory(&v).is_err());
    }
}
#[test]
fn rewritten_profile_and_wrong_modes() {
    let second = format!("{CONFIG_1080}\n");
    let pins = [hash(CONFIG_1080.as_bytes()), hash(second.as_bytes())];
    for s in [CONFIG_1080, &second] {
        profile(s.as_bytes(), &pins).unwrap();
    }
    assert!(profile(second.as_bytes(), &pins[..1]).is_err());
    for s in [
        CONFIG_1080
            .replace("1920", "2560")
            .replace("1080", "1440")
            .replace("60000", "75002"),
        CONFIG_1080.replace("60000", "59940"),
        CONFIG_1080.replace("HDMI-A-2", "HDMI-A-1"),
        CONFIG_1080.replace("60000", "null"),
        "[]".into(),
        "[".into(),
    ] {
        assert!(profile(s.as_bytes(), &[hash(s.as_bytes())]).is_err());
    }
}
#[test]
fn launch_with_renumbered_card() {
    let dir = env::temp_dir().join(format!("command-display-{}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let put = |path: &str, data: &str| {
        let file = dir.join(path);
        fs::create_dir_all(file.parent().unwrap()).unwrap();
        fs::write(file, data).unwrap();
    };
    put("dev/dri/card5", "mock");
    fs::create_dir(dir.join("dev/dri/by-path")).unwrap();
    symlink("../card5", dir.join("dev/dri/by-path/platform-gpu-card")).unwrap();
    put("proc/meminfo", &mem(55000));
    put("proc/1/comm", "systemd\n");
    put(CONFIG, CONFIG_1080);
    put("sys/class/drm/card5-HDMI-A-1/status", "disconnected\n");
    put("sys/class/drm/card5-HDMI-A-2/status", "connected\n");
    put(
        "sys/class/drm/card5-HDMI-A-2/modes",
        "2560x1440\n1920x1080\n",
    );
    put(
        "sys/class/drm/card5-HDMI-A-2/edid",
        std::str::from_utf8(EDID).unwrap(),
    );
    let run = || check(&dir, &[hash(CONFIG_1080.as_bytes())], &hash(EDID));
    assert_eq!(run(), Ok(55000));
    for name in ["kwin_wayland", "Hyprland", "gamescope", "Xorg"] {
        put("proc/710/comm", name);
        assert!(run().is_err());
    }
    put("proc/710/comm", "systemd-logind");
    for (path, wrong) in [
        ("proc/meminfo", mem(28980).as_str()),
        ("sys/class/drm/card5-HDMI-A-2/edid", "swapped"),
        ("sys/class/drm/card5-HDMI-A-2/modes", "2560x1440\n"),
        ("sys/class/drm/card5-HDMI-A-1/status", "connected"),
        ("sys/class/drm/card5-HDMI-A-2/status", "disconnected"),
        (CONFIG, "{}"),
    ] {
        let original = text(&dir.join(path)).unwrap();
        put(path, wrong);
        assert!(run().is_err(), "{path}");
        put(path, &original);
        assert_eq!(run(), Ok(55000));
    }
    fs::rename(dir.join(CONFIG), dir.join("outside")).unwrap();
    symlink(dir.join("outside"), dir.join(CONFIG)).unwrap();
    assert!(run().is_err());
    fs::remove_dir_all(dir).unwrap();
}

#[test]
fn effective_client_placement() {
    let dir = env::temp_dir().join(format!("command-client-{}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let put = |path: &str, data: &str| {
        let file = dir.join(path);
        fs::create_dir_all(file.parent().unwrap()).unwrap();
        fs::write(file, data).unwrap();
    };
    let zones = "Node 0, zone  DMA\n nr_free_cma 2244\nNode 1, zone  Normal\n nr_free_cma 0\n";
    put("proc/zoneinfo", zones);
    put("proc/meminfo", &mem(8976));
    put("sys/devices/system/node/online", "0-7\n");
    for task in ["self", "136237"] {
        let path = format!("proc/{task}/status");
        for mask in ["0-7", "0", "1", "1-7\nMems_allowed_list: 0", ""] {
            put(&path, &format!("Mems_allowed_list:\t{mask}\n"));
            assert!(client(&dir, task).is_err());
        }
        put(&path, "Mems_allowed_list:\t1-7\n");
        assert_eq!(client(&dir, task), Ok(8976));
    }
    for pid in ["../proc/self", "0", "-1", "0136237", "4294967296"] {
        assert!(client(&dir, pid).is_err());
    }
    for bad in [
        zones.replace("2244", "0"),
        zones.replace("Node 0", "Node 2"),
        zones.replace("cma 0", "cma 1"),
        "missing".into(),
    ] {
        put("proc/zoneinfo", &bad);
        assert!(client(&dir, "self").is_err());
    }
    put("proc/zoneinfo", zones);
    put("sys/devices/system/node/online", "0-3\n");
    assert!(client(&dir, "self").is_err());
    fs::remove_dir_all(dir).unwrap();
}
