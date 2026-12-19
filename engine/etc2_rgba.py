"""Bake a checksum-pinned linear UASTC atlas to native ETC2 RGBA with the same mip chain."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile


def bake(source, expected):
    data = source.read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError("source digest changed")
    if len(data) < 80 or data[:12] != b"\xabKTX 20\xbb\r\n\x1a\n":
        raise ValueError("expected KTX2")
    fmt, _, width, height, depth, layers, faces, levels, _, dfd = struct.unpack_from("<10I", data, 12)
    if (fmt, depth, layers, faces) != (0, 0, 0, 1) or data[dfd+12:dfd+15:2] != bytes([166, 1]):
        raise ValueError("expected a linear-tagged 2D UASTC source")
    if not width or not height or max(width, height) > 8192 or levels != max(width, height).bit_length():
        raise ValueError("expected a complete mip chain")
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        (path / "atlas.ktx2").write_bytes(data)
        subprocess.run(["basisu", "-unpack", "-format_only", "1", "-ktx_only", "-file", "atlas.ktx2"],
                       cwd=tmp, check=True, stdout=subprocess.DEVNULL, timeout=90)
        result = (path / "atlas_transcoded_ETC2_RGBA_layer_0000.ktx").read_bytes()
    # KTX1 little endian, GL_COMPRESSED_RGBA8_ETC2_EAC. Reject lost alpha or mip levels.
    if len(result) < 64 or result[:12] != b"\xabKTX 11\xbb\r\n\x1a\n" or struct.unpack_from("<12I", result, 12) != (
            0x04030201, 0, 1, 0, 0x9278, 0x1908, width, height, 0, 0, 1, levels):
        raise ValueError("unexpected ETC2 header")
    offset = 64 + struct.unpack_from("<I", result, 60)[0]
    for i in range(levels):
        blocks = ((max(width >> i, 1) + 3) // 4) * ((max(height >> i, 1) + 3) // 4)
        if offset + 4 > len(result) or struct.unpack_from("<I", result, offset)[0] != 16 * blocks:
            raise ValueError(f"invalid size at mip {i}")
        offset += 4 + 16 * blocks
    if offset != len(result):
        raise ValueError("incomplete or oversized payload")
    return result, dict(source_sha256=expected, sha256=hashlib.sha256(result).hexdigest(),
                        format="ETC2_RGBA8", width=width, height=height, levels=levels, bytes=len(result))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("sha256")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    payload, manifest = bake(args.source, args.sha256)
    with args.output.open("xb") as file:
        file.write(payload)
    print(json.dumps(manifest, sort_keys=True))
