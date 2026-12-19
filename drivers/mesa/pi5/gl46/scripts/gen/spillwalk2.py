import sys
root = sys.argv[1] + '/src/broadcom/compiler/'
def edit(path, old, new, count=1):
    p = root + path; s = open(p).read()
    assert s.count(old) == count, (path, s.count(old), old[:70]); open(p, 'w').write(s.replace(old, new))

edit('v3d_compiler.h', '''        bool spilling;
''', '''        bool spilling;
        /* While spilling: the ip given to inserted instructions (the ip of
         * the instruction they are emitted for), so that ips never decrease
         * along the program and live intervals stay exact during a batch.
         */
        int32_t spill_ip;
''')
edit('vir.c', '''static void
vir_emit(struct v3d_compile *c, struct qinst *inst)
{
        inst->ip = -1;
''', '''static void
vir_emit(struct v3d_compile *c, struct qinst *inst)
{
        inst->ip = c->spilling ? c->spill_ip : -1;
''')
R = 'vir_register_allocate.c'
edit(R, '''                    struct qreg *fill_dst)
{
        assert(ip >= 0);
''', '''                    struct qreg *fill_dst)
{
        assert(ip >= 0);
        c->spill_ip = ip;
''')
edit(R, '''                   uint32_t ip,
                   uint32_t spill_offset)
{
        assert(inst->qpu.type == V3D_QPU_INSTR_TYPE_ALU);''', '''                   uint32_t ip,
                   uint32_t spill_offset)
{
        assert(inst->qpu.type == V3D_QPU_INSTR_TYPE_ALU);
        c->spill_ip = ip;''')
edit(R, '''                if (spill_offset == 0) {
                        v3d_setup_spill_base(c);
''', '''                if (spill_offset == 0) {
                        /* Emitted at the start of the program. */
                        c->spill_ip = 0;
                        v3d_setup_spill_base(c);
''')
edit(R, '''                        if (ip > range_end && !postponed_spill)
                                goto walk_done;
''', '''                        if (ip > range_end && !postponed_spill)
                                goto walk_done;
                        c->spill_ip = ip;
''')
edit(R, '''        /* Rebuild program ips */
        int32_t ip = 0;
        vir_for_each_inst_inorder(inst, c)
                inst->ip = ip++;

        if (!defer_graph_update) {
                v3d_update_spill_graph(c, c->spill_start_num_temps,
                                       spill_type == SPILL_TYPE_TMU,
                                       num_temps_before_spills);
        }
''', '''        /* Rebuild program ips. A deferred batch keeps the ips the live
         * intervals were computed with until its graph update: inserted
         * instructions repeat their neighbour's ip, so the next victim's
         * live range still bounds its walk.
         */
        if (!defer_graph_update) {
                v3d_renumber_ips(c);
                v3d_update_spill_graph(c, c->spill_start_num_temps,
                                       spill_type == SPILL_TYPE_TMU,
                                       num_temps_before_spills);
        }
''')
edit(R, '''static void
v3d_spill_reg(struct v3d_compile *c,''', '''static void
v3d_renumber_ips(struct v3d_compile *c)
{
        int32_t ip = 0;
        vir_for_each_inst_inorder(inst, c)
                inst->ip = ip++;
}

static void
v3d_spill_reg(struct v3d_compile *c,''')
edit(R, '''#endif
                        v3d_update_spill_graph(c, first_batch_temp,''', '''#endif
                        v3d_renumber_ips(c);
                        v3d_update_spill_graph(c, first_batch_temp,''')
print('ok')
