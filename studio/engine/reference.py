# Makes src/tools/reference.txt, what `ces lookup` reads. Run when Godot changes:
#   godot --headless --dump-extension-api-with-docs && python3 engine/reference.py extension_api.json classes.txt > src/tools/reference.txt
import json, re, sys

# what this engine has: printed by `ces --headless --script` with print("\n".join(ClassDB.get_class_list()))
HAS = set(open(sys.argv[2]).read().split())
OFF = ("Editor", "Native")


def brief(text):
    text = re.sub(r"\[codeblocks?\].*?\[/codeblocks?\]", "", text or "", flags=re.S)
    text = re.sub(r"\[b\](Note|Warning):.*", "", text)
    text = re.sub(r"\[(?:method|member|constant|param|signal|enum|annotation|theme_item|constructor|operator) ([^\]]+)\]", r"\1", text)
    text = re.sub(r"\[/?(?:code|b|i|url|kbd|center|img)[^\]]*\]", "", text)
    text = " ".join(re.sub(r"\[([A-Z@]\w+)\]", r"\1", text).split())
    first = re.match(r"(.+?[.!])(?:\s+[A-Z]|$)", text)
    text = first.group(1) if first else text
    return ": " + text[:200] if text else ""


def kind(name):
    return name.replace("enum::", "").replace("bitfield::", "").replace("typedarray::", "Array of ")


def sign(one):
    given = [f"{x['name']}: {kind(x['type'])}" + (f" = {x['default_value']}" if "default_value" in x else "") for x in one.get("arguments", [])]
    given += ["..."] if one.get("is_vararg") else []
    back = one.get("return_type") or (one.get("return_value") or {}).get("type")
    return f"{one['name']}({', '.join(given)})" + (f" -> {kind(back)}" if back and back != "Nil" else "")


def put(head, rows):
    print(head[:220])
    for row in rows:
        print("\t" + row[:219])


api = json.load(open(sys.argv[1]))
put("@GlobalScope: functions called by name alone", [sign(x) + brief(x.get("description")) for x in api["utility_functions"]])
for one in api["builtin_classes"]:
    if one["name"] == "Nil":
        continue
    made = [x["arguments"] for x in one.get("constructors") or [] if x.get("arguments")][1:]
    rows = [f"{one['name']}({', '.join(x['name'] + ': ' + x['type'] for x in given)})" for given in made]
    rows += [f"{x['name']}: {x['type']}" + brief(x.get("description")) for x in one.get("members") or []]
    rows += [sign(x) + brief(x.get("description")) for x in one.get("methods") or []]
    constants = [x["name"] for x in one.get("constants") or []]
    put(one["name"] + brief(one.get("brief_description")), rows + (["constants: " + ", ".join(constants)] if constants else []))
for one in api["classes"]:
    if one["api_type"] != "core" or one["name"] not in HAS or one["name"].startswith(OFF):
        continue
    properties = one.get("properties") or []
    hidden = {x.get("setter") for x in properties} | {x.get("getter") for x in properties}
    rows = [f"{x['name']}: {kind(x['type'])}" + brief(x.get("description")) for x in properties]
    rows += [sign(x) + brief(x.get("description")) for x in one.get("methods") or [] if x["name"] not in hidden]
    rows += ["signal " + sign(x) + brief(x.get("description")) for x in one.get("signals") or []]
    rows += [f"enum {x['name']}: " + ", ".join(y["name"] for y in x["values"]) for x in one.get("enums") or []]
    put(one["name"] + (f" < {one['inherits']}" if one.get("inherits") else "") + brief(one.get("brief_description")), rows)
