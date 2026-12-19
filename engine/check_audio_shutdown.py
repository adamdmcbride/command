"""Check that immediate shutdown with active voices releases their resources."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

PROBE = """extends SceneTree

func _initialize() -> void:
    await process_frame
    var sound := AudioStreamWAV.new()
    var data := PackedByteArray()
    data.resize(44100)
    sound.format = AudioStreamWAV.FORMAT_8_BITS
    sound.mix_rate = 44100
    sound.data = data
    var players := []
    for i in 32:
        var player := AudioStreamPlayer.new()
        root.add_child(player)
        player.stream = sound
        player.play()
        if not player.playing:
            quit(2)
            return
        players.append(player)
    print("ACTIVE_VOICES ", players.size())
    quit(0)
"""


def check(engine: Path):
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp).resolve()
        (project / "project.godot").write_text('config_version=5\n[application]\nconfig/name="VoiceExit"\n')
        (project / ".godot").mkdir()
        (project / ".godot/global_script_class_cache.cfg").write_text("list=[]\n")
        script = project / "exit.gd"
        script.write_text(PROBE)
        result = subprocess.run(
            [engine, "--headless", "--audio-driver", "Dummy", "--verbose",
             "--path", project, "--script", script],
            env=dict(os.environ, HOME=str(project)), capture_output=True, text=True, timeout=30,
        )
        log = result.stdout + result.stderr
        bad = [line for line in log.splitlines()
               if "ERROR:" in line or "Leaked instance:" in line or "instances were leaked" in line]
        if result.returncode or "ACTIVE_VOICES 32" not in log or bad:
            raise RuntimeError("\n".join(bad[:5]) or log[-1200:])
        print("PASS immediate exit with 32 active voices")


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve())
