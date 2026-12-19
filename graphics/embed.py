# Puts the shaders and the built-in effects into the program, so that a game has nothing to copy: embed.py FOLDER
import pathlib, re, sys
here, out = pathlib.Path(__file__).parent, pathlib.Path(sys.argv[1])


def put(name, text):
    if not (out / name).exists() or (out / name).read_text() != text:
        (out / name).write_text(text)


def raw(text):
    return 'R"~~(' + text + ')~~"'


for f in (here / "world/native/shaders").glob("*.gdshader*"):
    put(f.stem + ".gen.h", f"static const char *{f.stem}_shader = {raw(f.read_text())};\n")
effects = here / "effects"
parts = dict(re.findall(r"^//part (\w+)\n(.*?)(?=^//part|^//end)", (effects / "shaders/parts.gdshaderinc").read_text(), re.S | re.M))
lines = ["#include <cstring>", "namespace fx {", "extern const char *const BUILT_IN_RECIPES;",
    f"const char *const BUILT_IN_RECIPES = {raw((effects / 'effects.fx').read_text())};", "extern const char *const BUILT_IN_WEATHER;",
    f"const char *const BUILT_IN_WEATHER = {raw((effects / 'weather.fx').read_text())};", "extern const char *shader_text(const char *n);",
    "const char *shader_text(const char *n) {"]
for f in sorted((effects / "shaders").glob("*.gdshader")):
    text = re.sub(r"^//use (\w+)\n", lambda m: parts[m[1]], f.read_text(), flags=re.M)
    lines.append(f'if (!std::strcmp(n, "{f.stem}")) return {raw(text)};')
put("text.cpp", "\n".join(lines + ['return "";', "}", "}"]))
