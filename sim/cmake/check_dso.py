"""Check Linux ARM64 GDExtensions without loading target code on the build host."""
import struct
import sys
from pathlib import Path


def check(data, shim):
    if data[:6] != b"\x7fELF\x02\x01" or data[16:20] != b"\x03\x00\xb7\x00":
        raise ValueError("expected a little-endian AArch64 shared object")
    offset, = struct.unpack_from("<Q", data, 32)
    size, count = struct.unpack_from("<HH", data, 54)
    segments = [struct.unpack_from("<II6Q", data, offset + i * size) for i in range(count)]

    def read_at(address, length):
        for kind, _, start, va, _, used, _, _ in segments:
            if kind == 1 and va <= address and address + length <= va + used:
                pos = start + address - va
                return data[pos:pos + length]
        raise ValueError("unmapped ELF table")

    dynamic = {}
    for kind, _, start, _, _, used, _, _ in segments:
        if kind == 2:  # PT_DYNAMIC
            for tag, value in struct.iter_unpack("<QQ", data[start:start + used]):
                if tag == 0:
                    break
                dynamic[tag] = value
    # DT_STRTAB, DT_STRSZ, DT_FINI_ARRAY and DT_FINI_ARRAYSZ
    names = read_at(dynamic[5], dynamic[10]).split(b"\0")
    if b"__cxa_atexit" not in names:
        raise ValueError("expected C++ destructor registration")
    length = dynamic.get(28, 0)
    if b"__cxa_finalize" not in names or not dynamic.get(26) or not length or length % 8:
        raise ValueError("missing unload finalization. For Zig without CRT use -DCOMMAND_ZIG_NO_CRT=ON")
    read_at(dynamic[26], length)
    if shim and (length != 8 or 13 in dynamic):  # DT_FINI or multiple array entries
        raise ValueError("extra finalizer with Zig shim. Check for existing CRT support")


if __name__ == "__main__":
    try:
        check(Path(sys.argv[1]).read_bytes(), sys.argv[2] == "ON")
    except (OSError, ValueError, KeyError, struct.error) as error:
        sys.exit(f"{sys.argv[1]}: DSO check failed: {error}")
