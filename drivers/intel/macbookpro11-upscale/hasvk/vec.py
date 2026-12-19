import sys
root=sys.argv[1]
p=root+"/src/intel/vulkan_hasvk/anv_command_nir.cpp"
s=open(p).read()
add='''
namespace {
/* Merge adjacent global loads before they are split over the two arena views.
 * Each lowered load becomes an if/else pair of SSBO reads, which the later
 * vectoriser cannot merge, so a node read field by field costs one send per
 * dword.  View 0 spans the first 1 GiB, 64 KiB past the split, so a merged
 * read of at most 16 bytes that starts below the split stays inside it.
 */
bool merge_global(unsigned align_mul, unsigned align_offset, unsigned bit_size,
                  unsigned num_components, int64_t hole_size,
                  nir_intrinsic_instr *low, nir_intrinsic_instr *, void *)
{
   if (low->intrinsic != nir_intrinsic_load_global &&
       low->intrinsic != nir_intrinsic_load_global_constant)
      return false;
   return bit_size == 32 && num_components <= 4 && hole_size <= 0 &&
          align_mul >= 4 && align_offset % 4 == 0;
}
}

extern "C" bool
anv_command_merge_global_loads(nir_shader *shader)
{
   bool progress = false;
   NIR_PASS(progress, shader, nir_opt_copy_prop);
   NIR_PASS(progress, shader, nir_opt_constant_folding);
   NIR_PASS(progress, shader, nir_opt_cse);
   nir_load_store_vectorize_options options{};
   options.modes = nir_var_mem_global;
   options.callback = merge_global;
   NIR_PASS(progress, shader, nir_opt_load_store_vectorize, &options);
   return progress;
}
'''
assert "anv_command_merge_global_loads" not in s
marker='extern "C" bool\nanv_command_lower_addresses'
assert marker in s
s=s.replace(marker, add.strip()+"\n\n"+marker,1)
open(p,"w").write(s)
q=root+"/src/intel/vulkan_hasvk/anv_nir_apply_pipeline_layout.c"
t=open(q).read()
decl='extern bool anv_command_lower_addresses(nir_shader *, unsigned);'
assert decl in t
t=t.replace(decl, decl+"\nextern bool anv_command_merge_global_loads(nir_shader *);",1)
old='''       map->surface_count + 2 <= MAX_BINDING_TABLE_SIZE &&
       anv_command_lower_addresses(shader, map->surface_count)) {'''
new='''       map->surface_count + 2 <= MAX_BINDING_TABLE_SIZE &&
       (anv_command_merge_global_loads(shader), true) &&
       anv_command_lower_addresses(shader, map->surface_count)) {'''
assert old in t
t=t.replace(old,new,1)
open(q,"w").write(t)
print("ok")
