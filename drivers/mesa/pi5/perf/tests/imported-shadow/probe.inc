// SPDX-License-Identifier: MIT
/* Test-only access to private C structs in v3d_resource.c. */
static struct v3d_screen test_screen;
static struct v3d_context test_pipe;
static struct v3d_resource test_src[6], test_dst[6];
static struct v3d_sampler_view test_view[6];
static struct v3d_bo test_bo[5];

extern void shadow_test_run(void);
extern void shadow_test_copy(unsigned view);
static void
test_copy(struct pipe_context *ctx, const struct pipe_blit_info *info)
{
        shadow_test_copy(v3d_resource(info->dst.resource) - test_dst);
}

void shadow_op(unsigned op, unsigned i);
void
shadow_op(unsigned op, unsigned i)
{
        struct pipe_screen *s = &test_screen.base;
        switch (op) {
        case 0: v3d_update_shadow_texture(&test_pipe.base, &test_view[i].base); break;
        case 1:
#ifdef SHADOW_COARSE
                v3d_external_epoch_bump(&test_screen.ext_epoch);
#else
                if (s->resource_changed)
                        s->resource_changed(s, &test_src[i].base);
#endif
                break;
        case 2: test_src[i].writes++; break;
        case 3: v3d_external_epoch_bump(&test_screen.ext_epoch); break;
        }
}

__attribute__((constructor)) static void
test_shadow_init(void)
{
        struct pipe_screen *s = &test_screen.base;
        v3d_resource_screen_init(s);
        test_pipe.screen = &test_screen;
        test_pipe.base.screen = s;
        test_pipe.base.blit = test_copy;
        for (unsigned i = 0; i < 6; ++i) {
                test_src[i].bo = &test_bo[i == 5 ? 0 : i];
                test_src[i].writes = 1;
                test_src[i].base.screen = test_dst[i].base.screen = s;
                test_src[i].base.format = test_dst[i].base.format = PIPE_FORMAT_R8G8B8A8_UNORM;
                test_dst[i].base.width0 = test_dst[i].base.height0 = 8;
                test_view[i].base.texture = &test_src[i].base;
                test_view[i].texture = &test_dst[i].base;
        }
        test_src[0].base.next = &test_src[1].base;
        test_src[1].base.next = &test_src[2].base;
        test_bo[4].private = true;
        shadow_test_run();
        u_transfer_helper_destroy(s->transfer_helper);
}
