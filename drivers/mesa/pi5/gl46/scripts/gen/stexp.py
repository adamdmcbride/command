#!/usr/bin/env python3
"""0068: ARB_shader_stencil_export on V3D: the FS writes the stencil reference to the TLB.

The hardware test (held/9006, tests/stencilx.c on the Pi GPU) showed that a TLB write
with the stencil specifier (TLB_TYPE_STENCIL_ALPHA, "a single 32-bit write") sets the
stencil reference the stencil test and REPLACE use. Minimal C in the upstream emit path.
Run on the tree with the series through 0067. Edits are anchored and asserted.
"""
import sys
root = sys.argv[1] + '/src/'


def edit(path, old, new, count=1):
    p = root + path
    s = open(p).read()
    assert s.count(old) == count, (path, s.count(old), old[:80])
    open(p, 'w').write(s.replace(old, new))


edit('broadcom/compiler/v3d_compiler.h', '        uint32_t output_sample_mask_index;\n',
     '        uint32_t output_sample_mask_index;\n'
     '        /* FRAG_RESULT_STENCIL output (ARB_shader_stencil_export), or -1 */\n'
     '        uint32_t output_stencil_index;\n')
edit('broadcom/compiler/vir.c', '        c->output_sample_mask_index = -1;\n',
     '        c->output_sample_mask_index = -1;\n        c->output_stencil_index = -1;\n')
N = 'broadcom/compiler/nir_to_vir.c'
edit(N, '''                case FRAG_RESULT_DEPTH:
                        c->output_position_index = loc;
                        break;
                case FRAG_RESULT_SAMPLE_MASK:''', '''                case FRAG_RESULT_DEPTH:
                        c->output_position_index = loc;
                        break;
                case FRAG_RESULT_STENCIL:
                        c->output_stencil_index = loc;
                        break;
                case FRAG_RESULT_SAMPLE_MASK:''')
# A shader that sets the stencil reference cannot have its tests done early.
edit(N, '''        if (c->output_position_index == -1 &&
            !c->s->info.writes_memory &&''', '''        if (c->output_position_index == -1 &&
            c->output_stencil_index == -1 &&
            !c->s->info.writes_memory &&''')
edit(N, '''        uint8_t specs[1 + V3D_MAX_DRAW_BUFFERS];
        int num_specs = 0;

        if (has_z_write)
                specs[num_specs++] = z_specifier;
''', '''        /* ARB_shader_stencil_export: the stencil reference goes to the TLB
         * after Z. With early fragment tests the tests are done before the
         * shader, so the value is not used.
         */
        const bool has_stencil_write = c->output_stencil_index != -1 &&
                                       !c->s->info.fs.early_fragment_tests;
        uint8_t specs[2 + V3D_MAX_DRAW_BUFFERS];
        int num_specs = 0;

        if (has_z_write)
                specs[num_specs++] = z_specifier;
        if (has_stencil_write)
                specs[num_specs++] = TLB_TYPE_STENCIL_ALPHA |
                                     TLB_SAMPLE_MODE_PER_PIXEL;
''')
edit(N, '''                inst->is_tlb_z_write = true;
        }
''', '''                inst->is_tlb_z_write = true;
        }

        if (has_stencil_write) {
                /* Clamped to [0, 255], as glStencilFunc's reference is. */
                struct qreg ref =
                        vir_UMIN(c, vir_MAX(c, c->outputs[c->output_stencil_index],
                                            vir_uniform_ui(c, 0)),
                                 vir_uniform_ui(c, 255));
                uint32_t packed = 0;
                bool use_tlbu = vir_tlb_next_uniform(specs, num_specs, &spec_idx,
                                                     &tlb_reg_state, &packed);
                struct qinst *inst = vir_MOV_dest(c, use_tlbu ? tlbu_reg : tlb_reg,
                                                  ref);
                if (use_tlbu) {
                        inst->uniform = vir_get_uniform_index(c, QUNIFORM_CONSTANT,
                                                              packed);
                }
        }
''')
edit('gallium/drivers/v3d/v3d_screen.c', '''        caps->fbfetch_zs = true;
''', '''        caps->fbfetch_zs = true;
        /* ARB_shader_stencil_export: the stencil reference is a TLB write
         * (TLB_TYPE_STENCIL_ALPHA) after Z; see emit_frag_end.
         */
        caps->shader_stencil_export = true;
''')
print('stencil export ok')
