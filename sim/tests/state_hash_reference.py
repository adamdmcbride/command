#!/usr/bin/env python3
"""Version 2 of the state hash once more, from its description in
core/include/barsim/state_hash.h. Prints the hashes of some word lists that
tests/test_state_hash.inc has as numbers: state_hash_reference.py"""
M = (1 << 64) - 1
P1, P2, P3 = 0x9E3779B185EBCA87, 0xC2B2AE3D27D4EB4F, 0x165667B19E3779F9


def rotl(v, n):
    return ((v << n) | (v >> (64 - n))) & M


def state_hash(words):
    lanes = [P1 ^ 2, (P2 + 2) & M, P3 ^ P1, P2 ^ P3]
    padded = words + [0] * (-len(words) % 8)
    for at in range(0, len(padded), 2):
        value = padded[at] | padded[at + 1] << 32
        lane = at // 2 % 4
        lanes[lane] = rotl((lanes[lane] + value * P2) & M, 31) * P1 & M
    h = (len(words) ^ P3) * P1 & M
    for lane in lanes:
        h = (rotl((h ^ lane) * P2 & M, 29) * P1 + P3) & M
    h = (h ^ h >> 33) * P2 & M
    h = (h ^ h >> 29) * P3 & M
    return h ^ h >> 32


if __name__ == "__main__":
    for count in (0, 1, 7, 8, 9, 511, 512, 513, 2000):
        print(count, "%016x" % state_hash([(i * 2654435761 + 12345) & 0xFFFFFFFF for i in range(count)]))
