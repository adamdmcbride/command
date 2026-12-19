"""Exercise the pure receipt check without loading Vulkan."""
import ast
from pathlib import Path
import unittest


class Identity(unittest.TestCase):
    def test_mapping(self):
        tree = ast.parse(Path(__file__).with_name("vulkan-identity.py").read_text())
        tree.body = [node for node in tree.body if isinstance(node, ast.FunctionDef) and node.name == "verify_identity"]
        scope = {"Path": Path}
        exec(compile(tree, "<identity>", "exec"), scope)
        check = scope["verify_identity"]
        root = "/opt/command-os/mesa27/"
        so = root + "lib/libvulkan_broadcom.so"
        dev = dict(name="V3D 7.1.10.2", vendor="0x14e4", driverID=19, driverName="V3DV Mesa",
                   driverInfo="Mesa 27.0.0-devel (git-4e819fcaa2)")
        check([so], [dev], root, "27.0.0-devel")
        check(["/opt/command-os/pi-gpu/usr/lib/aarch64-linux-gnu/libvulkan_broadcom.so"],
              [dict(dev, driverInfo="Mesa 26.2.8")], "/opt/command-os/pi-gpu/", "26.2.8")
        for bad in [[], [so, so + ".old"], ["/tmp" + so], [so + ".old"], ["(deleted)"],
                    [so.replace("mesa27/", "mesa270/")], [root + "../libvulkan_broadcom.so"]]:
            with self.assertRaises(ValueError):
                check(bad, [dev], root, "27.0.0-devel")
        for delta in [dict(driverID=0), dict(driverName="other"), dict(vendor="0"),
                      dict(name="CPU"), dict(driverInfo="Mesa 27.0.0-devel2")]:
            with self.assertRaises(ValueError):
                check([so], [dict(dev, **delta)], root, "27.0.0-devel")


if __name__ == "__main__":
    unittest.main()
