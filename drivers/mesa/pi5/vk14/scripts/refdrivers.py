#!/usr/bin/env python3
"""Reference-driver gap list: every device extension and feature bit that any
of Mesa's most complete Vulkan drivers can expose (RADV, ANV, NVK, turnip,
honeykrisp, lavapipe; upstream Mesa main), minus what a vkdump shows.

The union is taken from the drivers' source: extension tables
(`.KHR_foo = <expr>`) and feature initialisers (`.featureName = <expr>` or
`features->featureName = <expr>`) in their physical-device files. An entry
counts as exposed by a driver unless its expression is literally `false`
(conditional expressions count as exposed somewhere).

  refdrivers.py MESA_MAIN_SRC vk.xml dump.json [--known known-gaps.tsv] [--json]
Prints one line per gap and a TOTAL line.
"""
import json, re, sys, xml.etree.ElementTree as ET

DRIVERS = {
    'radv': 'amd/vulkan/radv_physical_device.c',
    'anv': 'intel/vulkan/anv_physical_device.c',
    'nvk': 'nouveau/vulkan/nvk_physical_device.c',
    'tu': 'freedreno/vulkan/tu_device.cc',
    'hk': 'asahi/vulkan/hk_physical_device.c',
    'lvp': 'gallium/frontends/lavapipe/lvp_device.c',
}


def main(argv):
    if len(argv) < 4:
        print(__doc__)
        return 2
    src, vkxml, dump = argv[1], argv[2], argv[3]
    known = {}
    if '--known' in argv:
        for line in open(argv[argv.index('--known') + 1]):
            if line.startswith('#') or not line.strip():
                continue
            parts = line.rstrip('\n').split('\t')
            known[parts[0]] = parts[1] if len(parts) > 1 else ''

    reg = ET.parse(vkxml).getroot()
    ext_names = set()
    for e in reg.find('extensions'):
        if e.get('supported', '') in ('disabled', '') or 'vulkan' not in e.get('supported').split(','):
            continue
        if e.get('type') == 'device':
            ext_names.add(e.get('name'))
    # every VkBool32 member of a struct extending VkPhysicalDeviceFeatures2
    feat_names = set()
    for t in reg.find('types'):
        if t.get('category') != 'struct':
            continue
        if t.get('name') != 'VkPhysicalDeviceFeatures' and 'VkPhysicalDeviceFeatures2' not in (t.get('structextends') or ''):
            continue
        for m in t.findall('member'):
            ty, nm = m.find('type'), m.find('name')
            if ty is not None and ty.text == 'VkBool32':
                feat_names.add(nm.text)

    ref_ext, ref_feat = {}, {}
    for drv, path in DRIVERS.items():
        text = open(f'{src}/{path}').read()
        for m in re.finditer(r'\.((?:KHR|EXT|AMD|NV|NVX|INTEL|ARM|QCOM|VALVE|MESA|GOOGLE|IMG|HUAWEI|ANDROID|MVK|FB|SEC)_\w+)\s*=\s*([^,;\n]+)', text):
            name, expr = 'VK_' + m.group(1), m.group(2).strip()
            if name in ext_names and expr != 'false':
                ref_ext.setdefault(name, set()).add(drv)
        for m in re.finditer(r'(?:\.|features->)(\w+)\s*=\s*([^,;\n]+)', text):
            name, expr = m.group(1), m.group(2).strip()
            if name in feat_names and expr not in ('false', 'VK_FALSE'):
                ref_feat.setdefault(name, set()).add(drv)

    d = json.load(open(dump))
    have_ext = set(d.get('deviceExtensions', []))
    have_feat = {}
    for st, f in d.get('features', {}).items():
        for k, v in f.items():
            if isinstance(v, bool):
                have_feat[k] = have_feat.get(k, False) or v

    gaps = []
    for name in sorted(ref_ext):
        if name not in have_ext:
            gaps.append(('extension', name, sorted(ref_ext[name])))
    for name in sorted(ref_feat):
        if not have_feat.get(name, False):
            gaps.append(('feature', name, sorted(ref_feat[name])))

    blocked = 0
    out = []
    for kind, name, drvs in gaps:
        note = known.get(name)
        if note is not None:
            blocked += 1
        out.append({'kind': kind, 'name': name, 'drivers': drvs, 'blocked': note})
    if '--json' in argv:
        print(json.dumps(out, indent=1))
    else:
        for g in out:
            tag = f"   [BLOCKED: {g['blocked']}]" if g['blocked'] is not None else ''
            print(f"  {g['kind']:9s} {g['name']:58s} {','.join(g['drivers'])}{tag}")
    print(f"TOTAL ref_extensions={len(ref_ext)} ref_features={len(ref_feat)} "
          f"gaps={len(gaps)} open={len(gaps) - blocked} blocked={blocked}")
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
