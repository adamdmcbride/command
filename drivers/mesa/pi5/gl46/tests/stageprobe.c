// stageprobe: which programmable-stage pipelines draw correctly on V3D 7.1.
// V3D has no tessellation or geometry hardware for GL; the driver runs TCS,
// TES and GS through compute (Codex's emulation). KHR-GL40 cases that use
// all five stages fail on the Pi, so this checks each stage combination with
// one full-viewport draw (two triangles, or two 3-vertex patches), each stage
// passing a value on and the FS writing it out as a colour.
//   stageprobe [case,...]   default: all cases
// Variants per pipeline: "flat" (constant), "uf" (float uniform read in
// every stage), "ud" (double uniform), "ubof" (float UBO), "ubo" (double
// UBO), "uboi" (dmat3 UBO array, dynamic index), "bv"/"bvr"/"bvi"/"bvm"
// (DrawElements/DrawRangeElements/DrawElementsInstanced/MultiDrawElements
// with base vertex 10, as KHR-GL40 AEP_shader_stages), "clip"/"clipx"/
// "cull"/"cullx" (distance 1, x, 1, -1 passed through every stage, as
// KHR-GL46 cull_distance item 6), "var" (double
// varyings through every stage), "xfb" (capture of the last stage, with
// rasterization on). Prints "CASE name pass|FAIL got=... want=..." and END.
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cases, failed;
static char log_buf[8192];

static GLuint shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glGetShaderInfoLog(s, sizeof log_buf, NULL, log_buf);
        printf("COMPILE_FAIL type=0x%x\n%s\n%s\n", type, log_buf, src);
        return 0;
    }
    return s;
}

/* Stage sources for one variant; a stage left NULL is not attached. */
struct pipe {
    const char *vs, *tcs, *tes, *gs, *fs;
};

/* A value 'v' travels through every stage. Each stage adds its own bit only
 * when what it read is right, so the FS colour tells which stage broke:
 * red = 0x01 VS, 0x02 TCS, 0x04 TES, 0x08 GS, 0x10 FS; green 255 = done. */
#define HDR "#version 460\n"

static const char *decl_uniform(const char *variant)
{
    if (!strcmp(variant, "uf"))
        return "uniform float uv;\n#define CHECK (uv == 3.0)\n";
    if (!strcmp(variant, "ud"))
        return "uniform double uv;\n#define CHECK (uv == 3.0lf)\n";
    if (!strcmp(variant, "ubo"))
        return "layout(std140, binding = 2) uniform B { dvec4 a; double b; } blk;\n"
               "#define CHECK (blk.a == dvec4(1, 2, 3, 4) && blk.b == 5.0lf)\n";
    if (!strcmp(variant, "ubof"))
        return "layout(std140, binding = 2) uniform B { vec4 a; float b; } blk;\n"
               "#define CHECK (blk.a == vec4(1, 2, 3, 4) && blk.b == 5.0)\n";
    if (!strcmp(variant, "uboi"))
        /* dmat3 array indexed by a uniform, as KHR-GL40 max_uniform_components does */
        return "layout(std140, binding = 2) uniform B { dmat3 m[4]; } blk; uniform int ix;\n"
               "#define CHECK (blk.m[ix][2] == dvec3(7, 8, 9) && blk.m[ix + 1][0] == dvec3(10, 11, 12))\n";
    return "#define CHECK true\n";
}

static int is_dvar(const char *variant) { return !strcmp(variant, "var"); }

static char *cat(const char *a, const char *b, const char *c)
{
    size_t n = strlen(a) + strlen(b) + strlen(c) + 1;
    char *s = malloc(n);
    snprintf(s, n, "%s%s%s", a, b, c);
    return s;
}

static void build_sources(struct pipe *p, int tess, int geom, const char *variant)
{
    const char *u = decl_uniform(variant);
    const int dv = is_dvar(variant);
    /* VS: full-screen quad as 2 triangles (6 vertices) */
    if (!strcmp(variant, "va64")) {
        /* ARB_vertex_attrib_64bit inputs, as KHR-GL40 fp64.varyings */
        p->vs = cat(HDR, u,
            "layout(location = 1) in double a; layout(location = 2) in dvec3 b; layout(location = 4) in double c2[2];\n"
            "out VS { flat int bits; } o;\n"
            "void main() { int i = gl_VertexID % 6; vec2 c[6] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,-1), vec2(1,1), vec2(-1,1));\n"
            "  gl_Position = vec4(c[i], 0, 1); o.bits = (a == 2.5lf && b == dvec3(1, 2, 3) && c2[0] == 4.0lf && c2[1] == 5.0lf) ? 1 : 0; }\n");
    } else if (!strncmp(variant, "bv", 2)) {
        /* indexed draws with a base vertex: the corner comes from an attribute */
        p->vs = cat(HDR, u,
            "layout(location = 0) in vec2 vertex;\n"
            "out VS { flat int bits; } o;\n"
            "void main() { gl_Position = vec4(vertex, 0, 1); o.bits = CHECK ? 1 : 0; }\n");
    } else if (tess == 2) {
        p->vs = cat(HDR, u,
            "out VS { flat int bits; } o;\n"
            "void main() { vec2 c[4] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(1,1), vec2(-1,1));\n"
            "  gl_Position = vec4(c[gl_VertexID % 4], 0, 1); o.bits = CHECK ? 1 : 0; }\n");
    } else
    p->vs = cat(HDR, u, dv ?
        "out VS { flat int bits; flat double d; flat dvec3 d3; } o;\n"
        "void main() { int i = gl_VertexID % 6; vec2 c[6] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,-1), vec2(1,1), vec2(-1,1));\n"
        "  gl_Position = vec4(c[i], 0, 1); o.bits = CHECK ? 1 : 0; o.d = 7.25lf; o.d3 = dvec3(1.5lf, -2.0lf, 1.0e-300lf); }\n" :
        "out VS { flat int bits; } o;\n"
        "void main() { int i = gl_VertexID % 6; vec2 c[6] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,-1), vec2(1,1), vec2(-1,1));\n"
        "  gl_Position = vec4(c[i], 0, 1); o.bits = CHECK ? 1 : 0; }\n");
    const char *dcheck = dv ? " && i[0].d == 7.25lf && i[0].d3 == dvec3(1.5lf, -2.0lf, 1.0e-300lf)" : "";
    const char *dfwd = dv ? " o[gl_InvocationID].d = i[gl_InvocationID].d; o[gl_InvocationID].d3 = i[gl_InvocationID].d3;" : "";
    const char *dblk = dv ? " flat double d; flat dvec3 d3;" : "";
    char buf[4096];
    p->tcs = p->tes = p->gs = NULL;
    const char *last_out = "VS";
    if (tess) {
        snprintf(buf, sizeof buf,
                 "layout(vertices = %d) out;\n"
                 "in VS { flat int bits;%s } i[];\n"
                 "out TC { flat int bits;%s } o[];\n"
                 "void main() { gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;\n"
                 "  o[gl_InvocationID].bits = i[gl_InvocationID].bits | ((CHECK%s) ? 2 : 0);%s\n"
                 "  gl_TessLevelInner[0] = 1.0; gl_TessLevelInner[1] = 1.0; gl_TessLevelOuter[0] = 1.0; gl_TessLevelOuter[1] = 1.0; gl_TessLevelOuter[2] = 1.0; gl_TessLevelOuter[3] = 1.0; }\n",
                 tess == 2 ? 4 : 3, dblk, dblk, dcheck, dfwd);
        p->tcs = cat(HDR, u, buf);
        snprintf(buf, sizeof buf,
                 "layout(%s, equal_spacing, ccw) in;\n"
                 "in TC { flat int bits;%s } i[];\n"
                 "out TE { flat int bits;%s } o;\n"
                 "void main() { gl_Position = %s;\n"
                 "  o.bits = i[0].bits | ((CHECK%s) ? 4 : 0);%s }\n",
                 tess == 2 ? "quads" : "triangles", dblk, dblk,
                 tess == 2 ? "mix(mix(gl_in[0].gl_Position, gl_in[1].gl_Position, gl_TessCoord.x), mix(gl_in[3].gl_Position, gl_in[2].gl_Position, gl_TessCoord.x), gl_TessCoord.y)" :
                             "gl_TessCoord.x * gl_in[0].gl_Position + gl_TessCoord.y * gl_in[1].gl_Position + gl_TessCoord.z * gl_in[2].gl_Position",
                 dcheck, dv ? " o.d = i[0].d; o.d3 = i[0].d3;" : "");
        p->tes = cat(HDR, u, buf);
        last_out = "TE";
    }
    if (geom) {
        snprintf(buf, sizeof buf,
                 "layout(triangles) in; layout(triangle_strip, max_vertices = 3) out;\n"
                 "in %s { flat int bits;%s } i[];\n"
                 "out GO { flat int bits;%s } o;\n"
                 "void main() { for (int k = 0; k < 3; k++) { gl_Position = gl_in[k].gl_Position;\n"
                 "  o.bits = i[k].bits | ((CHECK%s) ? 8 : 0);%s EmitVertex(); } EndPrimitive(); }\n",
                 last_out, dblk, dblk, dcheck, dv ? " o.d = i[k].d; o.d3 = i[k].d3;" : "");
        p->gs = cat(HDR, u, buf);
        last_out = "GO";
    }
    snprintf(buf, sizeof buf,
             "in %s { flat int bits;%s } i;\n"
             "out vec4 color;\n"
             "void main() { int b = i.bits | ((CHECK%s) ? 16 : 0); color = vec4(float(b) / 255.0, 1.0, 0.0, 1.0); }\n",
             last_out, dblk, dv ? " && i.d == 7.25lf && i.d3 == dvec3(1.5lf, -2.0lf, 1.0e-300lf)" : "");
    p->fs = cat(HDR, u, buf);
}

/* Insert 'decl' after the #version line and 'stmt' before the final '}' (or,
 * with 'before' set, before each occurrence of 'before'). */
static char *inject(const char *src, const char *decl, const char *stmt, const char *before)
{
    size_t n = strlen(src) + strlen(decl) + 8 * strlen(stmt) + 16;
    char *out = malloc(n), *o = out;
    const char *nl = strchr(src, '\n') + 1;
    o += sprintf(o, "%.*s%s", (int)(nl - src), src, decl);
    const char *rest = nl;
    if (before) {
        const char *hit;
        while ((hit = strstr(rest, before))) {
            o += sprintf(o, "%.*s%s ", (int)(hit - rest), rest, stmt);
            o += sprintf(o, "%s", before);
            rest = hit + strlen(before);
        }
        sprintf(o, "%s", rest);
    } else {
        const char *last = strrchr(rest, '}');
        sprintf(o, "%.*s %s %s", (int)(last - rest), rest, stmt, last);
    }
    return out;
}

/* gl_ClipDistance / gl_CullDistance[0] written by the VS and passed through
 * every other stage, as KHR-GL46 cull_distance functional item 6. */
static void add_distances(struct pipe *p, const char *variant)
{
    const int cull = !strncmp(variant, "cull", 4);
    const char *d = cull ? "gl_CullDistance" : "gl_ClipDistance";
    const char *expr = !strcmp(variant, "clipx") ? "gl_Position.x" :
                       !strcmp(variant, "cullx") ? "-1.0" : "1.0";
    char decl[512], stmt[512];
    snprintf(decl, sizeof decl, "out gl_PerVertex { vec4 gl_Position; float %s[1]; };\n", d);
    snprintf(stmt, sizeof stmt, "%s[0] = %s;", d, expr);
    p->vs = inject(p->vs, decl, stmt, NULL);
    char blk_in[256], blk_out[512];
    snprintf(blk_in, sizeof blk_in, "in gl_PerVertex { vec4 gl_Position; float %s[1]; } gl_in[];\n", d);
    if (p->tcs) {
        snprintf(decl, sizeof decl, "%sout gl_PerVertex { vec4 gl_Position; float %s[1]; } gl_out[];\n", blk_in, d);
        snprintf(stmt, sizeof stmt, "gl_out[gl_InvocationID].%s[0] = gl_in[gl_InvocationID].%s[0];", d, d);
        p->tcs = inject(p->tcs, decl, stmt, NULL);
        snprintf(blk_out, sizeof blk_out, "%sout gl_PerVertex { vec4 gl_Position; float %s[1]; };\n", blk_in, d);
        snprintf(stmt, sizeof stmt,
                 "%s[0] = gl_TessCoord.x * gl_in[0].%s[0] + gl_TessCoord.y * gl_in[1].%s[0] + gl_TessCoord.z * gl_in[2].%s[0];",
                 d, d, d, d);
        p->tes = inject(p->tes, blk_out, stmt, NULL);
    }
    if (p->gs) {
        snprintf(blk_out, sizeof blk_out, "%sout gl_PerVertex { vec4 gl_Position; float %s[1]; };\n", blk_in, d);
        snprintf(stmt, sizeof stmt, "%s[0] = gl_in[k].%s[0];", d, d);
        p->gs = inject(p->gs, blk_out, stmt, "EmitVertex();");
    }
}

static void run(const char *name, int tess, int geom, const char *variant, int xfb)
{
    struct pipe p;
    build_sources(&p, tess, geom, variant);
    const int dist = !strncmp(variant, "clip", 4) || !strncmp(variant, "cull", 4);
    if (dist) {
        add_distances(&p, variant);
        if (!strncmp(variant, "clip", 4))
            glEnable(GL_CLIP_DISTANCE0);
    }
    cases++;
    GLuint prog = glCreateProgram();
    const char *srcs[5] = {p.vs, p.tcs, p.tes, p.gs, p.fs};
    const GLenum types[5] = {GL_VERTEX_SHADER, GL_TESS_CONTROL_SHADER, GL_TESS_EVALUATION_SHADER,
                             GL_GEOMETRY_SHADER, GL_FRAGMENT_SHADER};
    for (int k = 0; k < 5; k++) {
        if (!srcs[k])
            continue;
        GLuint s = shader(types[k], srcs[k]);
        if (!s) {
            failed++;
            printf("CASE %s FAIL compile\n", name);
            return;
        }
        glAttachShader(prog, s);
    }
    const char *last_block = geom ? "GO" : tess ? "TE" : "VS";
    char dname[16];
    snprintf(dname, sizeof dname, "%s.d", last_block);
    const int xfbd = xfb && is_dvar(variant);
    if (xfb) {
        const char *v[] = {xfbd ? dname : "gl_Position"};
        glTransformFeedbackVaryings(prog, 1, v, GL_INTERLEAVED_ATTRIBS);
    }
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        glGetProgramInfoLog(prog, sizeof log_buf, NULL, log_buf);
        failed++;
        printf("CASE %s FAIL link: %s\n", name, log_buf);
        return;
    }
    GLuint fbo, rb, vao, ubo = 0, xb = 0, q = 0;
    glGenFramebuffers(1, &fbo);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 32, 32);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    glViewport(0, 0, 32, 32);
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glUseProgram(prog);
    GLint loc = glGetUniformLocation(prog, "uv");
    if (!strcmp(variant, "uf"))
        glUniform1f(loc, 3.0f);
    if (!strcmp(variant, "ud"))
        glUniform1d(loc, 3.0);
    if (!strcmp(variant, "ubo") || !strcmp(variant, "ubof") || !strcmp(variant, "uboi")) {
        double data[6] = {1, 2, 3, 4, 5, 0};
        float fdata[8] = {1, 2, 3, 4, 5, 0, 0, 0};
        /* std140 dmat3: 3 columns of 32 bytes (dvec3 padded to dvec4); m[1] col 2 = 7,8,9, m[2] col 0 = 10,11,12 */
        double mdata[4 * 3 * 4] = {0};
        mdata[1 * 12 + 2 * 4 + 0] = 7, mdata[1 * 12 + 2 * 4 + 1] = 8, mdata[1 * 12 + 2 * 4 + 2] = 9;
        mdata[2 * 12 + 0] = 10, mdata[2 * 12 + 1] = 11, mdata[2 * 12 + 2] = 12;
        glGenBuffers(1, &ubo);
        glBindBuffer(GL_UNIFORM_BUFFER, ubo);
        if (!strcmp(variant, "ubo"))
            glBufferData(GL_UNIFORM_BUFFER, sizeof data, data, GL_STATIC_DRAW);
        else if (!strcmp(variant, "ubof"))
            glBufferData(GL_UNIFORM_BUFFER, sizeof fdata, fdata, GL_STATIC_DRAW);
        else
            glBufferData(GL_UNIFORM_BUFFER, sizeof mdata, mdata, GL_STATIC_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, 2, ubo);
        glUniform1i(glGetUniformLocation(prog, "ix"), 1);
    }
    if (xfb) {
        glGenBuffers(1, &xb);
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, xb);
        glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 6 * 16, NULL, GL_DYNAMIC_READ);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, xb);
        glGenQueries(1, &q);
        glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, q);
        glBeginTransformFeedback(GL_TRIANGLES);
    }
    const GLenum mode = tess ? GL_PATCHES : GL_TRIANGLES;
    if (tess)
        glPatchParameteri(GL_PATCH_VERTICES, tess == 2 ? 4 : 3);
    GLuint vb = 0, eb = 0;
    GLuint ab = 0;
    if (!strcmp(variant, "va64")) {
        /* per vertex: a, b.xyz, c2[0], c2[1] */
        double v[6][6];
        for (int k = 0; k < 6; k++) {
            v[k][0] = 2.5, v[k][1] = 1, v[k][2] = 2, v[k][3] = 3, v[k][4] = 4, v[k][5] = 5;
        }
        glGenBuffers(1, &ab);
        glBindBuffer(GL_ARRAY_BUFFER, ab);
        glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STATIC_DRAW);
        glVertexAttribLPointer(1, 1, GL_DOUBLE, sizeof v[0], (void *)0);
        glVertexAttribLPointer(2, 3, GL_DOUBLE, sizeof v[0], (void *)8);
        glVertexAttribLPointer(4, 1, GL_DOUBLE, sizeof v[0], (void *)32);
        glVertexAttribLPointer(5, 1, GL_DOUBLE, sizeof v[0], (void *)40);
        for (int k = 1; k <= 5; k++)
            if (k != 3)
                glEnableVertexAttribArray(k);
    }
    if (!strncmp(variant, "bv", 2)) {
        /* 10 wrong vertices, then the quad; indices 0..5 with base vertex 10 */
        float v[16 * 2];
        for (int k = 0; k < 10; k++)
            v[2 * k] = v[2 * k + 1] = 0.25f;
        const float c[12] = {-1, -1, 1, -1, -1, 1, 1, -1, 1, 1, -1, 1};
        memcpy(v + 20, c, sizeof c);
        const GLuint idx[6] = {0, 1, 2, 3, 4, 5};
        glGenBuffers(1, &vb);
        glBindBuffer(GL_ARRAY_BUFFER, vb);
        glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STATIC_DRAW);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
        glEnableVertexAttribArray(0);
        glGenBuffers(1, &eb);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, eb);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof idx, idx, GL_STATIC_DRAW);
        if (!strcmp(variant, "bv"))
            glDrawElementsBaseVertex(mode, 6, GL_UNSIGNED_INT, 0, 10);
        else if (!strcmp(variant, "bvr"))
            glDrawRangeElementsBaseVertex(mode, 0, 5, 6, GL_UNSIGNED_INT, 0, 10);
        else if (!strcmp(variant, "bvi"))
            glDrawElementsInstancedBaseVertex(mode, 6, GL_UNSIGNED_INT, 0, 1, 10);
        else {
            const GLsizei count[2] = {3, 3};
            const void *off[2] = {(void *)0, (void *)(3 * sizeof(GLuint))};
            const GLint base[2] = {10, 10};
            glMultiDrawElementsBaseVertex(mode, count, GL_UNSIGNED_INT, off, 2, base);
        }
    } else {
        glDrawArrays(mode, 0, tess == 2 ? 4 : 6);
    }
    if (xfb) {
        glEndTransformFeedback();
        glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
    }
    const int want_bits = 1 | 16 | (tess ? 6 : 0) | (geom ? 8 : 0);
    /* which of px0 (0,0), mid (16,16), far (31,31) should be drawn */
    int drawn[3] = {1, 1, 1};
    if (!strcmp(variant, "clipx"))
        drawn[0] = 0;
    if (!strcmp(variant, "cullx"))
        drawn[0] = drawn[1] = drawn[2] = 0;
    uint8_t px[4 * 4];
    glReadPixels(0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
    uint8_t mid[4], far[4];
    glReadPixels(16, 16, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, mid);
    glReadPixels(31, 31, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, far);
    int bad = 0;
    char why[256] = "";
    const uint8_t *pp[3] = {px, mid, far};
    for (int k = 0; k < 3; k++) {
        if (drawn[k] ? (pp[k][0] != want_bits || pp[k][1] != 255 || pp[k][2] != 0) :
                       (pp[k][0] != 0 || pp[k][1] != 0 || pp[k][2] != 255)) {
            bad = 1;
            snprintf(why + strlen(why), sizeof why - strlen(why), " px%d=(%u,%u,%u)", k, pp[k][0], pp[k][1], pp[k][2]);
        }
    }
    if (xfb) {
        GLuint n = 0;
        glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
        float *f = glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 6 * 16, GL_MAP_READ_BIT);
        int xbad = n != 2 || !f;
        if (f && xfbd) {
            const double *d = (const double *)f;
            for (int k = 0; k < 6; k++)
                if (d[k] != 7.25)
                    xbad = 1;
            if (xbad)
                snprintf(why + strlen(why), sizeof why - strlen(why), " xfbd n=%u first=%g", n, d[0]);
            glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
        } else if (f) {
            /* 6 captured positions, each a corner of the quad with z 0, w 1. */
            for (int k = 0; k < 6; k++)
                if ((f[4 * k] != 1 && f[4 * k] != -1) || (f[4 * k + 1] != 1 && f[4 * k + 1] != -1) ||
                    f[4 * k + 2] != 0 || f[4 * k + 3] != 1)
                    xbad = 1;
            if (xbad)
                snprintf(why + strlen(why), sizeof why - strlen(why), " xfb n=%u first=(%g,%g,%g,%g)", n, f[0], f[1], f[2], f[3]);
            glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
        }
        bad |= xbad;
    }
    GLenum err = glGetError();
    if (err)
        bad = 1;
    if (bad)
        failed++;
    printf("CASE %s %s want_bits=%d%s err=0x%x\n", name, bad ? "FAIL" : "pass", want_bits, why, err);
    glDisable(GL_CLIP_DISTANCE0);
    glDeleteProgram(prog);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &rb);
    glDeleteVertexArrays(1, &vao);
    if (ubo)
        glDeleteBuffers(1, &ubo);
    if (vb)
        glDeleteBuffers(1, &vb);
    if (ab)
        glDeleteBuffers(1, &ab);
    if (eb)
        glDeleteBuffers(1, &eb);
    if (xb)
        glDeleteBuffers(1, &xb);
    if (q)
        glDeleteQueries(1, &q);
}

/* KHR-GL46 cull_distance.coverage, VS+TCS+TES+GS+FS stage: one patch of one
 * vertex, TES isolines point_mode, GS turns the point into a quad; transform
 * feedback captures the GS's int output (gs=1) or the TES's (gs=0). */
static void run_isopt(const char *name, int gs)
{
    static const char *vs = HDR "flat out int out_vs; void main() { gl_Position = vec4(0, 0, 0, 1); out_vs = 8; }\n";
    static const char *tcs = HDR "layout(vertices = 1) out; flat in int out_vs[]; flat out int out_tc[];\n"
        "void main() { out_tc[gl_InvocationID] = out_vs[0] == 8 ? 8 : -1; gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;\n"
        "  gl_TessLevelInner[0] = 1.0; gl_TessLevelInner[1] = 1.0; gl_TessLevelOuter[0] = 1.0; gl_TessLevelOuter[1] = 1.0; gl_TessLevelOuter[2] = 1.0; gl_TessLevelOuter[3] = 1.0; }\n";
    static const char *tes = HDR "layout(isolines, point_mode) in; flat in int out_tc[]; flat out int out_te;\n"
        "void main() { out_te = out_tc[0] == 8 ? 8 : 0; gl_Position = vec4(0, 0, 0, 1); }\n";
    static const char *gsrc = HDR "layout(points) in; layout(triangle_strip, max_vertices = 4) out; flat in int out_te[]; flat out int out_gs;\n"
        "void main() { int r = out_te[0] == 8 ? 8 : -1;\n"
        "  gl_Position = vec4(-1, 1, 0, 1); out_gs = r; EmitVertex(); gl_Position = vec4(-1, -1, 0, 1); out_gs = r; EmitVertex();\n"
        "  gl_Position = vec4(1, 1, 0, 1); out_gs = r; EmitVertex(); gl_Position = vec4(1, -1, 0, 1); out_gs = r; EmitVertex(); EndPrimitive(); }\n";
    static const char *fs = HDR "flat in int out_gs; out vec4 c; void main() { c = vec4(out_gs == 8 ? 1 : 0, 1, 0, 1); }\n";
    cases++;
    GLuint prog = glCreateProgram();
    glAttachShader(prog, shader(GL_VERTEX_SHADER, vs));
    glAttachShader(prog, shader(GL_TESS_CONTROL_SHADER, tcs));
    glAttachShader(prog, shader(GL_TESS_EVALUATION_SHADER, tes));
    if (gs) {
        glAttachShader(prog, shader(GL_GEOMETRY_SHADER, gsrc));
        glAttachShader(prog, shader(GL_FRAGMENT_SHADER, fs));
    }
    const char *v[] = {gs ? "out_gs" : "out_te"};
    glTransformFeedbackVaryings(prog, 1, v, GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        glGetProgramInfoLog(prog, sizeof log_buf, NULL, log_buf);
        failed++;
        printf("CASE %s FAIL link: %s\n", name, log_buf);
        return;
    }
    GLuint vao, xb, q, fbo, rb;
    glGenFramebuffers(1, &fbo);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 32, 32);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    glViewport(0, 0, 32, 32);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glUseProgram(prog);
    glGenBuffers(1, &xb);
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, xb);
    int init[8] = {-7, -7, -7, -7, -7, -7, -7, -7};
    glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, sizeof init, init, GL_DYNAMIC_READ);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, xb);
    glGenQueries(1, &q);
    if (!gs)
        glEnable(GL_RASTERIZER_DISCARD);
    glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, q);
    glBeginTransformFeedback(gs ? GL_TRIANGLES : GL_POINTS);
    glPatchParameteri(GL_PATCH_VERTICES, 1);
    glDrawArrays(GL_PATCHES, 0, 1);
    glEndTransformFeedback();
    glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
    glDisable(GL_RASTERIZER_DISCARD);
    GLuint n = 0;
    glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
    const int *r = glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, sizeof init, GL_MAP_READ_BIT);
    /* isolines with outer levels 1,1 and point_mode: 2 points; the GS makes 2 triangles each */
    const unsigned want_n = gs ? 4 : 2;
    int bad = n != want_n || !r || r[0] != 8;
    printf("CASE %s %s primitives=%u (want %u) first=%d,%d,%d err=0x%x\n", name, bad ? "FAIL" : "pass", n, want_n,
           r ? r[0] : 0, r ? r[1] : 0, r ? r[2] : 0, glGetError());
    if (bad)
        failed++;
    if (r)
        glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
    glDeleteBuffers(1, &xb);
    glDeleteQueries(1, &q);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(prog);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &rb);
}

int main(int argc, char **argv)
{
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (!eglInitialize(dpy, NULL, NULL))
        return 2;
    eglBindAPI(EGL_OPENGL_API);
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6,
                     EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx))
        return 2;
    printf("CONTEXT %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    const char *want = argc > 1 ? argv[1] : "all";
    static const struct { const char *name; int tess, geom; } pipes[] = {
        {"vf", 0, 0}, {"vgf", 0, 1}, {"vttf", 1, 0}, {"vttgf", 1, 1}, {"vqtf", 2, 0}, {"vqtgf", 2, 1},
    };
    static const char *variants[] = {"flat", "uf", "ud", "ubof", "ubo", "uboi", "var", "bv", "bvr", "bvi", "bvm", "va64", "clip", "clipx", "cull", "cullx"};
    char name[64];
    for (unsigned a = 0; a < sizeof pipes / sizeof pipes[0]; a++) {
        for (unsigned b = 0; b < sizeof variants / sizeof variants[0]; b++) {
            /* the quads pipelines draw one 4-vertex patch: no indexed or va64 cases */
            if (pipes[a].tess == 2 && (variants[b][0] == 'b' || !strcmp(variants[b], "va64") || !strcmp(variants[b], "var") ||
                                       !strncmp(variants[b], "cl", 2) || !strncmp(variants[b], "cu", 2)))
                continue;
            snprintf(name, sizeof name, "%s.%s", pipes[a].name, variants[b]);
            if (strcmp(want, "all") && !strstr(want, name))
                continue;
            run(name, pipes[a].tess, pipes[a].geom, variants[b], 0);
        }
        if (pipes[a].tess == 2)
            continue;
        snprintf(name, sizeof name, "%s.xfb", pipes[a].name);
        if (!strcmp(want, "all") || strstr(want, name))
            run(name, pipes[a].tess, pipes[a].geom, "flat", 1);
        snprintf(name, sizeof name, "%s.xfbd", pipes[a].name);
        if (!strcmp(want, "all") || strstr(want, name))
            run(name, pipes[a].tess, pipes[a].geom, "var", 1);
    }
    if (!strcmp(want, "all") || strstr(want, "isopt.te"))
        run_isopt("isopt.te", 0);
    if (!strcmp(want, "all") || strstr(want, "isopt.gs"))
        run_isopt("isopt.gs", 1);
    printf("END cases=%d failed=%d\n", cases, failed);
    return failed != 0;
}
