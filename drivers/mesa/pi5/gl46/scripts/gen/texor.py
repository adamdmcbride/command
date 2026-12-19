import sys
p = sys.argv[1] + '/src/gallium/drivers/v3d/v3dx_state.c'
s = open(p).read()
anchor = '''                /* An ASTC view decoded to unorm8 reads its RGBA8 shadow. */
                tex.texture_type = v3d_get_tex_format(&screen->devinfo,
                                                      v3d_astc_unorm8_view(so) ?
                                                      prsc->format : cso->format);
'''
assert s.count(anchor) == 1
s = s.replace(anchor, anchor + '''#if V3D_VERSION == 71
                /* Debug only (9005, not in the series): probe spare state
                 * bits on ASTC textures. V3D_ASTC_TEX_OR="word:mask,..."
                 * ORs 32-bit masks into the packed record below. */
                astc_or = util_format_is_astc(cso->format) ?
                          getenv("V3D_ASTC_TEX_OR") : NULL;
#endif
''')
anchor2 = '''        v3dx_pack(map, TEXTURE_SHADER_STATE, tex) {
                if (prsc->target != PIPE_BUFFER) {
                        v3d_setup_texture_shader_state(&v3d->screen->devinfo,
                                                       &tex, prsc,
                                                       cso->u.tex.first_level,'''
assert s.count(anchor2) == 1
s = s.replace(anchor2, '''        const char *astc_or = NULL;
''' + anchor2)
end = """#endif
        };

        so->serial_id = rsc->serial_id;
}
"""
assert s.count(end) == 1
s = s.replace(end, """#endif
        };

        for (const char *o = astc_or; o && *o; ) {
                char *e;
                unsigned w = strtoul(o, &e, 0);
                if (*e != ':' || w > 5)
                        break;
                uint32_t m = strtoul(e + 1, &e, 0);
                ((uint32_t *)map)[w] |= m;
                fprintf(stderr, "V3D_ASTC_TEX_OR word %u |= 0x%08x\\n", w, m);
                if (*e != ',')
                        break;
                o = e + 1;
        }
        so->serial_id = rsc->serial_id;
}
""")
open(p, 'w').write(s)
print("ok")
