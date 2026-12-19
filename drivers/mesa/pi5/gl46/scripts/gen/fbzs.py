import sys
p = sys.argv[1] + '/src/gallium/drivers/v3d/v3d_screen.c'
s = open(p).read()
old = '''        caps->fbfetch = caps->max_render_targets;
        caps->fbfetch_coherent = true;
'''
new = old + '''        /* The TLB also returns the stored depth and stencil to the QPU
         * (TLB_TYPE_DEPTH / TLB_TYPE_STENCIL_ALPHA reads, as v3dv uses for
         * depth/stencil input attachments).
         */
        caps->fbfetch_zs = true;
'''
assert s.count(old) == 1; open(p, 'w').write(s.replace(old, new)); print('ok')
