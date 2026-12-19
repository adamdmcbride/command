"""Second driver fix, for the Mesa checkout given: python3 mesa-fix2.py MESA
1. A shader that reads depth from the tile must not meet the early depth clear.  2. GL on its own thread (mesa_glthread=true)."""
import sys
def sub(f, *pairs):
    p = sys.argv[1] + '/src/gallium/drivers/v3d/' + f
    s = open(p).read()
    for a, b in pairs:
        if b in s: continue
        assert s.count(a) == 1, (f, a, s.count(a))
        s = s.replace(a, b)
    open(p, 'w').write(s)
sub('v3d_context.h', ('        bool early_zs_clear;\n', '''        bool early_zs_clear;

        /**
         * If a draw in this job reads depth/stencil from the tile buffer.
         */
        bool reads_tlb_zs;
'''))
sub('v3dx_rcl.c', ('''                job->early_zs_clear = (job->clear_tlb & PIPE_CLEAR_DEPTHSTENCIL) &&
''', '''                /* The early Z/S clear wipes a tile's Z/S as soon as the
                 * hardware is done with Z/S tests, which is before the
                 * shaders that read them from the tile have run.
                 */
                job->early_zs_clear = !job->reads_tlb_zs &&
                        (job->clear_tlb & PIPE_CLEAR_DEPTHSTENCIL) &&
'''))
sub('v3dx_draw.c', ('''            v3d->prog.fs->prog_data.fs->reads_tlb_zs) {
''', '''            v3d->prog.fs->prog_data.fs->reads_tlb_zs) {
                job->reads_tlb_zs = true;
'''))
sub('v3d_screen.c', ('        caps->fbfetch_zs = true;\n', '''        caps->fbfetch_zs = true;
        /* Lets GL run on its own thread (mesa_glthread=true). */
        caps->map_unsynchronized_thread_safe = true;
'''))
sub('v3d_resource.c', ('''        trans = slab_zalloc(&v3d->transfer_pool);
''', '''        /* The pool belongs to the context's thread. */
        if (usage & PIPE_MAP_THREAD_SAFE)
                trans = calloc(1, sizeof(*trans));
        else
                trans = slab_zalloc(&v3d->transfer_pool);
'''), ('''        slab_free(&v3d->transfer_pool, ptrans);
''', '''        if (ptrans->usage & PIPE_MAP_THREAD_SAFE)
                free(ptrans);
        else
                slab_free(&v3d->transfer_pool, ptrans);
'''))
