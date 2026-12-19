import json
from pathlib import Path
import tempfile
import unittest

from demo import DemoError, map_definition_files


class MapDefinitionsTest(unittest.TestCase):
    engine = "2026.09.03"
    game = "Beyond All Reason test-32224-d0f6d91"
    map_name = "Red Comet Remake 1.8"

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.map_dir = self.root / "maps/red_comet_remake_1_8"
        self.map_dir.mkdir(parents=True)
        self.units = {"schema": "barsim.defs.v1", "mapName": self.map_name,
                      "engine": self.engine, "game": self.game}
        self.combat = dict(self.units, schema="barsim.combatdefs.v1",
                           gameConstants={"mapName": self.map_name})

    def select(self, root=None):
        return tuple(map(Path, map_definition_files(root or self.root, self.map_name, self.engine, self.game)))

    def write(self, name, payload):
        (self.map_dir / name).write_text(json.dumps(payload))

    def test_legacy_and_variant_fallbacks(self):
        variant = self.root / "variants/legion"
        for root in (self.root, variant):
            self.assertEqual(self.select(root), (root / "defs.json", root / "combat_defs.json"))
        self.write("defs.json", self.units)
        self.write("combat_defs.json", self.combat)
        self.assertEqual(self.select(), (self.map_dir / "defs.json", self.map_dir / "combat_defs.json"))
        self.assertEqual(self.select(variant), (variant / "defs.json", variant / "combat_defs.json"))

    def test_partial_or_mismatched_export_is_rejected(self):
        self.write("defs.json", self.units)
        with self.assertRaises(DemoError):
            self.select()
        self.write("combat_defs.json", self.combat)
        for key in ("schema", "engine", "game", "mapName"):
            self.write("defs.json", dict(self.units, **{key: "different"}))
            with self.assertRaises(DemoError):
                self.select()
        self.write("defs.json", self.units)
        self.write("combat_defs.json", dict(self.combat, gameConstants={"mapName": "Angel Crossing 1.4"}))
        with self.assertRaises(DemoError):
            self.select()


if __name__ == "__main__":
    unittest.main()
