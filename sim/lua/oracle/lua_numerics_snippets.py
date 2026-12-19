# BAR native simulation tooling (GPL v2 or later).
"""The Lua expressions whose results are recorded from Recoil's VM and
required of the native one (sim/tests/test_lua.cpp). Deterministic: the list
is the same on every run."""


def snippets():
    out = []
    values = ["0", "1", "-1", "0.1", "0.5", "1.5", "2", "3", "7", "10", "0.3", "1e-3", "123.456", "-7.25", "1e10",
              "16777216", "16777217", "3.14159274", "1e-20", "1e30", "0.999999", "2.7182817", "100", "255", "30",
              "0.03030303", "33", "4.5", "1/3", "2/3", "1e-38", "65536", "-0.0", "0.7", "12345.678"]
    # arithmetic, comparison and conversion on pairs
    for a in values:
        for b in ["3", "0.1", "-7.25", "1e-3", "2", "0.5", "30", "7", "1e10", "0.3"]:
            for op in ["+", "-", "*", "/", "%", "^"]:
                out.append("(%s) %s (%s)" % (a, op, b))
    unary = ["sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "exp", "log", "log10", "sqrt",
             "floor", "ceil", "abs", "deg", "rad"]
    args = values + ["-0.5", "-1.5", "-2.5", "0.25", "0.75", "1.25", "2.5", "3.5", "6.28318548", "1.57079637",
                     "-3.14159274", "1000", "-1000", "0.001", "50.5", "-50.5", "1e5", "0.01", "0.9", "-0.9", "1.1",
                     "20", "45", "90", "180", "360", "720", "0.0174532924", "88", "-88", "709", "5e-5"]
    for fn in unary:
        for a in args:
            out.append("math.%s(%s)" % (fn, a))
    for a in args:
        for b in ["1", "-1", "0.5", "2", "-3.5", "0", "100", "1e-3"]:
            out.append("math.atan2(%s, %s)" % (a, b))
            out.append("math.fmod(%s, %s)" % (a, b))
            out.append("math.pow(%s, %s)" % (a, b))
            out.append("math.min(%s, %s)" % (a, b))
            out.append("math.max(%s, %s)" % (a, b))
    for a in args:
        out.append("(select(1, math.modf(%s)))" % a)
        out.append("(select(2, math.modf(%s)))" % a)
        out.append("(select(1, math.frexp(%s)))" % a)
        out.append("(select(2, math.frexp(%s)))" % a)
        for e in ["0", "1", "-1", "5", "-20", "30"]:
            out.append("math.ldexp(%s, %s)" % (a, e))
    out += ["math.pi", "math.huge", "-math.huge", "math.tau", "math.pi * 2", "math.pi / 180", "1 / 0", "-1 / 0",
            "0 / 0 ~= 0 / 0", "2 ^ 0.5", "2 ^ -1", "(-8) ^ (1 / 3) ~= (-8) ^ (1 / 3)", "10 ^ 2", "10 ^ -2", "2 ^ 24",
            "2 ^ 31", "2 ^ 100", "7 % 3", "-7 % 3", "7 % -3", "7.5 % 2", "-7.5 % 2", "1e10 % 7", "5 % 0.1",
            "0.1 + 0.2", "0.1 + 0.2 == 0.3", "1e8 + 1", "16777216 + 1", "1 / 3 * 3", "30 / 30", "1000 / 30",
            "33 * 4.5 - 1", "(33 * 8 - 1) * 0.03030303", "math.floor(5000 * 0.03030303)", "0.05 * (100 / 30) + 4.5"]
    # number <-> string
    for a in args + ["1/0", "-1/0", "0/0", "1e15", "1e16", "123456789", "1234567890123", "0.1 + 0.2", "1e-5", "1e-7",
                     "5e-324", "3.4e38", "1.17549435e-38", "99999.9", "999999.9", "9999999", "0.000123456789",
                     "100.5", "1e7 + 0.5", "2 ^ 53", "-2 ^ 31", "2 ^ 31", "2 ^ 31 - 128", "0.30000001192093"]:
        out.append("tostring(%s)" % a)
        out.append("(%s) .. ''" % a)
        for fmt in ["%f", "%.2f", "%.0f", "%5.1f", "%d", "%i", "%g", "%.3g", "%e", "%.10f", "%+.3f", "%x", "%5d", "%05d", "%s", "%q"]:
            out.append("string.format(%r, %s)" % (fmt, a))
    for s in ["'0x10'", "'1e3'", "' 12 '", "'12a'", "'0.1'", "'.5'", "'5.'", "'1e'", "'-0'", "'inf'", "'nan'",
              "'0x1p4'", "'1e-45'", "'16777217'", "'3.14159265358979'", "'1e40'", "''", "'0x'", "'1 2'", "'+5'"]:
        out.append("tonumber(%s)" % s)
        out.append("tostring(tonumber(%s))" % s)
    out += ["tonumber('10', 2)", "tonumber('ff', 16)", "tonumber('zz', 36)", "tonumber('8', 8)", "#tostring(1/3)",
            "string.rep('ab', 3)", "('x'):byte()", "string.char(65, 66)", "('%5.2f|%-5d|%5s'):format(3.14159, 42, 'ab')",
            "math.floor(-0.5)", "math.ceil(-0.5)", "math.floor(2^31)", "math.floor(-2^31 - 1)", "math.floor(1e20)",
            "tostring(math.floor(-0.0))", "tostring(-0.0)", "tostring(0 * -1)", "1e300 * 1e10", "tostring(1e300)",
            "string.format('%d', 3.7)", "string.format('%d', -3.7)", "string.format('%d', 2^31)", "string.format('%5.2s', 'abc')",
            "('abc'):rep(2):upper()", "table.concat({1, 2.5, 1e20, -0.0, 1/3}, ',')", "#{1, 2, nil, 4}",
            "select('#', string.find('hello world', 'o w'))", "string.format('%c%c', 104, 105)", "tostring(nil)",
            "tostring(true)", "1 == 1.0", "'1' == 1", "'10' + 5", "'0x10' + 0", "10 .. 20", "2^0.5 == math.sqrt(2)",
            "math.sqrt(2) * math.sqrt(2)", "math.sin(math.pi)", "math.cos(math.pi / 2)", "math.tan(math.pi / 4)",
            "math.exp(1)", "math.log(math.exp(1))", "math.atan2(1, 1) * 4", "math.acos(-1)", "math.asin(1) * 2",
            "math.sqrt(-1) ~= math.sqrt(-1)", "math.log(0)", "math.log(-1) ~= math.log(-1)", "math.fmod(-7, 3)",
            "math.fmod(7, -3)", "math.fmod(1, 0) ~= math.fmod(1, 0)", "math.max(1, 2, 3, -1)", "math.min(4, 2, 8)",
            "math.abs(-0.0)", "math.deg(math.pi)", "math.rad(180)", "math.floor(3.7 + 0.5)", "math.ceil(3.2)",
            "8 % 3.5", "2^10 % 7", "-2 ^ 2", "(-2) ^ 2", "2 ^ 3 ^ 2", "1 - 0.9", "0.1 * 3", "1e-45", "1e-46",
            "3.4028235e38", "3.4028236e38", "1e39", "16777217", "0.1", "1/3"]
    return out
