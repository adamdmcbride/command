// Compile with rustc --edition=2021. Use only on a private Mesa source export.
// Keep the shipped ICD pins intact. Both tagged drivers also accept ordinary Vulkan draws.
use std::env;
use std::fs;
use std::io::{self, Error, Write};
use std::path::Path;
use std::process::{Command, Stdio};

type File = (&'static str, &'static str, &'static str);
struct Driver {
    patch: &'static [u8],
    digest: &'static str,
    files: &'static [File],
}

const METAL: Driver = Driver {
    patch: include_bytes!("shadow-metal.patch"),
    digest: "ef7da70fdc932133e6f4cc15ee92da3bf0acb68f93b5d9598856f65f993862b4",
    files: &[
        ("src/kosmickrisp/vulkan/kk_cmd_draw.c",
         "e6679ee01dc4d5bab02eee0ddb53c749c6f35a1b07c20dd8d757781f62290e65",
         "fa79746cad4bd432ffed54b1c12a6ce1f1014da02b99b7eeabeb032994961fc1"),
        ("src/kosmickrisp/vulkan/kk_native.c",
         "2b070d19e98d16230df0ff543db2a4b40f68ecc2376a79d0f876bbd3ec1889cc",
         "2ef9f983d7c96274158b68a0ce6d74fed94d18d7e5a81b2a28ed1133a7b52177"),
        ("src/kosmickrisp/vulkan/kk_native.h",
         "7b3827edf829bab3f67ec4f9efe521546760afe58e7328c13fa6af30d2e1cf5e",
         "59b8c36c322dbe8b2ce513b756adf164d3bd97041da25d990154cb83eb9f2151"),
    ],
};

// Apply after METAL and restore before it. The shipped driver remains unchanged.
const PRESENT: Driver = Driver {
    patch: include_bytes!("present-metal.patch"),
    digest: "ca60eb941012b27c28d05593d2d5a0355276669099f04875f023d7ef37450a67",
    files: &[
        ("src/kosmickrisp/vulkan/kk_native.c",
         "2ef9f983d7c96274158b68a0ce6d74fed94d18d7e5a81b2a28ed1133a7b52177",
         "2326730b4e47901822f0c60b063eb0f26e8b6bc573ec244b53d23f7dce9542a9"),
        ("src/kosmickrisp/vulkan/kk_wsi.c",
         "d996bfe7fef4772f73aeab5d21a4bf8b7beaced9c8f0d53c3ee45394dda71b61",
         "b2af6892074ca2e8cddc4db763fb7037d6bfe6cfd89cd835b93c4b712167b3ee"),
        ("src/kosmickrisp/vulkan/kk_image.h",
         "e1574cee4392ff0dcbe144639ebb52611300e16e0317e0cb21a79c609d2f89ee",
         "e8c1352363b2d0f7930a18a9a2764cf8c6efc416d77a092f31b9f5b965a4b2df"),
        ("src/kosmickrisp/vulkan/kk_cmd_draw.c",
         "fa79746cad4bd432ffed54b1c12a6ce1f1014da02b99b7eeabeb032994961fc1",
         "bcd0b96c19bd16c03cee1df50ca30ac2c4a9e08831754acf6eead1985a6c0d47"),
        ("src/kosmickrisp/vulkan/kk_cmd_buffer.h",
         "639c6ea9d5d65f704da73ac6a1fad436e115e3ebdaa39338a4f9efd8193f15b6",
         "7e5b2cb3094def568e33aae0a9e2062d30fa6a7d34da6be9f6b5dace8f26484b"),
        ("src/kosmickrisp/vulkan/kk_cmd_buffer.c",
         "5fc717a6d8f84c3260f05b4d15937ddeb4c26969e3eaab0d1cec23caea5d0e0b",
         "9abb9d2e1b93993c9d67ecce07f32cdcc38b0ad19e0b1dcbb4bbe10b23f40184"),
        ("src/kosmickrisp/vulkan/kk_queue.c",
         "7babc19df73e39f0f5dfb9f95a96ed6bd9e762829b91831121efc64caf7ecb3d",
         "b0ec1611cf2cd2ed5f6b381c2bc302a2a30e0f17555096245abd437a504baa89"),
        ("src/vulkan/wsi/wsi_common.h",
         "5b3c718738e42006c15a5dff5622280537511f7da489dfc3ba0311a589b60ac2",
         "d807d0cd8a8c8ca1606de0cc10ca145aba211553af54770c896c3304ac5f180d"),
        ("src/vulkan/wsi/wsi_common_private.h",
         "7eac43a5a4e58bddd61b91700f57c3b268aec21d782aef01aafdc2f93ac0deea",
         "16143026772092daefc459fd3ac9db14fdcd3e4d3ccdaf1a34ff7dab268ad2a3"),
        ("src/vulkan/wsi/wsi_common.c",
         "be033e1c2eb865d93e609950f66bcf949181bb26669e667235fee17c40b45aaa",
         "bdb690026bff02786f5c45697c95871a39f7ad6677c59b21c851a76a4115f24d"),
        ("src/vulkan/wsi/wsi_common_metal.c",
         "fe78a1406b78458bfedf508e61c8947756d334bc385d40ba6b2ec7d6874a0dc7",
         "c57060e9394c6eadebfe4b7664c220d7f8e49aa983415d44ce0a003f9de894a0"),
        ("src/vulkan/wsi/wsi_common_metal_layer.m",
         "2bdd71508fea5b9a33d34cea8ac85b4d823af3eb7501411232c3f4fca5e95c99",
         "01c3d206aa00e427fde5354c12b8294f3b6b4d259b95ce945db81ae521bcef3d"),
        ("src/vulkan/wsi/wsi_common_metal_layer.h",
         "02814557abcadb7ba15bd7d4383f3db0f3bd8d23eea7d07d02394cc7c404636c",
         "0cc9fe4fc9606f9c8a1f4d460df313dc6a20a819a9db1aaa109b9531795b8dc2"),
        ("src/kosmickrisp/vulkan/kk_device.h",
         "495762e3fcdddcc5c3ab43d4ca4c5d40e14a33ca0535e55c497b344b03fe838f",
         "b4119986908078fbf51bf952486f1bdfaa572921013203d0a6de0d46d75c80e0"),
        ("src/kosmickrisp/vulkan/kk_device.c",
         "f04990b751fd2972416986ee5840af668881f07422fdd28b563b05c6f6363b4e",
         "9a8bb757f74c5a3b96677c6ffd7a4d7c54b18f34d52bc002ff4d4989f6550eaa"),
        ("src/kosmickrisp/vulkan/kk_sync.c",
         "fcca2503695f64d52abaa55bf3c039944fddfa328435e3a50570721347b531f6",
         "bc5c6c4795950a54aa9c59187135550a1efe2ae7ce60ef0df6768b97ca812235"),
        ("src/kosmickrisp/vulkan/kk_queue.h",
         "0c11d54026628d4e31230bef7617222ec5539c62266117320710dc7be99737ce",
         "77f3d6297e0f7cbb4ca7c2184defe10df9544ce52eb6598b4e8df74006c06778"),
        ("src/kosmickrisp/vulkan/kk_query_pool.c",
         "c9573b87ec0dfc871993993f10a64fa1d7c375adaf27a56fdc8c32f87cb57895",
         "bc0dd51c0e14d46a95b67f40eb6acabcc9d859af07a6c4a3683c8a90093c7193"),
    ],
};

// Apply after PRESENT. Build with command_graph_source set to mesa_graph.cpp.
const GRAPH: Driver = Driver {
    patch: include_bytes!("mesa-graph.patch"),
    digest: "2e082fafe51a47731b46d1c5c5e66a00317b066800a7c244be60e4072e9c7fb6",
    files: &[
        ("src/vulkan/wsi/wsi_common_private.h",
         "16143026772092daefc459fd3ac9db14fdcd3e4d3ccdaf1a34ff7dab268ad2a3",
         "427dfc5c78b8008aabf64dce7df89f304a2daaab065964fe8a053d2068e6aca6"),
        ("src/vulkan/wsi/wsi_common.c",
         "bdb690026bff02786f5c45697c95871a39f7ad6677c59b21c851a76a4115f24d",
         "19a379bd5be7be09014e293ef37e54b78722e7dc66b867d28ad94fd0ee720c95"),
        ("src/vulkan/wsi/wsi_common_metal.c",
         "c57060e9394c6eadebfe4b7664c220d7f8e49aa983415d44ce0a003f9de894a0",
         "f7f036eb8a4c3ce29b0586be70cd291050f98c74b4e3a437ec3bd3df07d81f54"),
        ("src/kosmickrisp/vulkan/meson.build",
         "20d839aa6256d1754a5fe54bdc82768945814eaced1d6cd13c9cf3642310c592",
         "f9554c42f41cb449a5187e039c2d8c7cdd04e6b453e2f04ee339c8623f301a9b"),
        ("src/vulkan/wsi/wsi_common.h",
         "d807d0cd8a8c8ca1606de0cc10ca145aba211553af54770c896c3304ac5f180d",
         "a8c3d9fac585466b4230b3326ab32ecc963392a880dd517cfe076c7761bd0f7b"),
        ("src/kosmickrisp/vulkan/kk_wsi.c",
         "b2af6892074ca2e8cddc4db763fb7037d6bfe6cfd89cd835b93c4b712167b3ee",
         "346ab0c1d8ec1dfb9fcc20038d65cfe8f5bce6e0c08aa4f6ac40a1ef63edeb36"),
    ],
};

// Private queue trial. Keep graph-only builds on the original submission path.
const SUBMIT: Driver = Driver {
    patch: include_bytes!("mesa-submit.patch"),
    digest: "93144a4faab464a72f4690eaa965c7434364f0264e4006ec3b592613e3e3a01c",
    files: &[
        ("src/kosmickrisp/vulkan/kk_queue.c",
         "b0ec1611cf2cd2ed5f6b381c2bc302a2a30e0f17555096245abd437a504baa89",
         "1e987a401a8509b3a15eadf070f011fdc7e880e1e794e0261d9436882b8b7931"),
        ("src/kosmickrisp/vulkan/kk_queue.h",
         "77f3d6297e0f7cbb4ca7c2184defe10df9544ce52eb6598b4e8df74006c06778",
         "6f690f8bb85b9da594223829ea9da734b8117d5dd7fd0efdd9d03b6f158bccb7"),
        ("src/kosmickrisp/vulkan/kk_cmd_buffer.c",
         "9abb9d2e1b93993c9d67ecce07f32cdcc38b0ad19e0b1dcbb4bbe10b23f40184",
         "c52334ff644ad23d4b69e078088723b505971190d7c01724848aaa71de561669"),
    ],
};

const D3D12: Driver = Driver {
    patch: include_bytes!("shadow-d3d12.patch"),
    digest: "6b67ce061c3d24336b73c72a23d452086f753e8b48c94bc300e82cf83bbfe6c8",
    files: &[("src/microsoft/vulkan/dzn_cmd_buffer.c",
              "d57ff2fa9bc755fd759c17dc740d999f83032e1fed1779d28f641678107c38e9",
              "752bd9d2bf971384cdcacf04d3ed7241a3c561786a1ff1d67da7a6c6c44fd33c")],
};

fn check_bytes(data: &[u8], expected: &str, name: &str) -> io::Result<()> {
    let mut sha = Command::new("shasum").args(["-a", "256"])
        .stdin(Stdio::piped()).stdout(Stdio::piped()).spawn()?;
    sha.stdin.take().unwrap().write_all(data)?;
    let output = sha.wait_with_output()?;
    if !output.status.success() || !output.stdout.starts_with(expected.as_bytes()) {
        return Err(Error::other(format!("unexpected digest for {name}")));
    }
    Ok(())
}

fn verify(root: &Path, driver: &Driver, applied: bool) -> io::Result<()> {
    for &(file, base, changed) in driver.files {
        let path = root.join(file);
        if path.canonicalize()? != path || !path.is_file() {
            return Err(Error::other(format!("redirected input {file}")));
        }
        check_bytes(&fs::read(path)?, if applied { changed } else { base }, file)?;
    }
    Ok(())
}

fn main() -> io::Result<()> {
    let args: Vec<_> = env::args().skip(1).collect();
    let usage = "shadow_driver metal|present|graph|submit|d3d12 apply|verify|restore <Mesa export>";
    let [target, action, directory] = &args[..] else { return Err(Error::other(usage)) };
    let driver = match target.as_str() {
        "metal" => &METAL,
        "present" => &PRESENT,
        "graph" => &GRAPH,
        "submit" => &SUBMIT,
        "d3d12" => &D3D12,
        _ => return Err(Error::other(usage)),
    };
    let root = Path::new(directory).canonicalize()?;
    if root.join(".git").exists() {
        return Err(Error::other("use an isolated source export"));
    }
    check_bytes(driver.patch, driver.digest, "driver patch")?;
    if target == "submit" && action != "restore" {
        verify(&root, &GRAPH, true)?;
    }
    if target == "graph" && action == "restore" {
        verify(&root, &SUBMIT, false)?;
    }
    match action.as_str() {
        "verify" => verify(&root, driver, true)?,
        "apply" | "restore" => {
            let reverse = action == "restore";
            verify(&root, driver, reverse)?;
            let mut git = Command::new("git");
            git.current_dir(&root)
                .env_remove("GIT_DIR").env_remove("GIT_WORK_TREE")
                .env("GIT_CEILING_DIRECTORIES", root.parent().unwrap_or(&root))
                .args(["-c", "core.autocrlf=false", "apply", "--no-index"]);
            if reverse { git.arg("-R"); }
            let mut child = git.arg("-").stdin(Stdio::piped()).spawn()?;
            child.stdin.take().unwrap().write_all(driver.patch)?;
            if !child.wait()?.success() {
                return Err(Error::other("Mesa patch failed"));
            }
            verify(&root, driver, !reverse)?;
        }
        _ => return Err(Error::other(usage)),
    }
    println!("SHADOW_DRIVER_PASS {target} {action}");
    Ok(())
}
