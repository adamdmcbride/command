import sys
root = sys.argv[1] + '/src/'
def edit(path, old, new, count=1):
    p = root + path; s = open(p).read()
    assert s.count(old) == count, (path, s.count(old), old[:80]); open(p, 'w').write(s.replace(old, new))
edit("broadcom/compiler/nir_to_vir.c", "#include <inttypes.h>\n", "#include <inttypes.h>\n#include <stdlib.h>\n")
edit('broadcom/compiler/v3d_compiler.h', '        uint32_t output_sample_mask_index;\n',
     '        uint32_t output_sample_mask_index;\n        uint32_t output_stencil_index; /* DEBUG 9006 */\n')
edit('broadcom/compiler/vir.c', '        c->output_sample_mask_index = -1;\n',
     '        c->output_sample_mask_index = -1;\n        c->output_stencil_index = -1;\n')
N = 'broadcom/compiler/nir_to_vir.c'
edit(N, '''                case FRAG_RESULT_DEPTH:
                        c->output_position_index = loc;
                        break;
                case FRAG_RESULT_SAMPLE_MASK:''', '''                case FRAG_RESULT_DEPTH:
                        c->output_position_index = loc;
                        break;
                case FRAG_RESULT_STENCIL: /* DEBUG 9006 */
                        c->output_stencil_index = loc;
                        break;
                case FRAG_RESULT_SAMPLE_MASK:''')
edit(N, '''        uint8_t specs[1 + V3D_MAX_DRAW_BUFFERS];
        int num_specs = 0;

        if (has_z_write)
                specs[num_specs++] = z_specifier;
''', '''        /* DEBUG 9006: TLB stencil write experiment. V3D_STENCIL_SPEC sets the
         * specifier (default TLB_TYPE_STENCIL_ALPHA | per pixel);
         * V3D_STENCIL_FIRST=1 writes it before Z. */
        const bool st_w = c->output_stencil_index != -1;
        const char *st_env = getenv("V3D_STENCIL_SPEC");
        const uint8_t st_spec = st_env ? strtoul(st_env, NULL, 0) :
                (TLB_TYPE_STENCIL_ALPHA | TLB_SAMPLE_MODE_PER_PIXEL);
        const bool st_first = getenv("V3D_STENCIL_FIRST") != NULL;
        uint8_t specs[2 + V3D_MAX_DRAW_BUFFERS];
        int num_specs = 0;

        if (st_w && st_first)
                specs[num_specs++] = st_spec;
        if (has_z_write)
                specs[num_specs++] = z_specifier;
        if (st_w && !st_first)
                specs[num_specs++] = st_spec;
''')
edit(N, '''        uint32_t tlb_reg_state = 0xffffffff;
        int spec_idx = 0;
        if (has_z_write) {''', '''        uint32_t tlb_reg_state = 0xffffffff;
        int spec_idx = 0;
#define EMIT_STENCIL_9006() do { \\
                uint32_t packed = 0; \\
                bool use_tlbu = vir_tlb_next_uniform(specs, num_specs, \\
                                                     &spec_idx, &tlb_reg_state, \\
                                                     &packed); \\
                struct qinst *inst = vir_MOV_dest(c, use_tlbu ? tlbu_reg : tlb_reg, \\
                                                  c->outputs[c->output_stencil_index]); \\
                if (use_tlbu) \\
                        inst->uniform = vir_get_uniform_index(c, QUNIFORM_CONSTANT, packed); \\
        } while (0)
        if (st_w && st_first)
                EMIT_STENCIL_9006();
        if (has_z_write) {''')
edit(N, '''                inst->is_tlb_z_write = true;
        }
''', '''                inst->is_tlb_z_write = true;
        }
        if (st_w && !st_first)
                EMIT_STENCIL_9006();
''')
edit('gallium/drivers/v3d/v3d_screen.c', '''        caps->fbfetch_zs = true;
''', '''        caps->fbfetch_zs = true;
        caps->shader_stencil_export = getenv("V3D_STENCIL_EXPORT") != NULL; /* DEBUG 9006 */
''')
print('ok')
