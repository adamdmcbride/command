"""Exercise PvE capture alignment, missing combat events and empty evidence. From Codex's eb8c50c49."""
import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python3 -I leaves the folder out)
import test_pve_readiness as pve


class TestPveComparison(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.native = self.folder / "native.jsonl"
        self.oracle = self.folder / "oracle.jsonl"
        self.frames = 50
        limit = patch.object(pve, "FRAMES", self.frames)
        limit.start()
        self.addCleanup(limit.stop)
        self.a = [{"f": f, "u": [], "rng": f} for f in range(self.frames)]
        self.a[0]["rngResyncs"] = 0
        self.a[4]["uc"] = [[17, 20, 1, 30, 0, 40, 0], [18, 21, 1, 20, 0, 60, 0]]
        shot = [4, 99, 30, 0, 40, 5, 0, 7, 17]
        self.a[5]["pjs"] = [shot]
        self.a[47]["td0"] = [0]
        self.a[48]["go"] = [1]
        self.b = [{"f": f, "u": []} for f in range(self.frames)]
        self.b[5].update(uc=copy.deepcopy(self.a[4]["uc"]), pj=[shot])
        self.b[47]["td"] = [0]
        self.b[49]["go"] = [1]
        (self.folder / "oracle_rng.json").write_text(json.dumps({
            "startEngineFrame": 0, "positions": [None] * 46 + list(range(46, self.frames))
        }))

    def check(self):
        for path, rows, source in [(self.native, self.a, "barsim"), (self.oracle, self.b, "recoil_oracle")]:
            header = {"schema": "barsim.trace.v1", "source": source, "frames": self.frames, "startEngineFrame": 0,
                      "unitIds": []}
            path.write_text("\n".join(json.dumps(row) for row in [header, *rows]))
        return pve.compare_match(self.native, self.oracle, {20: "queen", 21: "swarmer"})

    def test_reference_wave_and_outcome(self):
        self.assertEqual(self.check()["issues"], {})

    def test_missing_shot_reports_its_owner(self):
        del self.a[5]["pjs"]
        problem = self.check()["issues"]["projectile"]
        self.assertEqual((problem["native_frame"], problem["oracle_frame"], problem["owner_id"]), (4, 5, 17))

    def test_no_wave_no_winner_and_truncation(self):
        self.a[4].pop("uc")
        self.a[48].pop("go")
        self.assertEqual(set(self.check()["issues"]), {"spawn", "team_1_spawns", "outcome", "team_1_first_shot"})
        self.b.pop()
        with self.assertRaisesRegex(ValueError, "missing or malformed frame 49"):
            self.check()


if __name__ == "__main__":
    unittest.main()
