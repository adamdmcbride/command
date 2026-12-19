import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import desync_compare as dc


def report(player):
    a, b = "a" * 16, "b" * 16
    own = b if player else a
    parts = " ".join(k + " " + (own if k == "economy" else a) for k in dc.SECTIONS)
    row = f"frame 701 hash {own} {parts}"
    return dict(identity=dict(version="v1", simulation="core", data="map"),
                match="0"*16, frame=700, seed=123, this_player=player, player_out_of_step=1,
                expected=a, got=b, this_hash=own, hashes=["700 " + own],
                sections=[row.replace("701", "702").replace("hash " + own, "hash " + "c"*16), row])


class Comparison(unittest.TestCase):
    def test_shared_frame_by_hash(self):
        first = dc.compare(report(0), report(1))
        self.assertEqual(first, dc.compare(report(1), report(0)))
        self.assertEqual(first, dict(lockstep_frame=700, simulation_frame=701,
                                     different_sections=["economy"], localized=True))

    def test_unlocalized(self):
        b = report(1)
        b["sections"][1] = b["sections"][1].replace("economy "+"b"*16, "economy "+"a"*16)
        self.assertFalse(dc.compare(report(0), b)["localized"])

    def test_incompatible(self):
        for key, value in (("identity", dict(version="v1", simulation="other", data="map")), ("seed", 1), ("match", "f"*16), ("this_player", 0), ("frame", 699),
                           ("hashes", []), ("sections", []), ("expected", "d"*16),
                           ("hashes", ["700 "+"b"*16]*2), ("frame", True), ("player_out_of_step", 0)):
            with self.subTest(key=key), self.assertRaises(ValueError):
                dc.compare(report(0), dict(report(1), **{key: value}))

    def test_ambiguous(self):
        row = report(1)["sections"][1]
        for rows in ([row, row], [row, row.replace("701", "702")], [row.replace("701", "1001")],
                     [row.replace("lua", "units")], [row[:-1]], [row + " extra"], [None]):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                dc.compare(report(0), dict(report(1), sections=rows))

    def test_units(self):
        def units(mover):
            rows = ["frame 701 units 2"]
            for uid in (7, 9):
                parts = {p: "%016x" % (n + 1) for n, p in enumerate(dc.UNIT_PARTS)}
                if uid == 9:
                    parts["mover"] = mover
                rows.append("unit %d team 0 armpw digest %016x pos 1 2 3 health 100 | " % (uid, uid if uid == 7 else int(mover, 16))
                            + " | ".join("%s %s" % (p, parts[p]) for p in dc.UNIT_PARTS))
            return rows
        a, b = dict(report(0), units=units("e" * 16)), dict(report(1), units=units("f" * 16))
        found = dc.compare(a, b)
        self.assertEqual(found["different_sections"], ["economy"])
        self.assertTrue(found["units_compared"])
        self.assertEqual([(u["unit"], u["parts"]) for u in found["different_units"]], [(9, ["mover"])])
        self.assertEqual((found["units_only_in_a"], found["units_only_in_b"]), ([], []))
        later = dict(b, units=[b["units"][0].replace("701", "702")] + b["units"][1:])
        self.assertFalse(dc.compare(a, later)["units_compared"])
        self.assertNotIn("units_compared", dc.compare(report(0), b))
        for rows in (["frame 701 units 3"] + b["units"][1:], [b["units"][0], b["units"][1].replace(" | mover", " | movers")],
                     [b["units"][0], b["units"][1], b["units"][1]]):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                dc.compare(a, dict(b, units=rows))

    def test_duplicate_json(self):
        with self.assertRaises(ValueError):
            dc.unique([("hashes", []), ("hashes", [])])


if __name__ == "__main__":
    unittest.main()
