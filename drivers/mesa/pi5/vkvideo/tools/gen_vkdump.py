#!/usr/bin/env python3
"""Generate vkdump_gen.h from vk.xml: a JSON printer for every struct that extends
VkPhysicalDeviceFeatures2 / VkPhysicalDeviceProperties2 / VkFormatProperties2 /
VkQueueFamilyProperties2, plus the table that tells vkdump.cpp which version or
extension each struct needs, and the list of formats.  usage: gen_vkdump.py vk.xml"""
import re
import sys
import xml.etree.ElementTree as ET

reg = ET.parse(sys.argv[1]).getroot()

types = {}
aliases = {}
for t in reg.find('types'):
    if t.tag != 'type':
        continue
    name = t.get('name') or (t.find('name').text if t.find('name') is not None else None)
    if not name:
        continue
    if t.get('alias'):
        aliases[name] = t.get('alias')
        continue
    types[name] = t

# which feature/extension requires each type
owner = {}
for f in reg.findall('feature'):
    api = f.get('api', 'vulkan').split(',')
    if 'vulkan' not in api:
        continue
    mj, mn = f.get('number').split('.')
    ver = (int(mj) << 22) | (int(mn) << 12)
    for r in f.findall('require'):
        for t in r.findall('type'):
            owner.setdefault(t.get('name'), {'ver': ver, 'ext': []})
ext_ok = {}
for e in reg.find('extensions'):
    sup = e.get('supported', '').split(',')
    ok = 'vulkan' in sup and not e.get('platform') and e.get('provisional') != 'true'
    ext_ok[e.get('name')] = ok
    if not ok:
        continue
    for r in e.findall('require'):
        api = r.get('api')
        if api and 'vulkan' not in api.split(','):
            continue
        for t in r.findall('type'):
            n = aliases.get(t.get('name'), t.get('name'))
            o = owner.setdefault(n, {'ver': 0, 'ext': []})
            if e.get('name') not in o['ext']:
                o['ext'].append(e.get('name'))

def is_vulkan_member(m):
    api = m.get('api')
    return not api or 'vulkan' in api.split(',')

def members(name):
    out = []
    for m in types[name].findall('member'):
        if not is_vulkan_member(m):
            continue
        ty = m.find('type').text
        nm = m.find('name').text
        full = ''.join(m.itertext())
        if '*' in full or nm in ('sType', 'pNext'):
            continue
        arr = None
        tail = (m.find('name').tail or '')
        if m.find('enum') is not None:
            arr = m.find('enum').text
        else:
            mm = re.match(r'\s*\[(\d+)\]', tail)
            if mm:
                arr = mm.group(1)
        if ':' in tail:  # bitfield
            continue
        out.append((ty, nm, arr))
    return out

SCALAR = {
    'VkBool32': 'b', 'uint32_t': 'u', 'int32_t': 'i', 'uint64_t': 'u', 'int64_t': 'i',
    'VkDeviceSize': 'u', 'size_t': 'u', 'uint8_t': 'u', 'uint16_t': 'u', 'int16_t': 'i',
    'float': 'f', 'char': 'c', 'VkDeviceAddress': 'u',
}

def kind(ty):
    if ty in SCALAR:
        return SCALAR[ty]
    t = types.get(aliases.get(ty, ty))
    if t is None:
        return 'u'
    cat = t.get('category')
    if cat in ('enum', 'bitmask', 'basetype'):
        return 'u' if cat != 'enum' else 'i'
    if cat == 'struct':
        return 's'
    return 'u'

needed = set()
def emit_struct(name, out, emitted):
    if name in emitted:
        return
    emitted.add(name)
    body = []
    for ty, nm, arr in members(name):
        k = kind(ty)
        if k == 's':
            emit_struct(aliases.get(ty, ty), out, emitted)
        body.append((ty, nm, arr, k))
    lines = [f'static void dump_{name}(const {name} *s) {{', '  int first = 1; jopen();']
    for ty, nm, arr, k in body:
        acc = f's->{nm}'
        lines.append(f'  jkey(&first, "{nm}");')
        if arr:
            if k == 'c':
                lines.append(f'  jstr({acc});')
            elif ty == 'uint8_t':
                lines.append(f'  jhex({acc}, sizeof({acc}));')
            else:
                lines.append(f'  {{ int f2 = 1; jaopen(); for (unsigned i = 0; i < sizeof({acc})/sizeof({acc}[0]); i++) {{ jsep(&f2); ' +
                             (f'dump_{aliases.get(ty, ty)}(&{acc}[i]);' if k == 's' else f'j{k}(0, (long long){acc}[i], (unsigned long long){acc}[i], (double){acc}[i]);') +
                             ' } jaclose(); }')
        elif k == 's':
            lines.append(f'  dump_{aliases.get(ty, ty)}(&{acc});')
        else:
            lines.append(f'  j{k}(0, (long long){acc}, (unsigned long long){acc}, (double){acc});')
    lines.append('  jclose();')
    lines.append('}')
    out.append('\n'.join(lines))

roots = {'VkPhysicalDeviceFeatures2': [], 'VkPhysicalDeviceProperties2': [],
         'VkFormatProperties2': [], 'VkQueueFamilyProperties2': []}
for n, t in types.items():
    if t.get('category') != 'struct':
        continue
    ext = t.get('structextends')
    if not ext:
        continue
    for r in roots:
        if r in ext.split(','):
            o = owner.get(n)
            if o is None:
                continue  # not part of any supported Vulkan feature/extension
            roots[r].append(n)

out = []
emitted = set()
for base in ('VkPhysicalDeviceFeatures', 'VkPhysicalDeviceProperties', 'VkFormatProperties',
             'VkQueueFamilyProperties', 'VkMemoryType', 'VkMemoryHeap'):
    emit_struct(base, out, emitted)
for r, lst in roots.items():
    for n in sorted(lst):
        emit_struct(n, out, emitted)

def stype(n):
    for m in types[n].findall('member'):
        if m.find('name').text == 'sType' and m.get('values'):
            return m.get('values')
    return None

print('/* generated by gen_vkdump.py from vk.xml; do not edit */')
print('\n'.join(out))
print('struct ext_struct { const char *name; VkStructureType sType; size_t size; void (*dump)(const void *); unsigned ver; const char *ext[6]; };')
for r, lst in roots.items():
    print(f'static const struct ext_struct ext_{r}[] = {{')
    for n in sorted(lst):
        st = stype(n)
        if not st:
            continue
        o = owner[n]
        exts = ', '.join(f'"{e}"' for e in o['ext'][:5])
        print(f'  {{ "{n}", {st}, sizeof({n}), (void (*)(const void *))dump_{n}, {o["ver"]}u, {{ {exts}{", " if exts else ""}NULL }} }},')
    print('  { NULL, (VkStructureType)0, 0, NULL, 0, { NULL } } };')

# formats: core and supported-extension VkFormat values
fmts = []
for en in reg.findall('enums'):
    if en.get('name') == 'VkFormat':
        for e in en.findall('enum'):
            if e.get('alias') or e.get('name') == 'VK_FORMAT_UNDEFINED':
                continue
            fmts.append((e.get('name'), None))
for f in reg.findall('feature'):
    if 'vulkan' not in f.get('api', 'vulkan').split(','):
        continue
    for r in f.findall('require'):
        for e in r.findall('enum'):
            if e.get('extends') == 'VkFormat' and not e.get('alias'):
                fmts.append((e.get('name'), None))
for e in reg.find('extensions'):
    if not ext_ok.get(e.get('name')):
        continue
    for r in e.findall('require'):
        for x in r.findall('enum'):
            if x.get('extends') == 'VkFormat' and not x.get('alias'):
                fmts.append((x.get('name'), e.get('name')))
seen = set()
print('static const struct { const char *name; VkFormat f; const char *ext; } all_formats[] = {')
for n, e in fmts:
    if n in seen:
        continue
    seen.add(n)
    print(f'  {{ "{n}", {n}, {chr(34) + e + chr(34) if e else "NULL"} }},')
print('  { NULL, (VkFormat)0, NULL } };')
