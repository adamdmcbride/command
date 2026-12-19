"""Host-side regression for Linux ARM64 plugin unload. No target execution."""
import struct
import unittest

from check_dso import check


def fixture(size, names=b"__cxa_atexit\0__cxa_finalize\0", extra=()):
    data = bytearray(512)
    data[:6] = b"\x7fELF\x02\x01"
    struct.pack_into("<HH", data, 16, 3, 183)
    struct.pack_into("<Q", data, 32, 64)
    struct.pack_into("<HH", data, 54, 56, 2)
    struct.pack_into("<II6Q", data, 64, 1, 4, 0, 0, 0, 512, 512, 8)
    struct.pack_into("<II6Q", data, 120, 2, 4, 176, 176, 0, 128, 128, 8)
    data[320:320 + len(names)] = names
    tags = [(5, 320), (10, len(names)), (26, 400), (28, size), *extra]
    for i, pair in enumerate(tags):
        struct.pack_into("<QQ", data, 176 + i * 16, *pair)
    return data


class UnloadTest(unittest.TestCase):
    def test_missing(self):
        for data in (fixture(0), fixture(8, b"__cxa_atexit\0")):
            with self.assertRaisesRegex(ValueError, "missing unload"):
                check(data, False)

    def test_shim_once(self):
        check(fixture(8), True)
        for data in (fixture(16), fixture(8, extra=[(13, 408)])):
            with self.assertRaisesRegex(ValueError, "extra finalizer"):
                check(data, True)

    def test_normal_crt(self):
        check(fixture(16, extra=[(13, 408)]), False)


if __name__ == "__main__":
    unittest.main()
