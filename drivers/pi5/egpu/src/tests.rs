use super::*;

#[test]
fn addresses() {
    assert_eq!(parse_address("0001:AB:1f.7").unwrap(), [1, 171, 31, 7]);
    for s in [
        "0000:00:00.8",
        "0000:00:20.0",
        "../pci",
        "0000:00:+1.0",
        "0000:00:00.0/driver",
        "0000:00:gg.0",
        "é000:00:00.0",
    ] {
        assert!(parse_address(s).is_err());
    }
}

#[test]
fn isolated_providers_and_identity() {
    use std::os::unix::fs::symlink;
    let root = env::temp_dir().join(format!("command-egpu-test-{}", std::process::id()));
    fs::create_dir(&root).unwrap();
    let address = "0001:03:00.0";
    let dir = root.join(address);
    fs::create_dir(&dir).unwrap();
    let icds = root.join("share/vulkan/icd.d");
    fs::create_dir_all(&icds).unwrap();
    fs::write(dir.join("device"), "0x73bf\n").unwrap();
    fs::write(dir.join("vendor"), "0x1002\n").unwrap();
    fs::write(dir.join("class"), "0x010802\n").unwrap();
    assert!(Card::read(&root, address).is_err()); // NVMe
    fs::write(dir.join("class"), "0x030000\n").unwrap();
    assert!(Card::read(&root, address).unwrap().provider().is_err());
    for (vendor, driver, icd, id) in [
        (0x1002, "amdgpu", "radeon", vk::DriverId::MESA_RADV),
        (0x10de, "nouveau", "nouveau", vk::DriverId::MESA_NVK),
        (0x8086, "xe", "intel", vk::DriverId::INTEL_OPEN_SOURCE_MESA),
    ] {
        fs::write(dir.join("vendor"), format!("0x{vendor:04x}\n")).unwrap();
        symlink(
            format!("../../../bus/pci/drivers/{driver}"),
            dir.join("driver"),
        )
        .unwrap();
        let card = Card::read(&root, address).unwrap();
        let mut cmd = Command::new("example");
        cmd.env("WAYLAND_DISPLAY", "kde02")
            .env("VK_DRIVER_FILES", "broadcom.json")
            .env("VK_ICD_FILENAMES", "broadcom.json")
            .env("DRI_PRIME", "1");
        assert!(card.configure(&mut cmd, &root, None).is_err());
        let path = icds.join(format!("{icd}_icd.aarch64.json"));
        fs::write(&path, "{}").unwrap();
        card.configure(&mut cmd, &root, None).unwrap();
        let vars: std::collections::HashMap<_, _> = cmd.get_envs().collect();
        for k in ["VK_DRIVER_FILES", "VK_ICD_FILENAMES"] {
            assert_eq!(vars[std::ffi::OsStr::new(k)], Some(path.as_os_str()));
        }
        assert_eq!(
            vars[std::ffi::OsStr::new("WAYLAND_DISPLAY")],
            Some(std::ffi::OsStr::new("kde02"))
        );
        assert_eq!(vars[std::ffi::OsStr::new("DRI_PRIME")], None);
        let pci = [1, 3, 0, 0];
        vulkan::verify(&card, false, vendor, 0x73bf, id, pci).unwrap();
        for (v, d, i, b) in [
            (0x14e4, 0x73bf, id, pci),
            (vendor, 0x73be, id, pci),
            (vendor, 0x73bf, vk::DriverId::MESA_V3DV, pci),
            (vendor, 0x73bf, id, [0, 3, 0, 0]),
            (vendor, 0x73bf, id, [1, 3, 0, 1]),
        ] {
            assert!(vulkan::verify(&card, false, v, d, i, b).is_err());
        }
        fs::remove_file(dir.join("driver")).unwrap();
    }
    fs::remove_dir_all(root).unwrap();
}

#[test]
fn mismatched_or_unsupported_driver_is_rejected() {
    for (vendor, driver) in [
        (0x1002, "radeon"),
        (0x10de, "vfio-pci"),
        (0x1002, "nouveau"),
        (0x8086, "amdgpu"),
    ] {
        let card = Card {
            address: "0001:01:00.0".into(),
            pci: [1, 1, 0, 0],
            vendor,
            device: 1,
            driver: driver.into(),
        };
        assert!(card.provider().is_err());
    }
}

#[test]
fn vendor_manifest_requires_exact_hardware() {
    let mut card = Card {
        address: "0002:01:00.0".into(),
        pci: [2, 1, 0, 0],
        vendor: 0x10de,
        device: 1,
        driver: "nvidia".into(),
    };
    let id = vk::DriverId::NVIDIA_PROPRIETARY;
    vulkan::verify(&card, false, card.vendor, 1, id, card.pci).unwrap();
    card.vendor = 0x1234;
    card.driver = "other".into();
    let root = env::temp_dir().join(format!("command-extra-{}", std::process::id()));
    fs::create_dir(&root).unwrap();
    let path = root.join("extra.json");
    fs::write(&path, "{}").unwrap();
    let mut cmd = Command::new("example");
    for bad in ["driver.json", "/a.json:/b.json", "/path/file.so"] {
        assert!(card
            .configure(&mut cmd, &root, Some(Path::new(bad)))
            .is_err());
    }
    assert!(card.configure(&mut cmd, &root, None).is_err());
    card.configure(&mut cmd, &root, Some(&path)).unwrap();
    let generic = vk::DriverId::from_raw(99);
    vulkan::verify(&card, true, card.vendor, 1, generic, card.pci).unwrap();
    assert!(vulkan::verify(&card, true, card.vendor, 1, generic, [1, 1, 0, 0]).is_err());
    assert!(vulkan::verify(
        &card,
        true,
        card.vendor,
        1,
        vk::DriverId::MESA_LLVMPIPE,
        card.pci
    )
    .is_err());
    card.driver = "unbound".into();
    assert!(card.configure(&mut cmd, &root, Some(&path)).is_err());
    fs::remove_dir_all(root).unwrap();
}
