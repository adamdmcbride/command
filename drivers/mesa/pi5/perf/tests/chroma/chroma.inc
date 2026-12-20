// SPDX-License-Identifier: MIT
/* Include at the end of v3d_resource.c in the disposable test build only. */
extern void chroma_cases(struct pipe_context *, struct pipe_resource *,
                         struct pipe_resource *, struct pipe_resource *, unsigned);
__attribute__((constructor)) static void
chroma_init(void)
{
        static struct v3d_screen screen;
        static struct v3d_context ctx;
        static struct v3d_resource luma, uv, alias, other;
        static struct v3d_bo bos[3];
        v3d_resource_screen_init(&screen.base);
        ctx.screen = &screen;
        ctx.base.screen = &screen.base;
        luma.base.next = &uv.base;
        luma.base.format = PIPE_FORMAT_NV12;
        uv.base.format = alias.base.format = other.base.format = PIPE_FORMAT_R8G8_UNORM;
        luma.base.width0 = luma.base.height0 = 4;
        uv.base.width0 = uv.base.height0 = 2;
        struct v3d_resource *resources[] = { &luma, &uv, &alias, &other };
        for (unsigned i = 0; i < 4; ++i) {
                struct pipe_resource *p = &resources[i]->base;
                p->screen = &screen.base;
                p->target = PIPE_TEXTURE_2D;
                p->depth0 = p->array_size = 1;
                pipe_reference_init(&p->reference, 1);
        }
        uv.bo = alias.bo = &bos[1];
        other.bo = &bos[2];
        for (unsigned shared = 0; shared <= 1; ++shared) {
                luma.bo = &bos[shared];
                chroma_cases(&ctx.base, &luma.base, &alias.base, &other.base, shared);
        }
        u_transfer_helper_destroy(screen.base.transfer_helper);
}
