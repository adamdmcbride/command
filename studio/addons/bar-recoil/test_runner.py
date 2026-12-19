import json
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest

PACKAGE = Path(__file__).resolve().parent
runner = runpy.run_path(str(PACKAGE / "runner"))


class BarAddonTests(unittest.TestCase):
    def test_snapshot_inputs_stay_in_recordings(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            recordings = root / "games"
            recordings.mkdir()
            external = root / "outside.sdfz"
            external.touch()
            (recordings / "alias.sdfz").symlink_to(external)
            for name in ("../outside.sdfz", "alias.sdfz", str(external)):
                with self.assertRaises(ValueError):
                    runner["file_in"](recordings, name, (".sdfz",))

    def test_source_rows_are_seat_specific_and_unambiguous(self):
        with tempfile.TemporaryDirectory() as temp:
            sample = Path(temp) / "engine-sync.tsv"
            sample.write_text("1 0 deadbeef\n0 0 0000000a\n")
            self.assertEqual(runner["read_answers"](sample, 0), {0: "0000000a"})
            for text in ("0 1 0000000a\n0 1 0000000a\n", "0 -1 00000000\n", "0 0 beep\n", "0 0 f\n"):
                sample.write_text(text)
                with self.assertRaises(ValueError):
                    runner["read_answers"](sample, 0)
            sample.write_text("0 a\n")
            self.assertEqual(runner["read_answers"](sample), {0: "0000000a"})

    def test_tick_zero_holes_and_orders_at_first_difference(self):
        order = ["command", 1, 10, 0, 0, [1.0, 2.0, 3.0]]
        scenario = {"net": {"frames": [[1, [order]], [3, [["select", 1, [11]]]]]}}
        native = {0: "00000001", 1: "00000002", 2: "00000003"}
        self.assertIsNone(runner["first_difference"](native, native, 2, scenario))
        for tick in range(3):
            other = dict(native)
            del other[tick]
            first = runner["first_difference"](native, other, 2, scenario)
            self.assertEqual((first["tick"], first["stock"]), (tick, None))
            self.assertEqual(first["recent_orders"], [] if tick == 0 else [{"tick": 1, "order": order}])
        other = dict(native)
        other[1] = "000000a0"
        self.assertEqual(runner["first_difference"](native, other, 2, scenario)["tick"], 1)

    def test_private_player_join_only(self):
        self.assertEqual(runner["endpoint"]({"host": "127.0.0.1", "player": "Armada"}), ("127.0.0.1", 8452, "Armada"))
        for options in ({"host": "8.8.8.8", "player": "A"}, {"host": "localhost", "player": "A"},
                        {"host": "127.0.0.1", "port": True, "player": "A"}, {"host": "127.0.0.1", "player": ""}):
            with self.assertRaises(ValueError):
                runner["endpoint"](options)

    def test_short_requested_prefix_still_verifies_the_recordings_other_echoes(self):
        responses = [(0, 0, 10, 1), (1, 0, 20, 1), (0, 60, 15, 61)]
        trace = {0: "0000000a", 60: "0000000f"}
        self.assertEqual(runner["check_echoes"](responses, trace, 0, 0), 2)
        for missing_or_unrelated in ({0: "0000000a"}, {0: "0000000a", 60: "0000000b"}):
            with self.assertRaises(ValueError):
                runner["check_echoes"](responses, missing_or_unrelated, 0, 0)

    def test_play_refused_before_session_or_player(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for name in ("engine/sim/oracle", "data", "project", "media/packages", "media/pool"):
                (root / name).mkdir(parents=True)
            for name in ("engine/sim/oracle/demo.py", "data/defs.json", "project/project.godot"):
                (root / name).touch()
            player = root / "old-player"
            player.write_text('#!/bin/sh\n: > "$HOME/player-called"\n')
            player.chmod(0o700)
            cfg = root / "config.json"
            paths = dict(engine_root="engine", native_data="data", project="project",
                         stock_data="media", godot=player.name)
            original = json.dumps({key: str(root / path) for key, path in paths.items()})
            cfg.write_text(original)
            for options in ({}, {"host": "127.0.0.1", "player": "Fixture"}):
                with self.subTest(options=options):
                    run = subprocess.run([PACKAGE / "runner", "play"], input=json.dumps(options),
                                         text=True, capture_output=True, timeout=5,
                                         env=dict(PATH=os.environ["PATH"], HOME=temp, TMPDIR=temp,
                                                  CES_ADDON_CONFIG=str(cfg)))
                    self.assertFalse((root / "player-called").exists(), "legacy player invoked")
                    self.assertFalse((root / "bar-recoil-sessions").exists())
                    self.assertEqual(run.returncode, 1)
                    self.assertEqual(json.loads(run.stdout), {
                        "ok": False, "error": "BAR Play requires verified Studio player selection"})
                    self.assertEqual(cfg.read_text(), original)

    def test_replay_without_player_checks_native_answers(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            oracle = root / "sim/oracle"
            oracle.mkdir(parents=True)
            (oracle / "demo.py").write_text("""from types import SimpleNamespace
def load(path): return SimpleNamespace(script="", header={"gameID":"fixture", "complete":True})
def build_scenario(obj, data): return {"frames":1, "engine":"2026.09.03", "net":{"frames":[]}}, None, []
def parse_script(script): return {"gametype":"fixture", "mapname":"fixture"}
def sections(game, key): return [(0, {"name":"fixture"})]
def sync_responses(data): return [(0, 0, 1, None)]
""")
            (root / "demo.sdfz").touch()
            (root / "answers.tsv").write_text("0 0 00000001\n")
            native = root / "barsim_run"
            native.write_text("""#!/bin/sh
set -eu
test "$1" = --recoil-exact
test -f "$3"
printf %s "$ANSWER" > "$HOME/native-called"
echo "0 $ANSWER" > "${2#--sync-answers=}"
""")
            native.chmod(0o700)
            cfg = root / "config.json"
            cfg.write_text(json.dumps(dict(engine_root=temp, native_data=temp,
                                           recordings=temp, runner=str(native))))
            for answer, success in [("1", True), ("2", False)]:
                with self.subTest(answer=answer):
                    run = subprocess.run([PACKAGE / "runner", "replay"], text=True, capture_output=True,
                                         input=json.dumps(dict(demo="demo.sdfz", checksums="answers.tsv")),
                                         timeout=5, env=dict(PATH=os.environ["PATH"], HOME=temp, TMPDIR=temp,
                                                             CES_ADDON_CONFIG=str(cfg), ANSWER=answer))
                    self.assertTrue((root / "native-called").is_file(), run.stdout + run.stderr)
                    self.assertEqual((root / "native-called").read_text(), answer)
                    self.assertEqual(run.returncode, 0 if success else 1)
                    reply = json.loads(run.stdout)
                    self.assertIs(reply["ok"], success)
                    self.assertEqual(reply["matched_prefix"], int(success))
                    if not success:
                        self.assertEqual(reply["first_difference"]["tick"], 0)
                    self.assertFalse((root / "bar-recoil-sessions").exists())

    def test_cli_rejects_unrecognized_options(self):
        with tempfile.TemporaryDirectory() as temp:
            config = Path(temp) / "config.json"
            config.write_text("{}")
            run = subprocess.run([PACKAGE / "runner", "play"], input='{"extra":1}', text=True,
                                 env=dict(os.environ, CES_ADDON_CONFIG=str(config)), capture_output=True)
            self.assertNotEqual(run.returncode, 0)
            self.assertFalse(json.loads(run.stdout)["ok"])


if __name__ == "__main__":
    unittest.main()
