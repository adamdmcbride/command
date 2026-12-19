"""CLI regression tests for the recorded RNG position gate."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


COMPARATOR = Path(__file__).with_name("compare_traces.py")


class RngGateTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.folder = Path(self.tmp.name)
        self.native = self.folder / "native.jsonl"
        self.oracle = self.folder / "oracle_trace.jsonl"
        self.sidecar = self.folder / "oracle_rng.json"
        self.positions = [8, 9, 13, 17]
        self.write_trace(self.native, "barsim", range(4))
        self.write_trace(self.oracle, "recoil_oracle", range(4))
        self.write_sidecar(self.positions)

    def write_trace(self, path, source, frames, **overrides):
        rows = [{"source": source, "schema": "barsim.trace.v1", "frames": 4, "startEngineFrame": 0}]
        for frame in frames:
            row = {"f": frame, "u": []}
            if source == "barsim":
                row["rng"] = self.positions[frame]
                if frame == 0:
                    row["rngResyncs"] = 2
            if frame == 2:
                row.update(overrides)
            rows.append(row)
        path.write_text("".join(json.dumps(row) + "\n" for row in rows))

    def write_sidecar(self, positions, start=0):
        self.sidecar.write_text(json.dumps({"positions": positions, "startEngineFrame": start}))

    def compare(self, *args):
        return subprocess.run([sys.executable, str(COMPARATOR), str(self.native), str(self.oracle), *args],
                              capture_output=True, text=True)

    def test_complete(self):
        result = self.compare("--require-rng", "--shift", "1", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        rng = json.loads(result.stdout)["rng"]
        self.assertEqual((rng["frames_compared"], rng["frames_differ"], rng["draws_native"]), (4, 0, 9))
        self.assertEqual(rng["resyncs_before_scenario"], 2)

    def test_difference_is_diagnostic_by_default(self):
        self.write_trace(self.native, "barsim", range(4), rng=14)
        for options, status in [((), 0), (("--require-rng",), 1)]:
            result = self.compare("--json", *options)
            self.assertEqual(result.returncode, status, result.stderr)
            rng = json.loads(result.stdout)["rng"]
            self.assertEqual((rng["frames_differ"], rng["first_differing_frame"]), (1, 2))
        result = self.compare("--require-rng")
        self.assertEqual(result.returncode, 1)
        self.assertIn("first differing frame 2 (native at 14, engine at 13)", result.stdout)

    def test_prefix_is_explicit(self):
        self.write_sidecar([None, None, 13, 17])
        self.assertNotEqual(self.compare("--require-rng").returncode, 0)
        result = self.compare("--require-rng-from", "2", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)["rng"]["frames_compared"], 2)
        self.assertNotEqual(self.compare("--require-rng-from", "3").returncode, 0)

    def test_missing_and_incomplete_recordings(self):
        self.sidecar.unlink()
        self.assertEqual(self.compare("--json").returncode, 0)
        self.assertNotEqual(self.compare("--require-rng").returncode, 0)
        for positions in ([], self.positions[:-1], [8, None, 13, 17], [8, 9, 13, None], [None] * 4):
            with self.subTest(positions=positions):
                self.write_sidecar(positions)
                self.assertNotEqual(self.compare("--require-rng").returncode, 0)
        self.write_sidecar(self.positions, start=30)
        self.assertNotEqual(self.compare("--require-rng").returncode, 0)

    def test_header_and_frame_coverage(self):
        for source, path in (("barsim", self.native), ("recoil_oracle", self.oracle)):
            for frames in ([0, 1, 2], [0, 2, 3], [0, 1, 1, 2, 3], [1, 0, 2, 3]):
                with self.subTest(source=source, frames=frames):
                    self.write_trace(path, source, frames)
                    self.assertNotEqual(self.compare("--require-rng").returncode, 0)
            self.write_trace(path, source, range(4))

    def test_incomplete_native_rng(self):
        for value in (None, False, -1, "13", 13.0):
            with self.subTest(value=value):
                self.write_trace(self.native, "barsim", range(4), rng=value)
                self.assertNotEqual(self.compare("--require-rng").returncode, 0)
        self.write_trace(self.native, "barsim", range(4))
        self.native.write_text(self.native.read_text().replace(', "rngResyncs": 2', ''))
        self.assertNotEqual(self.compare("--require-rng").returncode, 0)

    def test_unsupported_cutoff_cannot_pass(self):
        self.write_trace(self.native, "barsim", range(4), unsupported=[[42, "unknown"]])
        self.assertNotEqual(self.compare("--require-rng").returncode, 0)


if __name__ == "__main__":
    unittest.main()
