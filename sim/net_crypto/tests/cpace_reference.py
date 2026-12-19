#!/usr/bin/env python3
"""CPace (draft-irtf-cfrg-cpace-21), ristretto255 and SHA-512, written from the
drafts' and RFC 9496's text with Python's integers and hashlib only: a reference
that shares nothing with the C++ or with libsodium.

  cpace_reference.py                       checks itself against vectors.txt
  cpace_reference.py BINARY [COUNT]        and net_crypto_tests against it on COUNT
                                           random cases (all inputs of every length)

Not constant time: for tests only."""
import hashlib
import hmac
import os
import random
import subprocess
import sys

P = 2**255 - 19
L = 2**252 + 27742317777372353535851937790883648493
D = -121665 * pow(121666, P - 2, P) % P
SQRT_M1 = pow(2, (P - 1) // 4, P)
DSI = b"CPaceRistretto255"


# ---- RFC 9496 ----

def negative(x):
    return (x % P) & 1


def absolute(x):
    x %= P
    return P - x if x & 1 else x


def sqrt_ratio_m1(u, v):
    r = u * pow(v, 3, P) * pow(u * pow(v, 7, P), (P - 5) // 8, P) % P
    check = v * r * r % P
    u %= P
    correct = check == u
    flipped = check == (-u) % P
    flipped_i = check == (-u * SQRT_M1) % P
    if flipped or flipped_i:
        r = r * SQRT_M1 % P
    return correct or flipped, absolute(r)


INVSQRT_A_MINUS_D = sqrt_ratio_m1(1, -1 - D)[1]
ONE_MINUS_D_SQ = (1 - D * D) % P
D_MINUS_ONE_SQ = (D - 1) ** 2 % P
# SQRT(a*d - 1) with a = -1: RFC 9496 names the root that is odd
SQRT_AD_MINUS_ONE = P - sqrt_ratio_m1(-D - 1, 1)[1]


def add(p, q):
    x1, y1, z1, t1 = p
    x2, y2, z2, t2 = q
    a, b = (y1 - x1) * (y2 - x2) % P, (y1 + x1) * (y2 + x2) % P
    c, d = 2 * t1 * t2 * D % P, 2 * z1 * z2 % P
    e, f, g, h = b - a, d - c, d + c, b + a
    return e * f % P, g * h % P, f * g % P, e * h % P


def mul(s, p):
    out = (0, 1, 1, 0)
    while s:
        if s & 1:
            out = add(out, p)
        p = add(p, p)
        s >>= 1
    return out


def decode(octets):
    s = int.from_bytes(octets, "little")
    if len(octets) != 32 or s >= P or negative(s):
        return None
    ss = s * s % P
    u1, u2 = (1 - ss) % P, (1 + ss) % P
    v = (-(D * u1 * u1) - u2 * u2) % P
    square, inv = sqrt_ratio_m1(1, v * u2 * u2 % P)
    den_x = inv * u2 % P
    den_y = inv * den_x * v % P
    x = absolute(2 * s * den_x)
    y = u1 * den_y % P
    t = x * y % P
    if not square or negative(t) or y == 0:
        return None
    return x, y, 1, t


def encode(p):
    x0, y0, z0, t0 = p
    u1 = (z0 + y0) * (z0 - y0) % P
    u2 = x0 * y0 % P
    inv = sqrt_ratio_m1(1, u1 * u2 * u2 % P)[1]
    den1, den2 = inv * u1 % P, inv * u2 % P
    z_inv = den1 * den2 * t0 % P
    if negative(t0 * z_inv):
        x, y, den = y0 * SQRT_M1 % P, x0 * SQRT_M1 % P, den1 * INVSQRT_A_MINUS_D % P
    else:
        x, y, den = x0, y0, den2
    if negative(x * z_inv):
        y = -y % P
    return absolute(den * (z0 - y)).to_bytes(32, "little")


def one_way_map(octets):
    def single(part):
        t = int.from_bytes(part, "little") & (2**255 - 1)
        r = SQRT_M1 * t * t % P
        u = (r + 1) * ONE_MINUS_D_SQ % P
        v = (-1 - r * D) * (r + D) % P
        square, s = sqrt_ratio_m1(u, v)
        s_prime = -absolute(s * t) % P
        c = P - 1 if square else r
        s = s if square else s_prime
        n = (c * (r - 1) * D_MINUS_ONE_SQ - v) % P
        w0, w1 = 2 * s * v % P, n * SQRT_AD_MINUS_ONE % P
        w2, w3 = (1 - s * s) % P, (1 + s * s) % P
        return w0 * w3 % P, w2 * w1 % P, w1 * w3 % P, w0 * w2 % P
    return encode(add(single(octets[:32]), single(octets[32:])))


_GY = 4 * pow(5, P - 2, P) % P
_GX = sqrt_ratio_m1(_GY * _GY - 1, D * _GY * _GY + 1)[1]
BASE = (_GX, _GY, 1, _GX * _GY % P)


# ---- the draft ----

def prepend_len(data):
    out, size = b"", len(data)
    while True:
        byte = size & 127
        size >>= 7
        out += bytes([byte | (128 if size else 0)])
        if not size:
            return out + data


def lv_cat(*parts):
    return b"".join(prepend_len(part) for part in parts)


def generator_string(prs, ci, sid):
    pad = max(0, 128 - 1 - len(prepend_len(prs)) - len(prepend_len(DSI)))
    return lv_cat(DSI, prs, bytes(pad), ci, sid)


def generator(prs, ci, sid):
    return one_way_map(hashlib.sha512(generator_string(prs, ci, sid)).digest())


def scalar_mult_vfy(scalar, octets):
    """None stands for G.I: the protocol aborts."""
    point = decode(octets)
    out = encode(mul(int.from_bytes(scalar, "little"), point)) if point else bytes(32)
    return None if out == bytes(32) else out


def transcript_ir(ya, ada, yb, adb):
    return lv_cat(ya, ada) + lv_cat(yb, adb)


def transcript_oc(ya, ada, yb, adb):
    a, b = lv_cat(ya, ada), lv_cat(yb, adb)
    return b"oc" + (a + b if a > b else b + a)


def isk(sid, k, transcript):
    return hashlib.sha512(lv_cat(DSI + b"_ISK", sid, k) + transcript).digest()


def tags(sid, key, ya, ada, yb, adb):
    mac_key = hashlib.sha512(b"CPaceMac" + sid + key).digest()
    return [hmac.new(mac_key, lv_cat(y, ad), hashlib.sha512).digest() for y, ad in ((ya, ada), (yb, adb))]


def run(prs, sid, ci, ada, adb, a, b):
    g = generator(prs, ci, sid)
    ya, yb = scalar_mult_vfy(a, g), scalar_mult_vfy(b, g)
    ka, kb = scalar_mult_vfy(a, yb), scalar_mult_vfy(b, ya)
    assert ka == kb and ka is not None
    ta, tb = tags(sid, isk(sid, ka, transcript_ir(ya, ada, yb, adb)), ya, ada, yb, adb)
    return ya, yb, ta, tb


# ---- checks ----

def vectors():
    groups = {}
    for line in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "vectors.txt")):
        words = line.split("#")[0].split()
        if words:
            groups.setdefault(words[0], []).append([bytes.fromhex(word) if word != "-" else b"" for word in words[1:]])
    return groups


def check_self():
    v = vectors()
    one = {name: rows[0][0] for name, rows in v.items() if len(rows) == 1 and len(rows[0]) == 1}
    checks = 0

    def same(got, want, what):
        nonlocal checks
        checks += 1
        assert got == want, what
    for index, (want,) in enumerate(v["multiple"]):
        same(encode(mul(index, BASE)), want, "multiple %d" % index)
        same(encode(decode(want)), want, "decode %d" % index)
    for (bad,) in v["invalid"]:
        same(decode(bad), None, bad.hex())
    for uniform, want in v["uniform"]:
        same(one_way_map(uniform), want, "uniform")
    for key, data, want in v["hmac"]:
        same(hmac.new(key, data, hashlib.sha512).digest()[:len(want)], want, "hmac")
    for data, want in v["lv"]:
        same(prepend_len(data), want, "lv")
    for ya, ada, yb, adb, want in v["transcript_ir"]:
        same(transcript_ir(ya, ada, yb, adb), want, "transcript")
    same(hashlib.sha512(generator_string(one["prs"], one["ci"], one["sid"])).digest(), one["hash"], "hash")
    g = generator(one["prs"], one["ci"], one["sid"])
    same(g, one["g"], "g")
    ya, yb = scalar_mult_vfy(one["ya"], g), scalar_mult_vfy(one["yb"], g)
    same((ya, yb), (one["Ya"], one["Yb"]), "Y")
    for k in (scalar_mult_vfy(one["ya"], yb), scalar_mult_vfy(one["yb"], ya)):
        same(k, one["K"], "K")
    ir, oc = [f(ya, one["ADa"], yb, one["ADb"]) for f in (transcript_ir, transcript_oc)]
    same(isk(one["sid"], one["K"], ir), one["ISK_IR"], "ISK_IR")
    same(isk(one["sid"], one["K"], oc), one["ISK_SY"], "ISK_SY")
    same(hashlib.sha512(b"CPaceSidOutput" + ir).digest(), one["sid_out_IR"], "sid_out_IR")
    same(hashlib.sha512(b"CPaceSidOutput" + oc).digest(), one["sid_out_SY"], "sid_out_SY")
    same(scalar_mult_vfy(one["s"], one["X"]), one["sX"], "scalar_mult_vfy")
    for (bad,) in v["Y_i"]:
        same(scalar_mult_vfy(one["s"], bad), None, "Y_i")
    print("CPACE_REFERENCE_PASS checks=%d" % checks)


def check_binary(binary, count):
    rnd = random.Random(20261124)

    def octets(size):
        return bytes(rnd.randrange(256) for _ in range(size))
    cases, lines = [], []
    for index in range(count):
        prs = octets(1 + index % 128)
        sid, ci, ada, adb = (octets(rnd.choice([0, 1, 16, 32, 127, 128, 129, 300])) for _ in range(4))
        a, b = (octets(31) + bytes([rnd.randrange(16)]) for _ in range(2))
        cases.append(run(prs, sid, ci, ada, adb, a, b))
        lines.append(" ".join(part.hex() or "-" for part in (prs, sid, ci, ada, adb, a, b)))
    done = subprocess.run([binary, "cases"], input="\n".join(lines) + "\n", stdout=subprocess.PIPE, universal_newlines=True, check=True)
    got = [tuple(bytes.fromhex(word) for word in line.split()) for line in done.stdout.splitlines()]
    wrong = sum(1 for one, other in zip(got, cases) if one != other)
    assert len(got) == len(cases) and wrong == 0, "%d of %d cases differ" % (wrong, len(cases))
    print("CPACE_REFERENCE_CASES_PASS cases=%d" % count)


if __name__ == "__main__":
    check_self()
    if len(sys.argv) > 1:
        check_binary(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 400)
