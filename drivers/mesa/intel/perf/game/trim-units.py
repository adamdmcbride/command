# Models the battle needs: BATTLE_KINDS + gates + commanders, their wreck chain, and their weapons' models.
import json, os, sys
G = sys.argv[1]; D = sys.argv[2]
units = ["armpw","corak","armham","corthud","armrock","corstorm","corpyro","armzeus","armwar","armstump","corraid","armflash","corgator","armfav","armsam","cormist","armart","armfido","cormart","correap","armgate","corgate","corcom","armcom"]
ud = {u["name"]: u for u in json.load(open(f"{D}/defs.json"))["unitDefs"]}
fd = json.load(open(f"{D}/feature_defs.json"))["featureDefs"]
fd = {f["name"]: f for f in (fd if isinstance(fd, list) else fd.values())}
models = set()
def add(m):
    if m: models.add(("objects3d/" + m).lower().replace("\\", "/"))
for u in units:
    d = ud[u]; add(d.get("modelName"))
    f = d.get("deathFeature") if "deathFeature" in d else None
    f = f or u + "_dead"; seen = 0
    while f in fd and seen < 4:
        add(fd[f].get("model")); f = fd[f].get("deathFeature"); seen += 1
# weapon projectile models anywhere in the unit's def text
txt = json.dumps([ud[u] for u in units]).lower()
import re
for m in re.findall(r'"([a-z0-9_/]+\.s3o)"', txt): add(m)
print(len(models), "model keys", file=sys.stderr)
out = set()
def files_of(entry, base):
    for v in (entry.values() if isinstance(entry, dict) else []):
        if isinstance(v, dict): yield from files_of(v, base)
        elif isinstance(v, str) and re.search(r'\.(glb|gltf|png|json|webp|ktx2)$', v):
            p = os.path.join(base, v)
            if os.path.isfile(os.path.join(G, p)): yield p
for cat in ["assets/bar_game/runtime_candidates/process_piece_models_v1", "assets/bar_game/upgraded_v1", "assets/bar_game/enhanced_v1", "assets/bar_game/gltf21_v1"]:
    for mf in ["manifest.json", "godot_manifest.json"]:
        p = os.path.join(G, cat, mf)
        if not os.path.isfile(p): continue
        ms = json.load(open(p)).get("models", {})
        if not isinstance(ms, dict): continue
        hit = [k for k in ms if k.lower() in models]
        n0 = len(out)
        for k in hit: out.update(files_of(ms[k], cat))
        print(f"{cat}/{mf}: {len(hit)} models, {len(out)-n0} files", file=sys.stderr)
missing = sorted(m for m in models if not any(m in k.lower() for k in []))
for f in sorted(out): print(f)
