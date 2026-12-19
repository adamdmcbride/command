import sys
root = sys.argv[1] + '/src/'
def edit(path, old, new):
    p = root + path; s = open(p).read()
    assert s.count(old) == 1, (path, old[:70]); open(p, 'w').write(s.replace(old, new))

U = 'compiler/nir/nir_clip_cull_distance_io_utils.c'
edit(U, '''static bool
combine_clip_cull(nir_shader *nir, nir_variable_mode mode)
{''', '''static bool
combine_clip_cull(nir_shader *nir, nir_variable_mode mode,
                  int clip_size_override)
{''')
edit(U, '''   if (cull) {
      const unsigned clip_array_size = get_unwrapped_array_length(nir, clip);
''', '''   if (cull) {
      /* Inputs follow the previous stage's layout when it is known: an
       * input gl_ClipDistance that this stage never reads may have been
       * removed already, and the cull distances must still start after
       * the clip distances that the previous stage writes.
       */
      const unsigned clip_array_size =
         clip_size_override >= 0 ? (unsigned)clip_size_override :
                                   get_unwrapped_array_length(nir, clip);
''')
edit(U, '''bool
nir_merge_clip_cull_distance_vars(nir_shader *nir)
{
   bool progress = false;

   if (nir->info.stage <= MESA_SHADER_GEOMETRY ||
       nir->info.stage == MESA_SHADER_MESH)
      progress |= combine_clip_cull(nir, nir_var_shader_out);

   if (nir->info.stage > MESA_SHADER_VERTEX &&
       nir->info.stage <= MESA_SHADER_FRAGMENT)
      progress |= combine_clip_cull(nir, nir_var_shader_in);
''', '''/* input_clip_array_size: the clip distance array size that the previous
 * stage writes, or -1 if unknown (then the input variables decide).
 */
bool
nir_merge_clip_cull_distance_vars_linked(nir_shader *nir,
                                         int input_clip_array_size)
{
   bool progress = false;

   if (nir->info.stage <= MESA_SHADER_GEOMETRY ||
       nir->info.stage == MESA_SHADER_MESH)
      progress |= combine_clip_cull(nir, nir_var_shader_out, -1);

   if (nir->info.stage > MESA_SHADER_VERTEX &&
       nir->info.stage <= MESA_SHADER_FRAGMENT)
      progress |= combine_clip_cull(nir, nir_var_shader_in,
                                    input_clip_array_size);
''')
p = root + U; s = open(p).read()
i = s.index('nir_merge_clip_cull_distance_vars_linked(nir_shader *nir,')
j = s.index('\n}\n', i) + 3
s = s[:j] + '''
bool
nir_merge_clip_cull_distance_vars(nir_shader *nir)
{
   return nir_merge_clip_cull_distance_vars_linked(nir, -1);
}
''' + s[j:]
open(p, 'w').write(s)
edit('compiler/nir/nir.h', 'bool nir_merge_clip_cull_distance_vars(nir_shader *nir);\n',
     'bool nir_merge_clip_cull_distance_vars(nir_shader *nir);\n'
     'bool nir_merge_clip_cull_distance_vars_linked(nir_shader *nir,\n'
     '                                              int input_clip_array_size);\n')
edit('compiler/glsl/gl_nir_linker.c', '''      /* Combine clip and cull outputs into one array. */
      NIR_PASS(_, nir, nir_merge_clip_cull_distance_vars);
''', '''      /* Combine clip and cull outputs into one array. Inputs take the
       * layout of the previous linked stage's outputs (gathered above in
       * its own iteration), even if this stage removed an unread
       * gl_ClipDistance input.
       */
      const int input_clip_size = i > 0 ?
         linked_shader[i - 1]->Program->nir->info.clip_distance_array_size : -1;
      NIR_PASS(_, nir, nir_merge_clip_cull_distance_vars_linked,
               input_clip_size);
''')
print('ok')
