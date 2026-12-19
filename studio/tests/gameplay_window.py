"""Exercise the real macOS desktop window. Run: python3 tests/gameplay_window.py dist/ces"""
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

test = Path(__file__).resolve().with_suffix(".gd")
ces = Path(sys.argv[1]).resolve(strict=True)
with tempfile.TemporaryDirectory(prefix="ces-window-") as folder:
    root = Path(folder)
    package = root / 'Fixture "one"'
    package.mkdir()
    fields = [{"key": key, "label": key, "type": kind}
              for key, kind in (("player", "string"), ("tick", "integer"), ("replay", "file"))]
    (package / "addon.json").write_text(json.dumps({
        "schema": 1, "id": "window-test", "name": "Window regression",
        "actions": ["configure"], "parameters": {"configure": fields},
    }))
    runner = package / "runner"
    runner.write_text('#!/usr/bin/env python3\nimport json,os,sys\n'
                      'options=json.load(sys.stdin)\n'
                      'print(json.dumps({"ok":type(options["tick"]) is int,"options":options,"config":os.environ["CES_ADDON_CONFIG"]}))\n')
    runner.chmod(0o755)
    bad, config, replay = (root / name for name in ("bad.json", 'Config "é".json', 'Replay "é".sdfz'))
    bad.write_text("[]")
    config.write_text("{}")
    replay.touch()
    registry = root / "registry"
    env = dict(os.environ, CES_GAMEPLAY_ADDONS=str(registry), CES_TEST_INPUTS=json.dumps({
        "package": str(package), "bad_config": str(bad), "config": str(config.resolve()),
        "replay": str(replay), "player": 'Zoë "one" $HOME & co.',
    }))
    launch = subprocess.run([ces, "addon", "window"], env=env, check=True, capture_output=True, text=True)
    pid = json.loads(launch.stdout)["pid"]
    try:
        time.sleep(1)
        os.kill(pid, 0)
    finally:
        try:
            os.kill(pid, signal.SIGTERM)
        except ProcessLookupError:
            pass
    check = subprocess.run([ces, "--path", registry / "studio-window", "--script", test],
                           env=env, capture_output=True, text=True, timeout=30)
    log = check.stdout + check.stderr
    print(log, end="")
    if check.returncode or "GAMEPLAY_WINDOW_PASS" not in log or "ERROR:" in log:
        sys.exit(1)
