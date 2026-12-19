#!/usr/bin/env python3
"""Apply the Crocus shader-lookup memo (Command): python3 apply-crocus-memo.py <mesa> <perf/src>."""
import shutil, sys
root, src = sys.argv[1], sys.argv[2]
d = f'{root}/src/gallium/drivers/crocus'
for f in ('crocus_shader_memo.h', 'crocus_shader_memo.cpp'):
    shutil.copy(f'{src}/{f}', f'{d}/{f}')
def edit(path, pairs):
    s = open(path).read()
    for old, new in pairs:
        assert s.count(old) == 1, (path, old[:60]); s = s.replace(old, new)
    open(path, 'w').write(s)
edit(f'{d}/meson.build', [("  'crocus_program_cache.c',\n",
     "  'crocus_program_cache.c',\n  'crocus_shader_memo.cpp',\n  'crocus_shader_memo.h',\n")])
edit(f'{d}/crocus_context.h', [("      struct hash_table *cache;\n",
     "      struct hash_table *cache;\n      /** Command: last hit per cache id (crocus_shader_memo.cpp). */\n      struct crocus_shader_memo *memo;\n")])
edit(f'{d}/crocus_program_cache.c', [
    ('#include "crocus_resource.h"\n', '#include "crocus_resource.h"\n#include "crocus_shader_memo.h"\n'),
    ("""   struct keybox *keybox = make_keybox(NULL, cache_id, key, key_size);
   struct hash_entry *entry =
      _mesa_hash_table_search(ice->shaders.cache, keybox);

   ralloc_free(keybox);

   return entry ? entry->data : NULL;""", """   struct crocus_compiled_shader *hit =
      crocus_shader_memo_find(ice->shaders.memo, cache_id, key_size, key);
   if (hit)
      return hit;

   struct keybox *keybox = make_keybox(NULL, cache_id, key, key_size);
   struct hash_entry *entry =
      _mesa_hash_table_search(ice->shaders.cache, keybox);

   ralloc_free(keybox);

   if (entry)
      crocus_shader_memo_store(ice->shaders.memo, cache_id, key_size, key, entry->data);
   return entry ? entry->data : NULL;"""),
    ("""   ice->shaders.cache =
      _mesa_hash_table_create(ice, keybox_hash, keybox_equals);
""", """   ice->shaders.cache =
      _mesa_hash_table_create(ice, keybox_hash, keybox_equals);
   ice->shaders.memo = crocus_shader_memo_create();
"""),
    ("""   ralloc_free(ice->shaders.cache);
}""", """   ralloc_free(ice->shaders.cache);
   crocus_shader_memo_destroy(ice->shaders.memo);
   ice->shaders.memo = NULL;
}"""),
])
print('APPLIED')
