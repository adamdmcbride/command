import unittest

from check_kit import inspect_help


class KitTest(unittest.TestCase):
    def test_only_mac_display_counts(self):
        banner = 'Godot Engine v4.8.rc.custom_build.fixture\n'
        line = '\x1b[92m--display-driver <driver>\x1b[0m  ["macos" ("metal", "dummy"), "other" ("vulkan")].'
        self.assertEqual(inspect_help(banner + line), ("4.8.rc.custom_build.fixture", ["metal", "dummy"]))
        self.assertIn("vulkan", inspect_help(banner + line.replace('"metal"', '"vulkan"'))[1])

    def test_incomplete_help_is_unknown(self):
        with self.assertRaises(ValueError):
            inspect_help('Godot Engine v4.8\n--rendering-driver vulkan')


if __name__ == "__main__":
    unittest.main()
