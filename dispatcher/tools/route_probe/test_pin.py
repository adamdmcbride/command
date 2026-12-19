"""Run in a valid M5 capture. Mutate evidence in memory only."""
from pathlib import Path
from unittest.mock import patch

from verify_pin import verify

verify()
read = Path.read_text
for token, replacement in [
    ("with driver:", "missing selection:"),
    ("with driver: \"/", "with driver: \"/wrong/"),
    ("dyld[", "unmapped["),
    ('"marker_readback":true', '"marker_readback":false'),
]:
    def altered(path):
        text = read(path)
        if path == Path("loader-run/run.log"):
            return text.replace(token, replacement)
        return text

    with patch.object(Path, "read_text", altered):
        try:
            verify()
        except ValueError:
            print("Rejected", token)
        else:
            raise SystemExit("Unexpected acceptance: " + token)
