#!/usr/bin/env python3
# Writes byval64.spv / byval32.spv: an OpenCL SPIR-V kernel k(S *ByVal s, global int *out) with
# S = {int a; int b}. k calls h(S *ByVal p, global int *out), which writes out[0] = a*3+b, out[1] = b
# and then overwrites p->a = 100 (its own copy). k then writes out[2] = s->a (want 7, by value).
import struct, sys
def s2w(t):
    b = t.encode() + b"\0"
    b += b"\0" * ((4 - len(b) % 4) % 4)
    return list(struct.unpack("<%dI" % (len(b) // 4), b))
def gen(phys64, nobyval=False):
    ids = {}
    def i(n):
        if n not in ids: ids[n] = len(ids) + 1
        return ids[n]
    code = []
    def op(o, *w):
        ws = []
        for x in w: ws += x if isinstance(x, list) else [x]
        code.append(((len(ws) + 1) << 16) | o); code.extend(ws)
    op(17, 4); op(17, 6)
    if phys64: op(17, 11)
    op(14, 2 if phys64 else 1, 2)
    op(15, 6, i("k"), s2w("k"))
    if not nobyval: op(71, i("kp"), 38, 2); op(71, i("hp"), 38, 2)
    op(19, i("void")); op(21, i("int"), 32, 0)
    op(30, i("S"), i("int"), i("int"))
    op(32, i("pS"), 7, i("S")); op(32, i("pInt"), 5, i("int")); op(32, i("pFint"), 7, i("int"))
    op(33, i("fn"), i("void"), i("pS"), i("pInt"))
    for c in (0, 1, 2, 3, 100): op(43, i("int"), i("c%d" % c), c)
    # helper
    op(54, i("void"), i("h"), 0, i("fn")); op(55, i("pS"), i("hp")); op(55, i("pInt"), i("ho"))
    op(248, i("hl"))
    op(66, i("pFint"), i("pa"), i("hp"), i("c0")); op(61, i("int"), i("a"), i("pa"))
    op(66, i("pFint"), i("pb"), i("hp"), i("c1")); op(61, i("int"), i("b"), i("pb"))
    op(132, i("int"), i("m"), i("a"), i("c3")); op(128, i("int"), i("r"), i("m"), i("b"))
    op(62, i("ho"), i("r"))
    op(70, i("pInt"), i("o1"), i("ho"), i("c1")); op(62, i("o1"), i("b"))
    op(62, i("pa"), i("c100"))
    op(253); op(56)
    # kernel
    op(54, i("void"), i("k"), 0, i("fn")); op(55, i("pS"), i("kp")); op(55, i("pInt"), i("ko"))
    op(248, i("kl"))
    op(57, i("void"), i("call"), i("h"), i("kp"), i("ko"))
    op(66, i("pFint"), i("ka"), i("kp"), i("c0")); op(61, i("int"), i("kav"), i("ka"))
    op(70, i("pInt"), i("o2"), i("ko"), i("c2")); op(62, i("o2"), i("kav"))
    op(253); op(56)
    hdr = [0x07230203, 0x00010000, 0, len(ids) + 1, 0]
    return struct.pack("<%dI" % (len(hdr) + len(code)), *(hdr + code))
open(sys.argv[1] + "/byval64.spv", "wb").write(gen(True))
open(sys.argv[1] + "/byval32.spv", "wb").write(gen(False))
open(sys.argv[1] + "/nobyval64.spv", "wb").write(gen(True, True))
