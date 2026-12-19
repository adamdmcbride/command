// gl46 probe: pixel checks for features the GL 4.6 lane adds, where the
// CTS is thin or needs a higher context. EGL surfaceless, private FBO.
//   probe [test...]      tests: cull derivative streams ... fbfetchzs stencilexport depthclampsep astchdr astc3d (default: all)
// Each test prints "CHECK name pass|FAIL detail" and the program ends with
// "END checks=N failed=M". Under the M5 no-device shim pixels are not
// meaningful; there it checks that every program compiles, links and draws.
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failed, nogpu;
#define W 64
#define H 64

static void check(const char *name, int ok, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
#include <stdarg.h>
static void check(const char *name, int ok, const char *fmt, ...)
{
    char buf[512] = "";
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    checks++;
    if (nogpu) {
        printf("CHECK %s ran %s\n", name, buf);
        return;
    }
    if (!ok)
        failed++;
    printf("CHECK %s %s %s\n", name, ok ? "pass" : "FAIL", buf);
}

static GLuint shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        printf("COMPILE_FAIL type=0x%x\n%s\n", type, log);
        failed++;
        return 0;
    }
    return s;
}

static GLuint program(const char *vs, const char *tcs, const char *tes, const char *gs,
                      const char *fs)
{
    GLuint p = glCreateProgram();
    const char *src[5] = {vs, tcs, tes, gs, fs};
    const GLenum type[5] = {GL_VERTEX_SHADER, GL_TESS_CONTROL_SHADER, GL_TESS_EVALUATION_SHADER,
                            GL_GEOMETRY_SHADER, GL_FRAGMENT_SHADER};
    for (int i = 0; i < 5; i++) {
        if (!src[i])
            continue;
        GLuint s = shader(type[i], src[i]);
        if (!s)
            return 0;
        glAttachShader(p, s);
    }
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        printf("LINK_FAIL\n%s\n", log);
        failed++;
        return 0;
    }
    return p;
}

static GLuint fbo, color;
static void target(void)
{
    glGenTextures(1, &color);
    glBindTexture(GL_TEXTURE_2D, color);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32F, W, H);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    glViewport(0, 0, W, H);
}

static float pix[W * H * 4];
static void readback(void)
{
    glFinish();
    memset(pix, 0, sizeof pix);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_FLOAT, pix);
}
static int covered(void)
{
    int n = 0;
    for (int i = 0; i < W * H; i++)
        n += pix[i * 4 + 3] > 0.5f;
    return n;
}

/* ---- cull distances ------------------------------------------------------ */
static const char *cull_vs =
    "#version 450\n"
    "layout(location=0) in vec4 pos_d;\n" /* xy position, z cull distance 0, w cull 1 */
    "out gl_PerVertex { vec4 gl_Position; float gl_PointSize; float gl_ClipDistance[1]; float gl_CullDistance[2]; };\n"
    "uniform int stage_writes;\n"
    "void main() {\n"
    "  gl_Position = vec4(pos_d.xy, 0.0, 1.0);\n"
    "  gl_PointSize = 8.0;\n"
    "  gl_ClipDistance[0] = 1.0;\n"
    "  gl_CullDistance[0] = pos_d.z;\n"
    "  gl_CullDistance[1] = pos_d.w;\n"
    "}\n";
static const char *cull_gs =
    "#version 450\n"
    "layout(triangles) in; layout(triangle_strip, max_vertices=3) out;\n"
    "in gl_PerVertex { vec4 gl_Position; float gl_PointSize; float gl_ClipDistance[1]; float gl_CullDistance[2]; } gl_in[];\n"
    "out gl_PerVertex { vec4 gl_Position; float gl_PointSize; float gl_ClipDistance[1]; float gl_CullDistance[2]; };\n"
    "void main() {\n"
    "  for (int i = 0; i < 3; i++) {\n"
    "    gl_Position = gl_in[i].gl_Position; gl_ClipDistance[0] = 1.0;\n"
    "    gl_CullDistance[0] = gl_in[i].gl_CullDistance[0]; gl_CullDistance[1] = gl_in[i].gl_CullDistance[1];\n"
    "    EmitVertex();\n"
    "  }\n"
    "}\n";
static const char *cull_fs =
    "#version 450\n"
    "out vec4 c;\n"
    "void main() { c = vec4(1.0); }\n";

static void draw_tri(GLuint prog, const float *v, int count, GLenum mode, int expect_min,
                     int expect_max, const char *name)
{
    GLuint vao, vbo;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, count * 4 * sizeof(float), v, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, 0);
    glEnableVertexAttribArray(0);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(prog);
    glDrawArrays(mode, 0, count);
    readback();
    int n = covered();
    check(name, n >= expect_min && n <= expect_max, "covered=%d expected=[%d,%d] err=0x%x", n,
          expect_min, expect_max, glGetError());
    glDeleteBuffers(1, &vbo);
    glDeleteVertexArrays(1, &vao);
}

static void test_cull(void)
{
    glEnable(GL_CLIP_DISTANCE0);
    glEnable(GL_PROGRAM_POINT_SIZE);
    GLuint progs[2] = {program(cull_vs, NULL, NULL, NULL, cull_fs),
                       program(cull_vs, NULL, NULL, cull_gs, cull_fs)};
    for (int g = 0; g < 2; g++) {
        if (!progs[g])
            continue;
        char name[64];
        /* A half-screen triangle covers 2048 of 4096 pixels (diagonal split). */
        const float base[3][2] = {{-1, -1}, {1, -1}, {-1, 1}};
        float v[12];
        struct { float d0[3], d1[3]; int lo, hi; const char *what; } cases[] = {
            {{1, 1, 1}, {1, 1, 1}, 2000, 2100, "all_positive"},
            {{-1, -1, -1}, {1, 1, 1}, 0, 0, "d0_all_negative"},
            {{1, 1, 1}, {-2, -0.5f, -3}, 0, 0, "d1_all_negative"},
            {{-1, -1, 1}, {1, 1, 1}, 2000, 2100, "d0_one_positive"},
            {{1, -1, -1}, {-1, 1, -1}, 2000, 2100, "both_mixed"},
            {{0, -1, -1}, {1, 1, 1}, 2000, 2100, "d0_zero_vertex"},
            {{-1, -1, -1e-6f}, {1, 1, 1}, 0, 0, "d0_tiny_negative"},
        };
        for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; c++) {
            for (int i = 0; i < 3; i++) {
                v[i * 4 + 0] = base[i][0];
                v[i * 4 + 1] = base[i][1];
                v[i * 4 + 2] = cases[c].d0[i];
                v[i * 4 + 3] = cases[c].d1[i];
            }
            snprintf(name, sizeof name, "cull.%s.tri.%s", g ? "gs" : "vs", cases[c].what);
            draw_tri(progs[g], v, 3, GL_TRIANGLES, cases[c].lo, cases[c].hi, name);
        }
        if (g == 0) {
            /* Points: one vertex each; culled iff negative. 8x8 point = 64 px. */
            float p[8] = {-0.5f, 0, 1, 1, 0.5f, 0, -1, 1};
            draw_tri(progs[0], p, 2, GL_POINTS, 60, 68, "cull.vs.points.one_of_two");
            /* Lines: culled iff both ends negative on one distance. */
            float l1[8] = {-1, 0.1f, -1, 1, 1, 0.1f, 1, 1};
            draw_tri(progs[0], l1, 2, GL_LINES, 60, 68, "cull.vs.line.mixed");
            float l2[8] = {-1, 0.1f, -1, 1, 1, 0.1f, -1, 1};
            draw_tri(progs[0], l2, 2, GL_LINES, 0, 0, "cull.vs.line.both_negative");
        }
    }
    glDisable(GL_CLIP_DISTANCE0);
    GLint maxcull = -1, maxcomb = -1;
    glGetIntegerv(0x82F9, &maxcull);
    glGetIntegerv(0x82FA, &maxcomb);
    check("cull.limits", maxcull >= 8 && maxcomb >= 8, "MAX_CULL_DISTANCES=%d COMBINED=%d", maxcull,
          maxcomb);
}

/* ---- fine and coarse derivatives ---------------------------------------- */
static void test_derivative(void)
{
    static const char *vs =
        "#version 450\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    static const char *fs =
        "#version 450\n"
        "out vec4 c;\n"
        "void main() {\n"
        "  float f = gl_FragCoord.x * gl_FragCoord.y;\n"
        "  c = vec4(dFdxFine(f), dFdyFine(f), dFdxCoarse(f), dFdyCoarse(f));\n"
        "}\n";
    GLuint p = program(vs, NULL, NULL, NULL, fs);
    if (!p)
        return;
    GLuint vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glUseProgram(p);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    /* f = x*y with pixel centres at +0.5: fine d/dx = y (this row), fine
     * d/dy = x (this column). Coarse values must be one of the quad's. */
    int bad_fine = 0, bad_coarse = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const float *c = &pix[(y * W + x) * 4];
            float fy = y + 0.5f, fx = x + 0.5f;
            if (fabsf(c[0] - fy) > 1e-3f || fabsf(c[1] - fx) > 1e-3f)
                bad_fine++;
            int qy = y & ~1, qx = x & ~1;
            int okx = fabsf(c[2] - (qy + 0.5f)) < 1e-3f || fabsf(c[2] - (qy + 1.5f)) < 1e-3f;
            int oky = fabsf(c[3] - (qx + 0.5f)) < 1e-3f || fabsf(c[3] - (qx + 1.5f)) < 1e-3f;
            bad_coarse += !(okx && oky);
        }
    const float *c0 = &pix[(1 * W + 0) * 4];
    check("derivative.fine", bad_fine == 0, "wrong=%d of %d sample(0,1)=%.3f,%.3f", bad_fine, W * H,
          c0[0], c0[1]);
    check("derivative.coarse", bad_coarse == 0, "wrong=%d of %d", bad_coarse, W * H);
    glDeleteVertexArrays(1, &vao);
}


/* ---- vertex streams: per-stream capture, queries, overflow --------------- */
static void test_streams(void)
{
    static const char *vs = "#version 400 core\nvoid main() { gl_Position = vec4(0); }\n";
    static const char *gs =
        "#version 400 core\n"
        "layout(points) in; layout(points, max_vertices=32) out;\n"
        "layout(stream=0) out float s0;\n"
        "layout(stream=1) out float s1;\n"
        "layout(stream=2) out float s2;\n"
        "layout(stream=3) out vec2 s3;\n"
        "uniform ivec4 n;\n"
        "void main() {\n"
        "  int base = gl_PrimitiveIDIn * 100;\n"
        "  gl_Position = vec4(0.0, 0.0, 0.0, 1.0);\n"
        "  for (int i = 0; i < n.x; i++) { s0 = float(base + i); EmitStreamVertex(0); }\n"
        "  for (int i = 0; i < n.y; i++) { s1 = float(base + 10 + i); EmitStreamVertex(1); }\n"
        "  for (int i = 0; i < n.z; i++) { s2 = float(base + 20 + i); EmitStreamVertex(2); }\n"
        "  for (int i = 0; i < n.w; i++) { s3 = vec2(base + 30 + i, -1); EmitStreamVertex(3); }\n"
        "}\n";
    static const char *fs = "#version 400 core\nout vec4 c;\nvoid main() { c = vec4(1); }\n";
    GLint streams = 0;
    glGetIntegerv(GL_MAX_VERTEX_STREAMS, &streams);
    check("streams.limit", streams >= 4, "MAX_VERTEX_STREAMS=%d", streams);
    if (streams < 4)
        return;
    GLuint p = glCreateProgram();
    GLuint a = shader(GL_VERTEX_SHADER, vs), b = shader(GL_GEOMETRY_SHADER, gs),
           c = shader(GL_FRAGMENT_SHADER, fs);
    if (!a || !b || !c)
        return;
    glAttachShader(p, a); glAttachShader(p, b); glAttachShader(p, c);
    const char *vars[] = {"s0", "gl_NextBuffer", "s1", "gl_NextBuffer", "s2", "gl_NextBuffer", "s3"};
    glTransformFeedbackVaryings(p, 7, vars, GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        printf("LINK_FAIL\n%s\n", log);
        failed++;
        return;
    }
    glUseProgram(p);
    /* Capacities in vertices: 64, 64, 5, 64. Stream 2 overflows. */
    const int cap[4] = {64, 64, 5, 64}, width[4] = {1, 1, 1, 2};
    GLuint buf[4];
    glGenBuffers(4, buf);
    for (int i = 0; i < 4; i++) {
        float poison[128];
        for (int j = 0; j < 128; j++) poison[j] = -7;
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, buf[i]);
        glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, sizeof poison, poison, GL_STATIC_READ);
        glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, i, buf[i], 0, cap[i] * width[i] * 4);
    }
    GLuint vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    const int n[4] = {3, 2, 4, 1}; /* per input point; 2 points drawn */
    glUniform4i(glGetUniformLocation(p, "n"), n[0], n[1], n[2], n[3]);
    GLuint q[4][3], any;
    glGenQueries(12, &q[0][0]);
    glGenQueries(1, &any);
    for (int k = 0; k < 4; k++) {
        glBeginQueryIndexed(GL_PRIMITIVES_GENERATED, k, q[k][0]);
        glBeginQueryIndexed(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, k, q[k][1]);
        glBeginQueryIndexed(GL_TRANSFORM_FEEDBACK_STREAM_OVERFLOW, k, q[k][2]);
    }
    glBeginQuery(GL_TRANSFORM_FEEDBACK_OVERFLOW, any);
    glEnable(GL_RASTERIZER_DISCARD);
    glBeginTransformFeedback(GL_POINTS);
    glDrawArrays(GL_POINTS, 0, 2);
    glEndTransformFeedback();
    glDisable(GL_RASTERIZER_DISCARD);
    for (int k = 0; k < 4; k++) {
        glEndQueryIndexed(GL_PRIMITIVES_GENERATED, k);
        glEndQueryIndexed(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN, k);
        glEndQueryIndexed(GL_TRANSFORM_FEEDBACK_STREAM_OVERFLOW, k);
    }
    glEndQuery(GL_TRANSFORM_FEEDBACK_OVERFLOW);
    for (int k = 0; k < 4; k++) {
        GLuint gen = 0, wr = 0, of = 0;
        glGetQueryObjectuiv(q[k][0], GL_QUERY_RESULT, &gen);
        glGetQueryObjectuiv(q[k][1], GL_QUERY_RESULT, &wr);
        glGetQueryObjectuiv(q[k][2], GL_QUERY_RESULT, &of);
        int want = 2 * n[k], wrote = want < cap[k] ? want : cap[k];
        char name[64];
        snprintf(name, sizeof name, "streams.query.%d", k);
        check(name, (int)gen == want && (int)wr == wrote && of == (GLuint)(want > cap[k]),
              "generated=%u/%d written=%u/%d overflow=%u", gen, want, wr, wrote, of);
        /* Contents: invocation order within a primitive; primitive order. */
        float got[128];
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, buf[k]);
        glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER, 0, sizeof got, got);
        int bad = 0, v = 0;
        for (int prim = 0; prim < 2; prim++)
            for (int i = 0; i < n[k]; i++, v++) {
                float expect = v < wrote ? (float)(prim * 100 + k * 10 + i) : -7;
                bad += got[v * width[k]] != expect;
                if (width[k] == 2)
                    bad += got[v * 2 + 1] != (v < wrote ? -1.0f : -7.0f);
            }
        for (int j = v * width[k]; j < 128; j++)
            bad += got[j] != -7;
        snprintf(name, sizeof name, "streams.buffer.%d", k);
        check(name, bad == 0, "wrong=%d first=%.1f,%.1f,%.1f", bad, got[0], got[1], got[2]);
    }
    GLuint of_any = 0;
    glGetQueryObjectuiv(any, GL_QUERY_RESULT, &of_any);
    check("streams.overflow_any", of_any == 1, "any=%u", of_any);
    check("streams.errors", glGetError() == GL_NO_ERROR, "after queries");

    /* Rasterization comes only from stream zero: draw without discard. */
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glUniform4i(glGetUniformLocation(p, "n"), 0, 3, 3, 3);
    glDrawArrays(GL_POINTS, 0, 1);
    readback();
    check("streams.raster_stream0_only", covered() == 0, "covered=%d", covered());

    /* DrawTransformFeedbackStream replays the count of stream 1. */
    GLuint xfb;
    glGenTransformFeedbacks(1, &xfb);
    glBindTransformFeedback(GL_TRANSFORM_FEEDBACK, xfb);
    for (int i = 0; i < 4; i++)
        glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, i, buf[i], 0, cap[i] * width[i] * 4);
    glUniform4i(glGetUniformLocation(p, "n"), 1, 5, 0, 0);
    glEnable(GL_RASTERIZER_DISCARD);
    glBeginTransformFeedback(GL_POINTS);
    glDrawArrays(GL_POINTS, 0, 1);
    glEndTransformFeedback();
    glDisable(GL_RASTERIZER_DISCARD);
    glBindTransformFeedback(GL_TRANSFORM_FEEDBACK, 0);
    GLuint replay = 0, pg;
    glGenQueries(1, &pg);
    glUniform4i(glGetUniformLocation(p, "n"), 1, 0, 0, 0);
    glBeginQuery(GL_PRIMITIVES_GENERATED, pg);
    glEnable(GL_RASTERIZER_DISCARD);
    glDrawTransformFeedbackStream(GL_POINTS, xfb, 1);
    glDisable(GL_RASTERIZER_DISCARD);
    glEndQuery(GL_PRIMITIVES_GENERATED);
    glGetQueryObjectuiv(pg, GL_QUERY_RESULT, &replay);
    check("streams.draw_feedback_stream", replay == 5, "stream-0 primitives from 5 replayed points=%u err=0x%x", replay, glGetError());
}



/* ---- small extensions: blackhole, meminfo, sRGB R8/RG8, samples identical */
static void test_smallext(void)
{
    static const char *vs =
        "#version 450\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    static const char *fs_red = "#version 450\nout vec4 c;\nvoid main() { c = vec4(1, 0, 0, 1); }\n";
    GLuint red = program(vs, NULL, NULL, NULL, fs_red);
    GLuint vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    /* INTEL_blackhole_render */
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(0x83FC /* GL_BLACKHOLE_RENDER_INTEL */);
    int on = glIsEnabled(0x83FC);
    glUseProgram(red);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glClearColor(0, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    readback();
    int during = covered();
    glDisable(0x83FC);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    check("smallext.blackhole", on && during == 0 && covered() == W * H && pix[0] == 1.0f,
          "enabled=%d covered_while_on=%d covered_after=%d r=%.2f", on, during, covered(), pix[0]);
    /* ATI_meminfo / NVX_gpu_memory_info */
    GLint nvx = 0, ati[4] = {0};
    glGetIntegerv(0x9048 /* GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX */, &nvx);
    glGetIntegerv(0x87FC /* TEXTURE_FREE_MEMORY_ATI */, ati);
    /* Values vary between runs; print only whether they are sane. */
    check("smallext.meminfo", nvx > 0 && ati[0] > 0 && glGetError() == 0, "nvx_total_positive=%d ati_free_positive=%d", nvx > 0, ati[0] > 0);
    /* EXT_texture_sRGB_R8 / RG8: 0x80 decodes to 0.2158605 */
    static const char *fs_tex =
        "#version 450\nuniform sampler2D a, b; out vec4 c;\n"
        "void main() { c = vec4(texture(a, vec2(0.5)).r, texture(b, vec2(0.5)).rg, 1); }\n";
    GLuint pt = program(vs, NULL, NULL, NULL, fs_tex);
    GLuint t[2];
    glGenTextures(2, t);
    const unsigned char px[2] = {0x80, 0xff};
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t[0]);
    glTexStorage2D(GL_TEXTURE_2D, 1, 0x8FBD /* GL_SR8_EXT */, 1, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RED, GL_UNSIGNED_BYTE, px);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, t[1]);
    glTexStorage2D(GL_TEXTURE_2D, 1, 0x8FBE /* GL_SRG8_EXT */, 1, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RG, GL_UNSIGNED_BYTE, px);
    glActiveTexture(GL_TEXTURE0);
    GLenum terr = glGetError();
    if (pt) {
        glUseProgram(pt);
        glUniform1i(glGetUniformLocation(pt, "a"), 0);
        glUniform1i(glGetUniformLocation(pt, "b"), 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        readback();
        float *c = &pix[(H / 2 * W + W / 2) * 4];
        check("smallext.srgb_r8_rg8", terr == 0 && fabsf(c[0] - 0.21586f) < 0.004f &&
              fabsf(c[1] - 0.21586f) < 0.004f && fabsf(c[2] - 1.0f) < 0.004f,
              "err=0x%x got=%.4f,%.4f,%.4f want 0.2159,0.2159,1", terr, c[0], c[1], c[2]);
    }
    /* EXT_shader_samples_identical compiles and returns a bool */
    static const char *fs_si =
        "#version 450\n#extension GL_EXT_shader_samples_identical : require\n"
        "uniform sampler2DMS m; out vec4 c;\n"
        "void main() { c = vec4(textureSamplesIdenticalEXT(m, ivec2(0)) ? 0.5 : 1.0); }\n";
    GLuint psi = program(vs, NULL, NULL, NULL, fs_si);
    check("smallext.samples_identical_compiles", psi != 0, "program=%u", psi);
    glDeleteTextures(2, t);
    glDeleteVertexArrays(1, &vao);
}


/* ---- 32-bit float linear filtering (required by desktop GL for RGBA32F) and
 * BPTC sampling. A 2x1 RGBA32F texture {0, 1} sampled at the texel centre
 * midpoint with LINEAR must give 0.5; nearest gives 0 or 1. */
static void test_floatfilter(void)
{
    static const char *vs =
        "#version 450\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    static const char *fs =
        "#version 450\nuniform sampler2D t; uniform vec2 uv; out vec4 c;\n"
        "void main() { c = texture(t, uv); }\n";
    GLuint pr = program(vs, NULL, NULL, NULL, fs);
    GLuint vao, tex;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    const GLenum fmts[3] = {GL_RGBA32F, GL_R32F, GL_RGBA16F};
    const char *names[3] = {"rgba32f", "r32f", "rgba16f"};
    for (int f = 0; f < 3; f++) {
        glDeleteTextures(1, &tex);
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        const float texels[8] = {0, 0.25f, 0, 1, 1, 0.75f, 1, 1};
        glTexStorage2D(GL_TEXTURE_2D, 1, fmts[f], 2, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 1, GL_RGBA, GL_FLOAT, texels);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glUseProgram(pr);
        glUniform1i(glGetUniformLocation(pr, "t"), 0);
        float got[3];
        const float at[3] = {0.5f, 0.375f, 0.25f}; /* want 0.5, 0.25, 0 */
        for (int i = 0; i < 3; i++) {
            glUniform2f(glGetUniformLocation(pr, "uv"), at[i], 0.5f);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            readback();
            got[i] = pix[(H / 2 * W + W / 2) * 4];
        }
        char name[64];
        snprintf(name, sizeof name, "floatfilter.%s_linear", names[f]);
        check(name, fabsf(got[0] - 0.5f) < 0.01f && fabsf(got[1] - 0.25f) < 0.01f &&
              fabsf(got[2]) < 0.01f, "at u=0.5,0.375,0.25 got %.3f,%.3f,%.3f want 0.5,0.25,0",
              got[0], got[1], got[2]);
    }
    /* BC7 mode 6 block: RGB endpoints 64 and alpha 127 (7 bit), p-bits 1,
     * all indices 0, so every texel is (129,129,129,255)/255. */
    static const unsigned char bc7[16] = {0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0xff, 0xff,
                                          0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    glDeleteTextures(1, &tex);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x8E8C /* COMPRESSED_RGBA_BPTC_UNORM */, 4, 4, 0, 16, bc7);
    GLenum err = glGetError();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glUniform2f(glGetUniformLocation(pr, "uv"), 0.5f, 0.5f);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    float *c = &pix[(H / 2 * W + W / 2) * 4];
    check("floatfilter.bptc_decode", err == 0 && c[3] > 0.99f && fabsf(c[0] - 0.5059f) < 0.004f &&
          fabsf(c[1] - 0.5059f) < 0.004f && fabsf(c[2] - 0.5059f) < 0.004f,
          "err=0x%x rgba=%.4f,%.4f,%.4f,%.4f want 0.5059,0.5059,0.5059,1", err, c[0], c[1], c[2], c[3]);
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(1, &vao);
}


/* ---- EXT_depth_bounds_test: the test reads the stored depth (0.75 after a
 * z=0.5 draw), not the incoming fragment's depth. */
static void test_depthbounds(void)
{
    static const char *vs =
        "#version 450\nuniform float z;\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], z, 1); }\n";
    static const char *fs = "#version 450\nuniform vec4 col; out vec4 c;\nvoid main() { c = col; }\n";
    GLuint pr = program(vs, NULL, NULL, NULL, fs);
    GLuint vao, rb;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
    glUseProgram(pr);
    GLint z = glGetUniformLocation(pr, "z"), col = glGetUniformLocation(pr, "col");
    glClearColor(0, 0, 0, 0);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glUniform1f(z, 0.5f);
    glUniform4f(col, 0, 0, 1, 1);
    glDrawArrays(GL_TRIANGLES, 0, 3);           /* stored depth 0.75 */
    glEnable(0x8890 /* GL_DEPTH_BOUNDS_TEST_EXT */);
    void (*bounds)(double, double) = (void (*)(double, double))eglGetProcAddress("glDepthBoundsEXT");
    float r[2] = {-1, -1};
    if (bounds) {
        glUniform1f(z, -0.5f);                  /* fragment depth 0.25 */
        glUniform4f(col, 1, 0, 0, 1);
        bounds(0.0, 0.5);                       /* stored 0.75 is outside */
        glDrawArrays(GL_TRIANGLES, 0, 3);
        readback();
        r[0] = pix[(H / 2 * W + W / 2) * 4];
        glUniform4f(col, 0, 1, 0, 1);
        bounds(0.7, 0.8);                       /* now inside */
        glDrawArrays(GL_TRIANGLES, 0, 3);
        readback();
        r[1] = pix[(H / 2 * W + W / 2) * 4 + 1];
    }
    glDisable(0x8890);
    glDisable(GL_DEPTH_TEST);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
    glDeleteRenderbuffers(1, &rb);
    check("depthbounds.stored_depth", bounds && glGetError() == 0 && r[0] < 0.5f && r[1] > 0.5f,
          "proc=%d red_outside=%.2f green_inside=%.2f want 0,1", bounds != NULL, r[0], r[1]);
    glDeleteVertexArrays(1, &vao);
}


/* ---- ARM_shader_framebuffer_fetch_depth_stencil: the FS reads the stored
 * depth and stencil of its own pixel (V3D reads them from the TLB, as v3dv does
 * for depth/stencil input attachments). */
static void test_fbfetchzs(void)
{
    static const char *vs =
        "#version 450\nuniform float z;\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], z, 1); }\n";
    static const char *fs_plain = "#version 450\nout vec4 c;\nvoid main() { c = vec4(0); }\n";
    static const char *fs_fetch =
        "#version 450\n#extension GL_ARM_shader_framebuffer_fetch_depth_stencil : require\n"
        "out vec4 c;\n"
        "void main() { c = vec4(gl_LastFragDepthARM, float(gl_LastFragStencilARM) / 255.0, 0, 1); }\n";
    const char *ext;
    GLint n = 0, have = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) {
        ext = (const char *)glGetStringi(GL_EXTENSIONS, i);
        have |= ext && !strcmp(ext, "GL_ARM_shader_framebuffer_fetch_depth_stencil");
    }
    if (!have) {
        check("fbfetchzs.values", 0, "extension not exposed");
        return;
    }
    GLuint plain = program(vs, NULL, NULL, NULL, fs_plain);
    GLuint fetch = program(vs, NULL, NULL, NULL, fs_fetch);
    GLuint vao, rb;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
    glClearColor(0, 0, 0, 0);
    glClearDepth(1.0);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 0x5a, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glUseProgram(plain);
    glUniform1f(glGetUniformLocation(plain, "z"), 0.5f);   /* stored depth 0.75 */
    glDrawArrays(GL_TRIANGLES, 0, 3);
    /* Read them back without changing them. */
    glDepthMask(GL_FALSE);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glUseProgram(fetch);
    glUniform1f(glGetUniformLocation(fetch, "z"), -0.5f);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    const float *c = &pix[(H / 2 * W + W / 2) * 4];
    glDepthMask(GL_TRUE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
    glDeleteRenderbuffers(1, &rb);
    glDeleteVertexArrays(1, &vao);
    check("fbfetchzs.values",
          plain && fetch && glGetError() == 0 && fabsf(c[0] - 0.75f) < 1e-3f &&
              fabsf(c[1] * 255.0f - 90.0f) < 0.5f && c[3] > 0.5f,
          "depth=%.4f want 0.75, stencil=%.1f want 90", c[0], c[1] * 255.0f);
}


/* ---- ARB_shader_stencil_export: the FS's gl_FragStencilRefARB is the stencil
 * reference for both the stencil test and REPLACE (V3D writes it to the TLB with
 * the stencil specifier, after Z), clamped to [0, 255] as glStencilFunc's ref is. */
static int stencil_count(GLuint pr, GLenum func, GLint ref, int value)
{
    glClear(GL_COLOR_BUFFER_BIT);
    glStencilFunc(func, ref, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glUseProgram(pr);
    glUniform1i(glGetUniformLocation(pr, "v"), value);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    int n = 0;
    for (int i = 0; i < W * H; i++)
        n += pix[i * 4 + 1] > 0.5f;
    return n;
}

static void test_stencilexport(void)
{
    static const char *vs =
        "#version 450\nconst vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    static const char *fs =
        "#version 450\n#extension GL_ARB_shader_stencil_export : require\n"
        "uniform int v; out vec4 c;\n"
        "void main() { gl_FragStencilRefARB = v; c = vec4(0, 1, 0, 1); }\n";
    static const char *fs_plain =
        "#version 450\nout vec4 c;\nvoid main() { c = vec4(0, 1, 0, 1); }\n";
    const char *ext;
    GLint n = 0, have = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) {
        ext = (const char *)glGetStringi(GL_EXTENSIONS, i);
        have |= ext && !strcmp(ext, "GL_ARB_shader_stencil_export");
    }
    if (!have) {
        check("stencilexport.values", 0, "extension not exposed");
        return;
    }
    GLuint pr = program(vs, NULL, NULL, NULL, fs), plain = program(vs, NULL, NULL, NULL, fs_plain);
    GLuint vao, rb;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
    glClearColor(0, 0, 0, 0);
    glClearStencil(0x37);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_STENCIL_TEST);
    /* The test compares the exported value, not the API ref (stored 0x37). */
    const int pass = stencil_count(pr, GL_EQUAL, 0x11, 0x37);
    const int fail = stencil_count(pr, GL_EQUAL, 0x37, 0x11);
    /* REPLACE stores the exported value; above 255 it is clamped. */
    unsigned char s[3] = {0xee, 0xee, 0xee};
    const int vals[2] = {0x5a, 300};
    for (int k = 0; k < 2; k++) {
        glStencilFunc(GL_ALWAYS, 0x11, 0xff);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        glUseProgram(pr);
        glUniform1i(glGetUniformLocation(pr, "v"), vals[k]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glReadPixels(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &s[k]);
    }
    /* A shader without the export still uses the API ref. */
    glClear(GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_ALWAYS, 0x21, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glUseProgram(plain);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glReadPixels(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &s[2]);
    const GLenum err = glGetError();
    glDisable(GL_STENCIL_TEST);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
    glDeleteRenderbuffers(1, &rb);
    glDeleteVertexArrays(1, &vao);
    check("stencilexport.test", pr && pass == W * H && fail == 0 && err == 0,
          "equal-to-export=%d (want %d) equal-to-ref=%d (want 0) err=0x%x", pass, W * H, fail, err);
    check("stencilexport.replace", pr && plain && s[0] == 0x5a && s[1] == 255 && s[2] == 0x21,
          "stored=%u,%u,%u want 90,255,33", s[0], s[1], s[2]);
}


/* ---- ARB_shader_stencil_export, every compare function and op (0070: V3D tests the
 * exported reference in the shader; zpass/zfail ops and write masks stay on the hardware).
 * A CPU model of the GL rules gives the expected stencil and colour of each case. Also two
 * faces with different functions and 64 overlapping fragments of one draw (per-pixel order).
 */
static int sx_op(GLenum op, int s, int ref)
{
    switch (op) {
    case GL_ZERO: return 0;
    case GL_REPLACE: return ref;
    case GL_INCR: return s < 255 ? s + 1 : 255;
    case GL_DECR: return s > 0 ? s - 1 : 0;
    case GL_INVERT: return ~s & 0xff;
    case GL_INCR_WRAP: return (s + 1) & 0xff;
    case GL_DECR_WRAP: return (s - 1) & 0xff;
    default: return s;
    }
}
static int sx_cmp(GLenum f, int r, int s)
{
    switch (f) {
    case GL_NEVER: return 0;
    case GL_LESS: return r < s;
    case GL_EQUAL: return r == s;
    case GL_LEQUAL: return r <= s;
    case GL_GREATER: return r > s;
    case GL_NOTEQUAL: return r != s;
    case GL_GEQUAL: return r >= s;
    default: return 1;
    }
}
static void test_stencilexport_ops(void)
{
    static const char *vs =
        "#version 450\nconst vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "uniform int cw; flat out int tri;\n"
        "void main() { vec2 q = p[gl_VertexID % 3]; if (cw != 0) q.x = -q.x;\n"
        "  tri = gl_VertexID / 3; gl_Position = vec4(q, 0.5, 1); }\n";
    static const char *fs =
        "#version 450\n#extension GL_ARB_shader_stencil_export : require\n"
        "uniform int v; uniform int prim; flat in int tri; out vec4 c;\n"
        "void main() { gl_FragStencilRefARB = prim == 1 ? gl_PrimitiveID : prim == 2 ? tri : v;\n"
        "  c = vec4(0, 1, 0, 1); }\n";
    static const char *fs_plain =
        "#version 450\nout vec4 c;\nvoid main() { c = vec4(0, 1, 0, 1); }\n";
    GLint n = 0, have = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) {
        const char *e = (const char *)glGetStringi(GL_EXTENSIONS, i);
        have |= e && !strcmp(e, "GL_ARB_shader_stencil_export");
    }
    if (!have) {
        check("stencilexport.ops", 0, "extension not exposed");
        return;
    }
    static const GLenum funcs[8] = {GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL,
                                    GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
    static const GLenum ops[8] = {GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR,
                                  GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP};
    static const int stored[3] = {0x10, 0x37, 0x80};
    static const int refs[5] = {0x10, 0x37, 0x80, 300, -5};
    static const int vmask[2] = {0xff, 0x0f}, wmask[2] = {0xff, 0x0f};
    GLuint pr = program(vs, NULL, NULL, NULL, fs), plain = program(vs, NULL, NULL, NULL, fs_plain);
    GLuint vao, rb;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
    glUseProgram(pr);
    glUniform1i(glGetUniformLocation(pr, "prim"), 0);
    glUniform1i(glGetUniformLocation(pr, "cw"), 0);
    glEnable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    int cases = 0, bad = 0, first = -1, gap = 0, gap_api = 0;
    char why[160] = "";
    for (int depth_fail = 0; depth_fail < 2; depth_fail++)
    for (int fi = 0; fi < 8; fi++)
    for (int si = 0; si < 3; si++)
    for (int ri = 0; ri < 5; ri++)
    for (int mi = 0; mi < 2; mi++) {
        const GLenum f = funcs[fi], op = ops[(fi + si + ri + mi) % 8];
        const int vm = vmask[mi], wm = wmask[(si + ri) & 1];
        glClearColor(0, 0, 0, 0);
        glClearStencil(stored[si]);
        glClearDepth(depth_fail ? 0.0 : 1.0); /* LESS against 0: every fragment fails depth */
        glDepthFunc(GL_LESS);
        glStencilMask(0xff); /* glClear honours the write mask */
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glStencilFunc(f, 0x5a /* API ref: unused */, vm);
        glStencilMask(wm);
        glStencilOp(GL_KEEP, depth_fail ? op : GL_KEEP, depth_fail ? GL_KEEP : op);
        glUniform1i(glGetUniformLocation(pr, "v"), refs[ri]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        unsigned char st = 0xee, px[4] = {0};
        glReadPixels(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &st);
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        const int r = refs[ri] < 0 ? 0 : refs[ri] > 255 ? 255 : refs[ri], S = stored[si];
        const int pass = sx_cmp(f, r & vm, S & vm);
        int want = S, want_green = 0;
        if (pass) {
            want = (S & ~wm) | (sx_op(op, S, r) & wm);
            want_green = !depth_fail;
        }
        cases++;
        if (pass && depth_fail && op == GL_REPLACE) {
            /* Known V3D gap: a depth-failing fragment's zfail REPLACE runs on the hardware
             * with the API reference (0x5a here), not the exported one. */
            gap++;
            gap_api += st == ((S & ~wm) | (0x5a & wm));
            continue;
        }
        if (st != want || (px[1] > 128) != want_green) {
            if (!bad++)
                snprintf(why, sizeof why, "func 0x%x op 0x%x stored 0x%x ref %d vm 0x%x wm 0x%x %s: "
                         "stencil 0x%x want 0x%x green %d want %d", f, op, S, refs[ri], vm, wm,
                         depth_fail ? "zfail" : "zpass", st, want, px[1] > 128, want_green);
            (void)first;
        }
    }
    glStencilMask(0xff);
    glDisable(GL_DEPTH_TEST);
    /* Two faces: front ALWAYS (hardware), back LESS (shader); stored 0x37, exported 0x10. */
    int face_ok = 1;
    unsigned char face_st[2] = {0, 0}, face_hw = 0;
    {
        /* Hardware only (no export): back LESS against the API ref proves the mirrored
         * triangle is back-facing. ref 0x10 < stored 0x37 -> INCR -> 0x38. */
        glClearStencil(0x37);
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glStencilFuncSeparate(GL_FRONT, GL_NEVER, 0x10, 0xff);
        glStencilFuncSeparate(GL_BACK, GL_LESS, 0x10, 0xff);
        glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
        glUseProgram(plain);
        glUniform1i(glGetUniformLocation(plain, "cw"), 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glReadPixels(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &face_hw);
        glUseProgram(pr);
    }
    for (int cw = 0; cw < 2; cw++) {
        glClearStencil(0x37);
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glStencilFuncSeparate(GL_FRONT, GL_ALWAYS, 0, 0xff);
        glStencilFuncSeparate(GL_BACK, cw ? GL_GREATER : GL_LESS, 0, 0xff);
        glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
        glUniform1i(glGetUniformLocation(pr, "v"), 0x10);
        glUniform1i(glGetUniformLocation(pr, "cw"), 1); /* mirrored: back-facing */
        glDrawArrays(GL_TRIANGLES, 0, 3);
        unsigned char st = 0xee;
        glReadPixels(W / 2, H / 2, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &st);
        /* LESS: 0x10 < 0x37 passes -> 0x38; GREATER fails -> 0x37 */
        face_ok &= st == (cw ? 0x37 : 0x38);
        face_st[cw] = st;
    }
    glUniform1i(glGetUniformLocation(pr, "cw"), 0);
    /* Order: 64 overlapping triangles in one draw, triangle i exports i, EQUAL, INCR. */
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_EQUAL, 0, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
    static unsigned char all[W * H];
    int ordered = 0, ordered_flat = 0, centre[2] = {0, 0};
    for (int k = 0; k < 2; k++) {
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glUniform1i(glGetUniformLocation(pr, "prim"), k ? 2 : 1);
        glDrawArrays(GL_TRIANGLES, 0, 3 * 64);
        glReadPixels(0, 0, W, H, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, all);
        for (int i = 0; i < W * H; i++)
            *(k ? &ordered_flat : &ordered) += all[i] == 64;
        centre[k] = all[(H / 2) * W + W / 2];
    }
    glUniform1i(glGetUniformLocation(pr, "prim"), 0);
    /* 4x MSAA: the test runs per sample (sample mask). Stored 0x37; EQUAL with export 0x37
     * draws, export 0x11 does not; the colour is resolved and read at the centre. */
    GLint fb0 = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fb0);
    GLuint mfb, mrb[2], rfb, rtex;
    glGenFramebuffers(1, &mfb);
    glBindFramebuffer(GL_FRAMEBUFFER, mfb);
    glGenRenderbuffers(2, mrb);
    glBindRenderbuffer(GL_RENDERBUFFER, mrb[0]);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, mrb[0]);
    glBindRenderbuffer(GL_RENDERBUFFER, mrb[1]);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, mrb[1]);
    glGenTextures(1, &rtex);
    glBindTexture(GL_TEXTURE_2D, rtex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
    glGenFramebuffers(1, &rfb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, rfb);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rtex, 0);
    int msaa_green[2] = {-1, -1};
    const int msaa_ref[2] = {0x37, 0x11};
    for (int k = 0; k < 2; k++) {
        glBindFramebuffer(GL_FRAMEBUFFER, mfb);
        glClearColor(0, 0, 0, 0);
        glClearStencil(0x37);
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glStencilFunc(GL_EQUAL, 0x5a, 0xff);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        glUniform1i(glGetUniformLocation(pr, "v"), msaa_ref[k]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, mfb);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, rfb);
        glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, rfb);
        unsigned char px[4] = {0};
        glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        msaa_green[k] = px[1];
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fb0);
    glDeleteFramebuffers(1, &mfb);
    glDeleteFramebuffers(1, &rfb);
    glDeleteRenderbuffers(2, mrb);
    glDeleteTextures(1, &rtex);
    const GLenum err = glGetError();
    glDisable(GL_STENCIL_TEST);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
    glDeleteRenderbuffers(1, &rb);
    glDeleteVertexArrays(1, &vao);
    check("stencilexport.msaa", pr && msaa_green[0] == 255 && msaa_green[1] == 0,
          "4x MSAA EQUAL: export=stored green %d (want 255), export!=stored green %d (want 0)",
          msaa_green[0], msaa_green[1]);
    check("stencilexport.ops", pr && bad == 0 && err == 0,
          "%d/%d cases right (zfail REPLACE counted apart)%s%s err=0x%x", cases - gap - bad, cases - gap,
          bad ? "; first wrong: " : "", why, err);
    check("stencilexport.zfail_replace", pr && gap_api == 0,
          "KNOWN GAP: %d/%d depth-failing zfail REPLACE cases store the API reference, not the exported one",
          gap_api, gap);
    check("stencilexport.faces", pr && face_ok && face_hw == 0x38,
          "front ALWAYS + back LESS/GREATER on a back face: 0x%x,0x%x want 0x38,0x37; hardware-only back LESS 0x%x want 0x38",
          face_st[0], face_st[1], face_hw);
    check("stencilexport.order", pr && ordered_flat == W * H,
          "64 overlapping fragments, EQUAL + INCR, triangle number from a flat varying: %d/%d pixels reached 64 (centre %d); "
          "from gl_PrimitiveID: %d/%d (centre %d)", ordered_flat, W * H, centre[1], ordered, W * H, centre[0]);
}

/* ---- AMD_depth_clamp_separate: with only one plane clamped, the other still
 * clips (V3D: Z clipping off, Z clamped, the clipping plane as an extra clip
 * distance). Draws at NDC z = +-1.5 and counts covered pixels and their depth. */
#ifndef GL_DEPTH_CLAMP_NEAR_AMD
#define GL_DEPTH_CLAMP_NEAR_AMD 0x901E
#define GL_DEPTH_CLAMP_FAR_AMD 0x901F
#endif
static int dcs_draw(GLuint pr, float z, float *depth)
{
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glUniform1f(glGetUniformLocation(pr, "z"), z);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    int n = 0;
    for (int i = 0; i < W * H; i++)
        n += pix[i * 4 + 1] > 0.5f;
    glReadPixels(W / 2, H / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, depth);
    return n;
}

static void test_depthclampsep(void)
{
    static const char *vs =
        "#version 450\nuniform float z;\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID] * 2.0, z * 2.0, 2.0); }\n";
    static const char *fs = "#version 450\nout vec4 c;\nvoid main() { c = vec4(0, 1, 0, 1); }\n";
    const char *ext;
    GLint n = 0, have = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) {
        ext = (const char *)glGetStringi(GL_EXTENSIONS, i);
        have |= ext && !strcmp(ext, "GL_AMD_depth_clamp_separate");
    }
    if (!have) {
        check("depthclampsep.near", 0, "extension not exposed");
        return;
    }
    GLuint pr = program(vs, NULL, NULL, NULL, fs), vao, rb;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
    glClearColor(0, 0, 0, 0);
    glClearDepth(0.5);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glUseProgram(pr);
    float d[4] = {-1, -1, -1, -1};
    int c[4];
    /* Near clamped, far clips. */
    glEnable(GL_DEPTH_CLAMP_NEAR_AMD);
    c[0] = dcs_draw(pr, -1.5f, &d[0]);   /* clamped: all pixels, depth 0 */
    c[1] = dcs_draw(pr, 1.5f, &d[1]);    /* clipped: none */
    glDisable(GL_DEPTH_CLAMP_NEAR_AMD);
    /* Far clamped, near clips. */
    glEnable(GL_DEPTH_CLAMP_FAR_AMD);
    c[2] = dcs_draw(pr, 1.5f, &d[2]);    /* clamped: all pixels, depth 1 */
    c[3] = dcs_draw(pr, -1.5f, &d[3]);   /* clipped: none */
    glDisable(GL_DEPTH_CLAMP_FAR_AMD);
    const GLenum err = glGetError();
    glDisable(GL_DEPTH_TEST);
    glClearDepth(1.0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
    glDeleteRenderbuffers(1, &rb);
    glDeleteVertexArrays(1, &vao);
    check("depthclampsep.near", pr && err == 0 && c[0] == W * H && d[0] < 1e-3f && c[1] == 0,
          "near-clamped: in front %d px depth %.4f (want %d, 0), behind far %d px (want 0) err=0x%x",
          c[0], d[0], W * H, c[1], err);
    check("depthclampsep.far", pr && err == 0 && c[2] == W * H && d[2] > 1 - 1e-3f && c[3] == 0,
          "far-clamped: behind %d px depth %.4f (want %d, 1), in front of near %d px (want 0)",
          c[2], d[2], W * H, c[3]);
}


/* ---- ARB_compute_variable_group_size: sizes above one hardware group (256)
 * must still behave as one workgroup: shared memory and barrier() span all
 * invocations. Each invocation writes its index; invocation 0 then writes the
 * group-wide sum of indices read back through shared memory. */
static void test_varsize(void)
{
    static const char *cs =
        "#version 450\n#extension GL_ARB_compute_variable_group_size : require\n"
        "layout(local_size_variable) in;\n"
        "layout(std430, binding=0) buffer B { uint idx[1024]; uint sum; uint size; };\n"
        "shared uint sh[1024];\n"
        "void main() {\n"
        "  uint i = gl_LocalInvocationIndex;\n"
        "  idx[i] = gl_LocalInvocationID.x + 1000u * gl_LocalInvocationID.y;\n"
        "  sh[i] = i;\n"
        "  barrier();\n"
        "  if (i == 0u) { uint t = 0u; for (uint k = 0u; k < gl_LocalGroupSizeARB.x * gl_LocalGroupSizeARB.y; k++) t += sh[k];\n"
        "                 sum = t; size = gl_LocalGroupSizeARB.x * 100u + gl_LocalGroupSizeARB.y; }\n"
        "}\n";
    GLuint sh = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(sh, 1, &cs, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    GLuint p = glCreateProgram();
    glAttachShader(p, sh);
    glLinkProgram(p);
    GLint linked = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
    GLint maxinv = 0;
    glGetIntegerv(0x9344 /* MAX_COMPUTE_VARIABLE_GROUP_INVOCATIONS_ARB */, &maxinv);
    void (*dispatch)(GLuint, GLuint, GLuint, GLuint, GLuint, GLuint) =
        (void (*)(GLuint, GLuint, GLuint, GLuint, GLuint, GLuint))eglGetProcAddress("glDispatchComputeGroupSizeARB");
    static const unsigned sizes[3][2] = {{8, 8}, {32, 16}, {32, 32}};
    for (int c = 0; c < 3; c++) {
        GLuint buf;
        glGenBuffers(1, &buf);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
        static unsigned init[1026];
        memset(init, 0xff, sizeof init);
        glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof init, init, GL_DYNAMIC_READ);
        unsigned x = sizes[c][0], y = sizes[c][1], n = x * y;
        if (ok && linked && dispatch) {
            glUseProgram(p);
            dispatch(1, 1, 1, x, y, 1);
            glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
        }
        unsigned out[1026] = {0};
        glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof out, out);
        unsigned bad = 0;
        for (unsigned i = 0; i < n; i++)
            bad += out[i] != (i % x) + 1000u * (i / x);
        char name[64];
        snprintf(name, sizeof name, "varsize.%ux%u", x, y);
        check(name, ok && linked && dispatch && glGetError() == 0 && maxinv >= 1024 && !bad &&
              out[1024] == n * (n - 1) / 2 && out[1025] == x * 100 + y,
              "compiled=%d linked=%d maxinv=%d wrong_ids=%u sum=%u want %u size=%u", ok, linked, maxinv,
              bad, out[1024], n * (n - 1) / 2, out[1025]);
        glDeleteBuffers(1, &buf);
    }
    glDeleteProgram(p);
    glDeleteShader(sh);
}


/* ---- AMD/ARB_seamless_cubemap_per_texture: a 2x2-per-face cube, +X red and
 * +Z blue, sampled with LINEAR just inside the +X edge that meets +Z. Without
 * seamless filtering the result is pure red (clamp to edge); with the
 * texture's own seamless flag the neighbour face is blended in. */
static void test_seamless(void)
{
    static const char *vs =
        "#version 450\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    static const char *fs =
        "#version 450\nuniform samplerCube t; out vec4 c;\n"
        "void main() { c = texture(t, vec3(1.0, 0.0, 0.999)); }\n";
    GLuint pr = program(vs, NULL, NULL, NULL, fs);
    GLuint vao, tex;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex);
    glTexStorage2D(GL_TEXTURE_CUBE_MAP, 1, GL_RGBA8, 2, 2);
    for (int f = 0; f < 6; f++) {
        unsigned char px[16];
        for (int i = 0; i < 4; i++) {
            px[i * 4 + 0] = f == 0 ? 255 : 0;
            px[i * 4 + 1] = (f != 0 && f != 4) ? 255 : 0;
            px[i * 4 + 2] = f == 4 ? 255 : 0;
            px[i * 4 + 3] = 255;
        }
        glTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, 0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glUseProgram(pr);
    glDisable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    float rb[2][3];
    for (int seam = 0; seam < 2; seam++) {
        glTexParameteri(GL_TEXTURE_CUBE_MAP, 0x884F /* TEXTURE_CUBE_MAP_SEAMLESS (per texture) */, seam);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        readback();
        float *c = &pix[(H / 2 * W + W / 2) * 4];
        rb[seam][0] = c[0]; rb[seam][1] = c[1]; rb[seam][2] = c[2];
    }
    GLenum err = glGetError();
    check("seamless.per_texture", err == 0 && rb[0][0] > 0.99f && rb[0][2] < 0.01f &&
          rb[1][0] > 0.3f && rb[1][0] < 0.7f && rb[1][2] > 0.3f && rb[1][2] < 0.7f,
          "err=0x%x off=%.2f,%.2f,%.2f on=%.2f,%.2f,%.2f want off red, on red+blue", err,
          rb[0][0], rb[0][1], rb[0][2], rb[1][0], rb[1][1], rb[1][2]);
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(1, &vao);
}


/* ---- ARB_pipeline_statistics_query: exact counts for a known draw. */
static GLuint64 pstat(GLenum target, void (*work)(void *), void *arg)
{
    GLuint q;
    glGenQueries(1, &q);
    glBeginQuery(target, q);
    work(arg);
    glEndQuery(target);
    GLuint64 v = ~0ull;
    glGetQueryObjectui64v(q, GL_QUERY_RESULT, &v);
    glDeleteQueries(1, &q);
    return v;
}
static void pstat_tri(void *a) { (void)a; glDrawArrays(GL_TRIANGLES, 0, 3); }
static void pstat_strip(void *a) { (void)a; glDrawElements(GL_TRIANGLE_STRIP, 9, GL_UNSIGNED_SHORT, 0); }
static void pstat_clear(void *a) { (void)a; glClear(GL_COLOR_BUFFER_BIT); }
static void pstat_cs(void *a) { glUseProgram(*(GLuint *)a); glDispatchCompute(4, 2, 1); }
static void test_pstats(void)
{
    static const char *vs =
        "#version 450\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID % 3], 0, 1); }\n";
    static const char *fs = "#version 450\nout vec4 c; void main() { c = vec4(1); }\n";
    static const char *cs = "#version 450\nlayout(local_size_x=8, local_size_y=4) in; void main() {}\n";
    GLuint pr = program(vs, NULL, NULL, NULL, fs);
    GLuint sh = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(sh, 1, &cs, NULL);
    glCompileShader(sh);
    GLuint cp = glCreateProgram();
    glAttachShader(cp, sh);
    glLinkProgram(cp);
    GLuint vao, ib;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    /* Strip 0..3, restart, strip 4..7: 2 + 2 triangles from 8 vertices. */
    static const GLushort idx[9] = {0, 1, 2, 3, 0xffff, 4, 5, 6, 7};
    glGenBuffers(1, &ib);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
    glEnable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
    glUseProgram(pr);
    GLuint64 verts = pstat(0x82EE /* VERTICES_SUBMITTED */, pstat_tri, NULL);
    GLuint64 prims = pstat(0x82EF /* PRIMITIVES_SUBMITTED */, pstat_tri, NULL);
    GLuint64 vsinv = pstat(0x82F0 /* VERTEX_SHADER_INVOCATIONS */, pstat_tri, NULL);
    GLuint64 fsinv = pstat(0x82F4 /* FRAGMENT_SHADER_INVOCATIONS */, pstat_tri, NULL);
    GLuint64 clip = pstat(0x82F6 /* CLIPPING_INPUT_PRIMITIVES */, pstat_tri, NULL);
    GLuint64 sverts = pstat(0x82EE, pstat_strip, NULL);
    GLuint64 sprims = pstat(0x82EF, pstat_strip, NULL);
    GLuint64 cleared = pstat(0x82F4, pstat_clear, NULL);
    GLuint64 csinv = pstat(0x82F5 /* COMPUTE_SHADER_INVOCATIONS */, pstat_cs, &cp);
    glDisable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
    GLenum err = glGetError();
    check("pstats.counts", err == 0 && verts == 3 && prims == 1 && vsinv >= 3 &&
          fsinv == W * H && clip == 1 && sverts == 8 && sprims == 4 && cleared == 0 &&
          csinv == 256,
          "err=0x%x verts=%llu prims=%llu vs=%llu fs=%llu clip=%llu strip=%llu/%llu clear_fs=%llu cs=%llu "
          "want 3 1 >=3 %d 1 8/4 0 256", err, (unsigned long long)verts, (unsigned long long)prims,
          (unsigned long long)vsinv, (unsigned long long)fsinv, (unsigned long long)clip,
          (unsigned long long)sverts, (unsigned long long)sprims, (unsigned long long)cleared,
          (unsigned long long)csinv, W * H);
    glDeleteBuffers(1, &ib);
    glDeleteVertexArrays(1, &vao);
}


/* ---- EXT_shader_image_load_store: imageAtomicIncWrap/DecWrap. Every pixel
 * of the 64x64 target hits one r32ui texel with limit 3, so the returned
 * values are 0..3 (inc) or 0,3,2,1 (dec) 1024 times each and the texel
 * ends at 0. */
static void test_imagewrap(void)
{
    static const char *vs =
        "#version 150\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    static const char *fs[2] = {
        "#version 150\n#extension GL_EXT_shader_image_load_store : require\n"
        "layout(size1x32) coherent uniform uimage2D img; out vec4 c;\n"
        "void main() { c = vec4(float(imageAtomicIncWrap(img, ivec2(0), 3u)) / 4.0, 0, 0, 1); }\n",
        "#version 150\n#extension GL_EXT_shader_image_load_store : require\n"
        "layout(size1x32) coherent uniform uimage2D img; out vec4 c;\n"
        "void main() { c = vec4(float(imageAtomicDecWrap(img, ivec2(0), 3u)) / 4.0, 0, 0, 1); }\n",
    };
    GLuint vao, tex;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, 1, 1);
    for (int k = 0; k < 2; k++) {
        GLuint pr = program(vs, NULL, NULL, NULL, fs[k]);
        const GLuint zero = 0;
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, &zero);
        glBindImageTexture(0, tex, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
        glUseProgram(pr);
        glUniform1i(glGetUniformLocation(pr, "img"), 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        readback();
        unsigned hist[5] = {0};
        for (int i = 0; i < W * H; i++) {
            int v = (int)(pix[i * 4] * 4.0f + 0.5f);
            hist[v >= 0 && v < 4 ? v : 4]++;
        }
        GLuint final = 99;
        GLint prev_read = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_read);
        GLuint fbo;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        glReadPixels(0, 0, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, &final);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, prev_read);
        glDeleteFramebuffers(1, &fbo);
        GLenum err = glGetError();
        check(k ? "imagewrap.dec" : "imagewrap.inc",
              err == 0 && hist[0] == 1024 && hist[1] == 1024 && hist[2] == 1024 &&
              hist[3] == 1024 && final == 0,
              "err=0x%x returns=%u,%u,%u,%u other=%u final=%u want 1024 each, final 0",
              err, hist[0], hist[1], hist[2], hist[3], hist[4], final);
    }
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(1, &vao);
}


/* ---- AMD_vertex_shader_layer / viewport_index: instance i draws to layer
 * i of a 2-layer array (red, then green); then gl_ViewportIndex = 1 with
 * viewport 1 covering the left half. */
static void test_vslayer(void)
{
    static const char *vs =
        "#version 450\n#extension GL_AMD_vertex_shader_layer : require\n"
        "out vec4 col;\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); gl_Layer = gl_InstanceID;\n"
        "  col = gl_InstanceID == 0 ? vec4(1,0,0,1) : vec4(0,1,0,1); }\n";
    static const char *vsv =
        "#version 450\n#extension GL_AMD_vertex_shader_viewport_index : require\n"
        "out vec4 col;\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); gl_ViewportIndex = 1; col = vec4(1); }\n";
    static const char *fs = "#version 450\nin vec4 col; out vec4 c; void main() { c = col; }\n";
    GLuint pr = program(vs, NULL, NULL, NULL, fs);
    GLuint prv = program(vsv, NULL, NULL, NULL, fs);
    GLuint vao, tex, fbo;
    GLint prev_draw = 0, prev_read = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_read);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, W, H, 2);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(pr);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 3, 2);
    float got[2][4];
    for (int l = 0; l < 2; l++) {
        glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, 0, l);
        readback();
        memcpy(got[l], &pix[(H / 2 * W + W / 2) * 4], sizeof(got[l]));
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, prev_draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, prev_read);
    glClear(GL_COLOR_BUFFER_BIT);
    glViewportIndexedf(1, 0, 0, W / 2, H);
    glUseProgram(prv);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    int n = covered();
    glViewportIndexedf(1, 0, 0, W, H);
    GLenum err = glGetError();
    check("vslayer.layer", err == 0 && got[0][0] > 0.99f && got[0][1] < 0.01f &&
          got[1][0] < 0.01f && got[1][1] > 0.99f,
          "err=0x%x layer0=%.2f,%.2f layer1=%.2f,%.2f want red, green", err,
          got[0][0], got[0][1], got[1][0], got[1][1]);
    check("vslayer.viewport", err == 0 && n == W * H / 2,
          "covered=%d want %d", n, W * H / 2);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(1, &vao);
}


/* ---- EXT_window_rectangles on a user FBO: exclusive draw, inclusive clear,
 * inclusive blit, and glClearTexImage-free surface clears unaffected. */
static int count_alpha(void) { readback(); return covered(); }
static void test_winrect(void)
{
    void (*rects)(GLenum, GLsizei, const GLint *) =
        (void (*)(GLenum, GLsizei, const GLint *))eglGetProcAddress("glWindowRectanglesEXT");
    if (!rects) {
        check("winrect.entry", 0, "glWindowRectanglesEXT missing");
        return;
    }
    static const char *vs =
        "#version 450\n"
        "const vec2 p[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(p[gl_VertexID], 0, 1); }\n";
    static const char *fs = "#version 450\nout vec4 c; void main() { c = vec4(1); }\n";
    GLuint pr = program(vs, NULL, NULL, NULL, fs);
    GLuint vao, tex[2], fbo[2];
    GLint prev_draw = 0, prev_read = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_read);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenTextures(2, tex);
    glGenFramebuffers(2, fbo);
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
    }
    /* Two 8x8 rectangles, exclusive: the draw misses 128 pixels. */
    static const GLint two[8] = {0, 0, 8, 8, 16, 16, 8, 8};
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[0]);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(pr);
    rects(0x8F11 /* EXCLUSIVE */, 2, two);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    int drawn = count_alpha();
    /* Inclusive 8x8: a clear only reaches 64 pixels. */
    rects(0x8F10 /* INCLUSIVE */, 0, NULL);
    glClearColor(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT); /* inclusive with no rectangles: nothing */
    glClearColor(0, 0, 0, 0);
    rects(0x8F11, 0, NULL);
    glClear(GL_COLOR_BUFFER_BIT);
    rects(0x8F10, 1, two);
    glClearColor(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    int cleared = count_alpha();
    /* Blit fbo[0] (64 white pixels) over a white fbo[1] cleared to 0 inside
     * the rectangle 16,16 8x8 only: the inclusive blit copies 64 black. */
    rects(0x8F11, 0, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[1]);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo[0]);
    rects(0x8F10, 1, two + 4);
    glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    rects(0x8F11, 0, NULL);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo[1]);
    int blitted = count_alpha();
    GLenum err = glGetError();
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, prev_draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, prev_read);
    glClearColor(0, 0, 0, 0);
    check("winrect.draw_clear_blit",
          err == 0 && drawn == W * H - 128 && cleared == 64 && blitted == W * H - 64,
          "err=0x%x drawn=%d cleared=%d blitted=%d want %d 64 %d", err, drawn, cleared,
          blitted, W * H - 128, W * H - 64);
    glDeleteFramebuffers(2, fbo);
    glDeleteTextures(2, tex);
    glDeleteVertexArrays(1, &vao);
}


/* ---- EXT_shader_image_load_formatted: imageLoad from images declared
 * without a format, for RGBA8, RGBA16F, R11F_G11F_B10F, RGBA16UI and R32I. */
static GLuint compute(const char *src, GLint *ok)
{
    GLuint sh = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint c = 0, l = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &c);
    GLuint p = glCreateProgram();
    glAttachShader(p, sh);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &l);
    glDeleteShader(sh);
    *ok = c && l;
    return p;
}
static void test_fmtless(void)
{
    static const char *cs =
        "#version 450\n#extension GL_EXT_shader_image_load_formatted : require\n"
        "layout(local_size_x=1) in;\n"
        "layout(binding=0) readonly uniform image2D a;\n"
        "layout(binding=1) readonly uniform image2D b;\n"
        "layout(binding=2) readonly uniform image2D c;\n"
        "layout(binding=3) readonly uniform uimage2D d;\n"
        "layout(binding=4) readonly uniform iimage2D e;\n"
        "layout(std430, binding=0) buffer B { vec4 f[3]; uvec4 u; ivec4 i; };\n"
        "void main() { ivec2 p = ivec2(1, 0);\n"
        "  f[0] = imageLoad(a, p); f[1] = imageLoad(b, p); f[2] = imageLoad(c, p);\n"
        "  u = imageLoad(d, p); i = imageLoad(e, p); }\n";
    GLint ok = 0;
    GLuint p = compute(cs, &ok);
    GLuint tex[5];
    glGenTextures(5, tex);
    static const GLenum fmt[5] = {GL_RGBA8, GL_RGBA16F, GL_R11F_G11F_B10F, GL_RGBA16UI, GL_R32I};
    static const unsigned char rgba8[8] = {0, 0, 0, 0, 255, 51, 102, 0};
    static const unsigned short half[8] = {0, 0, 0, 0, 0x3c00 /*1*/, 0xc000 /*-2*/, 0x3800 /*.5*/, 0x4400 /*4*/};
    static const float rgbf[6] = {0, 0, 0, 0.25f, 2.0f, 8.0f};
    static const unsigned short u16[8] = {0, 0, 0, 0, 1, 300, 65535, 7};
    static const int i32[2] = {0, -123456};
    const void *data[5] = {rgba8, half, rgbf, u16, i32};
    static const GLenum ext[5] = {GL_RGBA, GL_RGBA, GL_RGB, GL_RGBA_INTEGER, GL_RED_INTEGER};
    static const GLenum type[5] = {GL_UNSIGNED_BYTE, GL_HALF_FLOAT, GL_FLOAT, GL_UNSIGNED_SHORT, GL_INT};
    for (int i = 0; i < 5; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexStorage2D(GL_TEXTURE_2D, 1, fmt[i], 2, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 1, ext[i], type[i], data[i]);
        glBindImageTexture(i, tex[i], 0, GL_FALSE, 0, GL_READ_ONLY, fmt[i]);
    }
    GLuint buf;
    glGenBuffers(1, &buf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    float init[20];
    memset(init, 0xff, sizeof init);
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof init, init, GL_DYNAMIC_READ);
    if (ok) {
        glUseProgram(p);
        glDispatchCompute(1, 1, 1);
        glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    }
    float out[20] = {0};
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof out, out);
    const unsigned *uo = (const unsigned *)(out + 12);
    const int *io = (const int *)(out + 16);
    static const float want[12] = {1, 0.2f, 0.4f, 0, 1, -2, 0.5f, 4, 0.25f, 2, 8, 1};
    int bad = 0;
    for (int i = 0; i < 12; i++)
        bad += fabsf(out[i] - want[i]) > 0.004f;
    bad += uo[0] != 1 || uo[1] != 300 || uo[2] != 65535 || uo[3] != 7;
    bad += io[0] != -123456 || io[1] != 0 || io[2] != 0 || io[3] != 1;
    check("fmtless.load", ok && !bad && glGetError() == 0,
          "ok=%d bad=%d rgba8 %.3f %.3f %.3f %.3f f16 %.2f %.2f %.2f %.2f r11 %.2f %.2f %.2f u %u %u %u %u i %d",
          ok, bad, out[0], out[1], out[2], out[3], out[4], out[5], out[6], out[7], out[8], out[9],
          out[10], uo[0], uo[1], uo[2], uo[3], io[0]);
    glDeleteBuffers(1, &buf);
    glDeleteTextures(5, tex);
    glDeleteProgram(p);
}

/* ---- fp64 builtins: compile + one draw, timed (CTS timeouts on the Pi) ---- */
#include <time.h>
static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}
/* fp64 builtin references (double precision on the CPU) for test_fp64time. */
static const double FP64_M4[16] = { /* column-major, well conditioned */
    4.0, 1.0, 0.5, 0.25,   1.0, 3.0, 0.2, 0.1,   0.5, 0.2, 5.0, 0.3,   0.25, 0.1, 0.3, 2.0 };
static const double FP64_V4[4] = { 0.5, 2.0, 3.25, 9.0 };

/* Inverse of an n x n column-major matrix by Gauss-Jordan with partial pivoting. */
static void fp64_inverse(int n, const double *a, double *inv)
{
    double m[4][8];
    for (int r = 0; r < n; r++)
        for (int c = 0; c < n; c++) {
            m[r][c] = a[c * n + r];
            m[r][n + c] = r == c;
        }
    for (int c = 0; c < n; c++) {
        int p = c;
        for (int r = c + 1; r < n; r++)
            if (fabs(m[r][c]) > fabs(m[p][c]))
                p = r;
        for (int k = 0; k < 2 * n; k++) {
            double t = m[c][k]; m[c][k] = m[p][k]; m[p][k] = t;
        }
        double d = m[c][c];
        for (int k = 0; k < 2 * n; k++)
            m[c][k] /= d;
        for (int r = 0; r < n; r++)
            if (r != c) {
                double f = m[r][c];
                for (int k = 0; k < 2 * n; k++)
                    m[r][k] -= f * m[c][k];
            }
    }
    for (int r = 0; r < n; r++)
        for (int c = 0; c < n; c++)
            inv[c * n + r] = m[r][n + c];
}

static double fp64_det4(const double *a)
{
    double m[4][4], det = 1.0;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            m[r][c] = a[c * 4 + r];
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++)
            if (fabs(m[r][c]) > fabs(m[p][c]))
                p = r;
        if (p != c) {
            for (int k = 0; k < 4; k++) {
                double t = m[c][k]; m[c][k] = m[p][k]; m[p][k] = t;
            }
            det = -det;
        }
        det *= m[c][c];
        for (int r = c + 1; r < 4; r++) {
            double f = m[r][c] / m[c][c];
            for (int k = c; k < 4; k++)
                m[r][k] -= f * m[c][k];
        }
    }
    return det;
}

/* Expected r for case i (same order as F[] in test_fp64time). */
static void fp64_expected(int i, double r[4])
{
    const double *v = FP64_V4;
    double inv[16], m3[9];
    memset(r, 0, 4 * sizeof(double));
    switch (i) {
    case 0: r[0] = r[1] = r[2] = r[3] = fp64_det4(FP64_M4); break;
    case 1:
        for (int c = 0; c < 3; c++)
            for (int k = 0; k < 3; k++)
                m3[c * 3 + k] = FP64_M4[c * 4 + k];
        fp64_inverse(3, m3, inv);
        for (int c = 0; c < 3; c++)
            for (int k = 0; k < 3; k++)
                r[k] += inv[c * 3 + k];
        break;
    case 2:
        fp64_inverse(4, FP64_M4, inv);
        for (int c = 0; c < 4; c++)
            for (int k = 0; k < 4; k++)
                r[k] += inv[c * 4 + k];
        break;
    case 3: for (int k = 0; k < 4; k++) r[k] = 1.0 / sqrt(v[k]); break;
    case 4: {
        double len = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]);
        double nrm[4] = { v[3] / len, v[2] / len, v[1] / len, v[0] / len };
        double d = nrm[0] * v[0] + nrm[1] * v[1] + nrm[2] * v[2] + nrm[3] * v[3];
        double eta = 0.5, k = 1.0 - eta * eta * (1.0 - d * d);
        for (int j = 0; j < 4; j++)
            r[j] = k < 0.0 ? 0.0 : eta * v[j] - (eta * d + sqrt(k)) * nrm[j];
        break;
    }
    case 5: for (int k = 0; k < 3; k++) r[k] = sqrt(v[k]); break;
    case 6: for (int k = 0; k < 4; k++) r[k] = sqrt(v[k]); break;
    case 7: {
        const double w[4] = { v[3], v[2], v[1], v[0] };
        for (int k = 0; k < 4; k++)
            r[k] = v[k] * 0.75 + w[k] * 0.25;
        break;
    }
    }
}

static void test_fp64time(void)
{
    static const struct { const char *name, *decl, *expr; } F[] = {
        {"determinant_dmat4", "dmat4", "dvec4(determinant(m))"},
        {"inverse_dmat3", "dmat3", "dvec4(i3[0], 0.0) + dvec4(i3[1], 0.0) + dvec4(i3[2], 0.0)"},
        {"inverse_dmat4", "dmat4", "i4[0] + i4[1] + i4[2] + i4[3]"},
        {"inversesqrt_dvec4", "dvec4", "inversesqrt(m)"},
        {"refract_dvec4", "dvec4", "refract(m, normalize(m.wzyx), 0.5LF)"},
        {"sqrt_dvec3", "dvec3", "dvec4(sqrt(m), 0.0)"},
        {"sqrt_dvec4", "dvec4", "sqrt(m)"},
        {"mix_dvec4", "dvec4", "mix(m, m.wzyx, 0.25LF)"},
    };
    /* FP64ONLY=<name> times one case (for profiling). Each inverse is
     * computed once, as the CTS builtin tests do. */
    const char *only = getenv("FP64ONLY");
    for (unsigned i = 0; i < sizeof F / sizeof F[0]; i++) {
        if (only && strcmp(only, F[i].name))
            continue;
        char vs[1024];
        const char *pre = !strcmp(F[i].name, "inverse_dmat4") ? "dmat4 i4 = inverse(m); " :
                          !strcmp(F[i].name, "inverse_dmat3") ? "dmat3 i3 = inverse(m); " : "";
        snprintf(vs, sizeof vs,
                 "#version 400 core\n"
                 "uniform %s m;\n"
                 "out dvec4 r;\n"
                 "void main() { %sr = %s; gl_Position = vec4(0, 0, 0, 1); }\n",
                 F[i].decl, pre, F[i].expr);
        double t0 = now_ms();
        GLuint p = glCreateProgram();
        GLuint v = shader(GL_VERTEX_SHADER, vs);
        if (!v)
            continue;
        glAttachShader(p, v);
        const char *var = "r";
        glTransformFeedbackVaryings(p, 1, &var, GL_INTERLEAVED_ATTRIBS);
        glLinkProgram(p);
        double t1 = now_ms();
        GLuint buf, vao;
        glGenBuffers(1, &buf);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, buf);
        glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 64, NULL, GL_STATIC_READ);
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glUseProgram(p);
        /* Known input, so the result can be checked (dmat3 takes the top-left
         * 3x3 of FP64_M4, dvec3 the first three of FP64_V4). */
        GLint loc = glGetUniformLocation(p, "m");
        if (!strcmp(F[i].decl, "dmat4")) {
            glUniformMatrix4dv(loc, 1, GL_FALSE, FP64_M4);
        } else if (!strcmp(F[i].decl, "dmat3")) {
            double m3[9];
            for (int c = 0; c < 3; c++)
                for (int k = 0; k < 3; k++)
                    m3[c * 3 + k] = FP64_M4[c * 4 + k];
            glUniformMatrix3dv(loc, 1, GL_FALSE, m3);
        } else if (!strcmp(F[i].decl, "dvec4")) {
            glUniform4dv(loc, 1, FP64_V4);
        } else {
            glUniform3dv(loc, 1, FP64_V4);
        }
        glEnable(GL_RASTERIZER_DISCARD);
        glBeginTransformFeedback(GL_POINTS);
        glDrawArrays(GL_POINTS, 0, 1);
        glEndTransformFeedback();
        glDisable(GL_RASTERIZER_DISCARD);
        glFinish();
        double t2 = now_ms();
        char name[64];
        snprintf(name, sizeof name, "fp64time.%s", F[i].name);
        printf("TIME %s link_ms=%.0f first_draw_ms=%.0f\n", name, t1 - t0, t2 - t1);
        fflush(stdout);
        /* Value check against the CPU reference: relative error per
         * component, 1e-9 of the largest expected magnitude. */
        double exp4[4], got[4] = { 0 };
        fp64_expected((int)i, exp4);
        const double *mapped = glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0,
                                                sizeof got, GL_MAP_READ_BIT);
        if (mapped) {
            memcpy(got, mapped, sizeof got);
            glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
        }
        double scale = 0.0, err = 0.0;
        for (int k = 0; k < 4; k++)
            scale = fmax(scale, fabs(exp4[k]));
        for (int k = 0; k < 4; k++)
            err = fmax(err, fabs(got[k] - exp4[k]));
        double rel = scale > 0.0 ? err / scale : err;
        int ok = mapped && rel <= 1e-9 && rel == rel;
        if (nogpu)
            check(name, ok, "(values not checked)");
        else
            check(name, ok, "rel_err=%.3g got=(%.17g %.17g %.17g %.17g) "
                  "expected=(%.17g %.17g %.17g %.17g)", rel, got[0], got[1], got[2],
                  got[3], exp4[0], exp4[1], exp4[2], exp4[3]);
        glDeleteBuffers(1, &buf);
        glDeleteVertexArrays(1, &vao);
        glDeleteProgram(p);
    }
}

/* ---- KHR_texture_compression_astc_hdr where the GPU samples only LDR ASTC
 * (patch 0061: st decodes HDR textures on the CPU). LDR ASTC must stay native
 * ASTC: Mesa logs one performance message when it moves a texture to RGBA16F,
 * counted here through a debug context, so "no message" means no RGBA16F
 * copy. Textures with HDR blocks must sample the exact half floats astcenc
 * decodes. Message counts are CPU facts and are checked under the shim too. */
static int astc_moves;
static void GLAPIENTRY astc_debug(GLenum source, GLenum type, GLuint id, GLenum severity,
                                  GLsizei length, const GLchar *msg, const void *user)
{
    (void)source; (void)type; (void)id; (void)severity; (void)length; (void)user;
    if (strstr(msg, "has HDR blocks"))
        astc_moves++;
}

static void check_cpu(const char *name, int ok, const char *detail)
{
    checks++;
    if (!ok)
        failed++;
    printf("CHECK %s %s %s\n", name, ok ? "pass" : "FAIL", detail);
}

static float half_float(unsigned short h)
{
    const int e = (h >> 10) & 31, m = h & 1023;
    const float v = e == 0 ? ldexpf((float)m, -24) : e == 31 ? INFINITY : ldexpf((float)(m | 1024), e - 25);
    return h & 0x8000 ? -v : v;
}

/* A void-extent block: one colour for the whole block, UNORM16 (LDR) or FP16 (HDR). */
static void astc_void_extent(unsigned char *b, int hdr, const unsigned short v[4])
{
    b[0] = 0xfc;
    b[1] = hdr ? 0xff : 0xfd;
    memset(b + 2, 0xff, 6);
    for (int c = 0; c < 4; c++) {
        b[8 + 2 * c] = v[c] & 0xff;
        b[9 + 2 * c] = v[c] >> 8;
    }
}

/* Bind a single-level texture and make it complete (copies and fetches need that). */
static void astc_bind(GLuint tex)
{
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
}

static void astc_fetch(GLuint pr, GLuint tex, int x, int y, float out[4])
{
    glBindTexture(GL_TEXTURE_2D, tex);
    glUniform2i(glGetUniformLocation(pr, "p"), x, y);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    memcpy(out, &pix[(H / 2 * W + W / 2) * 4], 4 * sizeof(float));
}

static void test_astchdr(void)
{
    static const unsigned char astc_hdr_block[16] = {0x32, 0x62, 0xb8, 0xf3, 0x2c, 0xf6, 0xef, 0x92,
                                                     0x0b, 0x73, 0xed, 0x26, 0xb4, 0xa3, 0x7c, 0x22};
    /* astcenc 5.3.0 decode of astc_hdr_block (texel order, RGBA16F) */
    static const unsigned short astc_hdr_rgba16f[64] = {
        0x3b8e, 0x3b8e, 0x3b8e, 0x3c00, 0x3c36, 0x3c36, 0x3c36, 0x3c00,
        0x3d1b, 0x3d1b, 0x3d1b, 0x3c00, 0x3e15, 0x3e15, 0x3e15, 0x3c00,
        0x3d72, 0x3d72, 0x3d72, 0x3c00, 0x3d02, 0x3d02, 0x3d02, 0x3c00,
        0x3d34, 0x3d34, 0x3d34, 0x3c00, 0x3c6e, 0x3c6e, 0x3c6e, 0x3c00,
        0x3d8b, 0x3d8b, 0x3d8b, 0x3c00, 0x3d27, 0x3d27, 0x3d27, 0x3c00,
        0x3d40, 0x3d40, 0x3d40, 0x3c00, 0x3c10, 0x3c10, 0x3c10, 0x3c00,
        0x3bec, 0x3bec, 0x3bec, 0x3c00, 0x3c93, 0x3c93, 0x3c93, 0x3c00,
        0x3d40, 0x3d40, 0x3d40, 0x3c00, 0x3c93, 0x3c93, 0x3c93, 0x3c00};
    static const unsigned short ldr_v[4] = {0x8000, 0x4000, 0xffff, 0xffff};
    static const unsigned short hdr_v[4] = {0x4100, 0x5640, 0x3000, 0x3c00}; /* 2.5 100 0.125 1 */
    unsigned char ldr2[32], mixed[32], hdr1[16];
    astc_void_extent(ldr2, 0, ldr_v);
    astc_void_extent(ldr2 + 16, 0, ldr_v);
    astc_void_extent(mixed, 0, ldr_v);
    astc_void_extent(mixed + 16, 1, hdr_v);
    astc_void_extent(hdr1, 1, hdr_v);
    char d[256];

    int adv = 0;
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (int i = 0; i < n; i++)
        adv |= !strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), "GL_KHR_texture_compression_astc_hdr");
    check_cpu("astchdr.advertised", adv, "GL_KHR_texture_compression_astc_hdr");
    if (!adv)
        return;

    /* A debug context, so the driver reports each texture it moves to RGBA16F. */
    EGLDisplay dpy = eglGetCurrentDisplay();
    EGLContext prev = eglGetCurrentContext();
    GLint major = 4, minor = 5;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, major, EGL_CONTEXT_MINOR_VERSION, minor,
                     EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                     EGL_CONTEXT_OPENGL_DEBUG, EGL_TRUE, EGL_NONE};
    EGLContext dctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (dctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, dctx)) {
        check_cpu("astchdr.debug_context", 0, "no debug context");
        return;
    }
    const GLuint keep_color = color, keep_fbo = fbo;
    target();
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(astc_debug, NULL);
    /* performance messages are LOW severity, which KHR_debug starts disabled */
    glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, NULL, GL_TRUE);

    static const char *vs =
        "#version 450\n"
        "const vec2 q[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
        "void main() { gl_Position = vec4(q[gl_VertexID], 0, 1); }\n";
    static const char *fs =
        "#version 450\nuniform sampler2D t; uniform ivec2 p; out vec4 c;\n"
        "void main() { c = texelFetch(t, p, 0); }\n";
    GLuint pr = program(vs, NULL, NULL, NULL, fs), vao, tex[6];
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glUseProgram(pr);
    glUniform1i(glGetUniformLocation(pr, "t"), 0);
    glGenTextures(6, tex);
    float c[4], e[4];
    const float tol = 1.0f / 255 + 1e-4f;
#define NEAR_LDR(v) (fabsf(v[0] - 0x8000 / 65535.0f) <= tol && fabsf(v[1] - 0x4000 / 65535.0f) <= tol && \
                     fabsf(v[2] - 1) <= tol && fabsf(v[3] - 1) <= tol)
#define EXACT_HDR(v) (v[0] == 2.5f && v[1] == 100.0f && v[2] == 0.125f && v[3] == 1.0f)

    /* 1. LDR data only: stays native ASTC. */
    astc_bind(tex[0]);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 8, 4, 0, 32, ldr2);
    astc_fetch(pr, tex[0], 5, 2, c);
    snprintf(d, sizeof d, "err=0x%x moves=%d (want 0)", glGetError(), astc_moves);
    check_cpu("astchdr.ldr_stays_native", astc_moves == 0, d);
    check("astchdr.ldr_values", NEAR_LDR(c), "rgba=%.4f,%.4f,%.4f,%.4f want 0.5,0.25,1,1", c[0], c[1], c[2], c[3]);

    /* 2. An LDR and an HDR void-extent block. */
    astc_bind(tex[1]);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 8, 4, 0, 32, mixed);
    astc_fetch(pr, tex[1], 1, 1, c);
    astc_fetch(pr, tex[1], 5, 2, e);
    snprintf(d, sizeof d, "err=0x%x moves=%d (want 1)", glGetError(), astc_moves);
    check_cpu("astchdr.hdr_moves", astc_moves == 1, d);
    check("astchdr.hdr_void_extent", NEAR_LDR(c) && EXACT_HDR(e),
          "ldr=%.4f,%.4f,%.4f,%.4f hdr=%g,%g,%g,%g want 2.5,100,0.125,1",
          c[0], c[1], c[2], c[3], e[0], e[1], e[2], e[3]);

    /* 3. An HDR endpoint block: all 16 texels exact. */
    astc_bind(tex[2]);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 4, 4, 0, 16, astc_hdr_block);
    int bad = 0;
    float first_bad[5] = {0};
    for (int i = 0; i < 16; i++) {
        astc_fetch(pr, tex[2], i % 4, i / 4, c);
        for (int k = 0; k < 4; k++) {
            if (c[k] != half_float(astc_hdr_rgba16f[i * 4 + k]) && !bad++) {
                first_bad[0] = (float)i;
                first_bad[1] = c[k];
                first_bad[2] = half_float(astc_hdr_rgba16f[i * 4 + k]);
            }
        }
    }
    check("astchdr.hdr_endpoints", bad == 0, "bad=%d (first texel %g got %g want %g)", bad,
          first_bad[0], first_bad[1], first_bad[2]);

    /* 4. HDR sub-upload over native LDR storage: the LDR block is read back. */
    astc_bind(tex[3]);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 8, 4);
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 8, 4, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 32, ldr2);
    const int before = astc_moves;
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 0, 4, 4, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 16, hdr1);
    astc_fetch(pr, tex[3], 1, 1, c);
    astc_fetch(pr, tex[3], 5, 2, e);
    snprintf(d, sizeof d, "err=0x%x moves %d -> %d (want 2 -> 3)", glGetError(), before, astc_moves);
    check_cpu("astchdr.subimage_moves", before == 2 && astc_moves == 3, d);
    check("astchdr.subimage_values", NEAR_LDR(c) && EXACT_HDR(e),
          "ldr=%.4f,%.4f,%.4f,%.4f hdr=%g,%g,%g,%g", c[0], c[1], c[2], c[3], e[0], e[1], e[2], e[3]);

    /* 5. GetCompressedTexImage returns the blocks as uploaded. */
    unsigned char got[32] = {0};
    glBindTexture(GL_TEXTURE_2D, tex[1]);
    glGetCompressedTexImage(GL_TEXTURE_2D, 0, got);
    snprintf(d, sizeof d, "err=0x%x", glGetError());
    check_cpu("astchdr.get_compressed", !memcmp(got, mixed, 32), d);

    /* 6. Copying the HDR block into a native LDR texture moves that texture. */
    astc_bind(tex[4]);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 8, 4, 0, 32, ldr2);
    glCopyImageSubData(tex[1], GL_TEXTURE_2D, 0, 4, 0, 0, tex[4], GL_TEXTURE_2D, 0, 0, 0, 0, 4, 4, 1);
    astc_fetch(pr, tex[4], 1, 1, c);
    astc_fetch(pr, tex[4], 5, 2, e);
    snprintf(d, sizeof d, "err=0x%x moves=%d (want 4)", glGetError(), astc_moves);
    check_cpu("astchdr.copy_moves", astc_moves == 4, d);
    check("astchdr.copy_values", EXACT_HDR(c) && NEAR_LDR(e),
          "hdr=%g,%g,%g,%g ldr=%.4f,%.4f,%.4f,%.4f", c[0], c[1], c[2], c[3], e[0], e[1], e[2], e[3]);

    /* 7. sRGB sampling reads the native blocks (HDR blocks are the error colour). */
    astc_bind(tex[5]);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR, 8, 4, 0, 32, mixed);
    astc_fetch(pr, tex[5], 1, 1, c);
    snprintf(d, sizeof d, "err=0x%x moves=%d (want 4)", glGetError(), astc_moves);
    check_cpu("astchdr.srgb_stays_native", astc_moves == 4, d);

    /* 8. HDR data uploaded through a view: the texture and the view both see it,
     * from one shared decode. */
    GLuint vt[4];
    glGenTextures(4, vt);
    astc_bind(vt[0]);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 8, 4);
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 8, 4, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 32, ldr2);
    glTextureView(vt[1], GL_TEXTURE_2D, vt[0], GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 0, 1, 0, 1);
    astc_bind(vt[1]);
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 0, 4, 4, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 16, hdr1);
    float c2[4], e2[4];
    astc_fetch(pr, vt[0], 1, 1, c);
    astc_fetch(pr, vt[0], 5, 2, e);
    astc_fetch(pr, vt[1], 1, 1, c2);
    astc_fetch(pr, vt[1], 5, 2, e2);
    snprintf(d, sizeof d, "err=0x%x moves=%d (want 5)", glGetError(), astc_moves);
    check_cpu("astchdr.view_upload_moves", astc_moves == 5, d);
    check("astchdr.view_upload_values", NEAR_LDR(c) && EXACT_HDR(e) && NEAR_LDR(c2) && EXACT_HDR(e2),
          "tex hdr=%g,%g,%g,%g view hdr=%g,%g,%g,%g", e[0], e[1], e[2], e[3], e2[0], e2[1], e2[2], e2[3]);

    /* 9. A view made (and sampled) before the texture got HDR data. */
    astc_bind(vt[2]);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 8, 4);
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 8, 4, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 32, ldr2);
    glTextureView(vt[3], GL_TEXTURE_2D, vt[2], GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 0, 1, 0, 1);
    astc_bind(vt[3]);
    astc_fetch(pr, vt[2], 5, 2, e);
    astc_fetch(pr, vt[3], 5, 2, e2);
    const int ldr_ok = NEAR_LDR(e) && NEAR_LDR(e2);
    glBindTexture(GL_TEXTURE_2D, vt[2]);
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 0, 4, 4, GL_COMPRESSED_RGBA_ASTC_4x4_KHR, 16, hdr1);
    astc_fetch(pr, vt[3], 5, 2, e2);
    astc_fetch(pr, vt[2], 5, 2, e);
    astc_fetch(pr, vt[3], 1, 1, c2);
    snprintf(d, sizeof d, "err=0x%x moves=%d (want 6)", glGetError(), astc_moves);
    check_cpu("astchdr.view_before_moves", astc_moves == 6, d);
    check("astchdr.view_before_values", ldr_ok && EXACT_HDR(e) && EXACT_HDR(e2) && NEAR_LDR(c2),
          "before ldr=%d tex hdr=%g,%g,%g,%g view hdr=%g,%g,%g,%g", ldr_ok,
          e[0], e[1], e[2], e[3], e2[0], e2[1], e2[2], e2[3]);
    glDeleteTextures(4, vt);
#undef NEAR_LDR
#undef EXACT_HDR

    glDeleteTextures(6, tex);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(pr);
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, prev);
    eglDestroyContext(dpy, dctx);
    color = keep_color;
    fbo = keep_fbo;
}

/* ---- OES_texture_compression_astc 3D blocks (patch 0062: decoded on upload to
 * RGBA16F for linear formats, RGBA8 sRGB for sRGB). OES is a GLES extension, so
 * this test makes its own ES 3.x context. Blocks run x, then y, then z; a slab
 * of 3x3x3 blocks covers three texel slices, so the z checks catch slab
 * addressing. */
#ifndef GL_COMPRESSED_RGBA_ASTC_3x3x3_OES
#define GL_COMPRESSED_RGBA_ASTC_3x3x3_OES 0x93C0
#define GL_COMPRESSED_SRGB8_ALPHA8_ASTC_3x3x3_OES 0x93E0
#endif
static void astc3d_fetch(GLuint pr, GLuint tex, int x, int y, int z, float out[4])
{
    glBindTexture(GL_TEXTURE_3D, tex);
    glUniform3i(glGetUniformLocation(pr, "p"), x, y, z);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    readback();
    memcpy(out, &pix[(H / 2 * W + W / 2) * 4], 4 * sizeof(float));
}

static void astc3d_bind(GLuint tex)
{
    glBindTexture(GL_TEXTURE_3D, tex);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
}

static void test_astc3d(void)
{
    static const unsigned short ldr_v[4] = {0x8000, 0x4000, 0xffff, 0xffff};
    static const unsigned short h1_v[4] = {0x4100, 0x5640, 0x3000, 0x3c00}; /* 2.5 100 0.125 1 */
    static const unsigned short h2_v[4] = {0x3800, 0x4400, 0x4c00, 0x3400}; /* 0.5 4 16 0.25 */
    unsigned char ldr[16], h1[16], h2[16], four[64], slab[32], part[32];
    astc_void_extent(ldr, 0, ldr_v);
    astc_void_extent(h1, 1, h1_v);
    astc_void_extent(h2, 1, h2_v);
    memcpy(four, ldr, 16); memcpy(four + 16, h1, 16); memcpy(four + 32, h2, 16); memcpy(four + 48, ldr, 16);
    memcpy(slab, h1, 16); memcpy(slab + 16, h2, 16);
    memcpy(part, ldr, 16); memcpy(part + 16, h1, 16);
    char d[256];

    EGLDisplay dpy = eglGetCurrentDisplay();
    EGLContext prev = eglGetCurrentContext();
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLContext es = EGL_NO_CONTEXT;
    for (int minor = 2; minor >= 1 && es == EGL_NO_CONTEXT; minor--) {
        EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, minor, EGL_NONE};
        es = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    }
    if (es == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, es)) {
        check_cpu("astc3d.es_context", 0, "no GLES 3.1+ context");
        eglBindAPI(EGL_OPENGL_API);
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, prev);
        return;
    }
    int adv = 0;
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (int i = 0; i < n; i++)
        adv |= !strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), "GL_OES_texture_compression_astc");
    snprintf(d, sizeof d, "%s", (const char *)glGetString(GL_VERSION));
    check_cpu("astc3d.advertised", adv, d);
    const GLuint keep_color = color, keep_fbo = fbo;
    if (adv) {
        target();
        static const char *vs =
            "#version 310 es\n"
            "const vec2 q[3] = vec2[](vec2(-1,-1), vec2(3,-1), vec2(-1,3));\n"
            "void main() { gl_Position = vec4(q[gl_VertexID], 0, 1); }\n";
        static const char *fs =
            "#version 310 es\nprecision highp float; precision highp sampler3D;\n"
            "uniform sampler3D t; uniform ivec3 p; out vec4 c;\n"
            "void main() { c = texelFetch(t, p, 0); }\n";
        GLuint pr = program(vs, NULL, NULL, NULL, fs), vao, tex[4];
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glUseProgram(pr);
        glUniform1i(glGetUniformLocation(pr, "t"), 0);
        glGenTextures(4, tex);
        float a[4], b[4], c[4], e[4];
        const float tol = 1.0f / 255 + 1e-4f;
#define NEAR_LDR(v) (fabsf(v[0] - 0x8000 / 65535.0f) <= tol && fabsf(v[1] - 0x4000 / 65535.0f) <= tol && \
                     fabsf(v[2] - 1) <= tol && fabsf(v[3] - 1) <= tol)
#define IS(v, h) (v[0] == half_float(h[0]) && v[1] == half_float(h[1]) && v[2] == half_float(h[2]) && \
                  v[3] == half_float(h[3]))
        /* 1. Two slabs of two blocks: LDR, HDR1 / HDR2, LDR. */
        astc3d_bind(tex[0]);
        glCompressedTexImage3D(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGBA_ASTC_3x3x3_OES, 6, 3, 6, 0, 64, four);
        snprintf(d, sizeof d, "err=0x%x fbo=0x%x", glGetError(), glCheckFramebufferStatus(GL_FRAMEBUFFER));
        check_cpu("astc3d.upload", strstr(d, "err=0x0 ") != NULL, d);
        astc3d_fetch(pr, tex[0], 1, 1, 1, a);
        astc3d_fetch(pr, tex[0], 4, 1, 2, b);
        astc3d_fetch(pr, tex[0], 1, 2, 4, c);
        astc3d_fetch(pr, tex[0], 4, 0, 5, e);
        check("astc3d.slabs", NEAR_LDR(a) && IS(b, h1_v) && IS(c, h2_v) && NEAR_LDR(e),
              "(1,1,1)=%.4f,%.4f,%.4f,%.4f (4,1,2)=%g,%g,%g,%g (1,2,4)=%g,%g,%g,%g (4,0,5)=%.4f,%.4f",
              a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3], c[0], c[1], c[2], c[3], e[0], e[1]);
        /* 2. Replace the second slab only. */
        glCompressedTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 3, 6, 3, 3, GL_COMPRESSED_RGBA_ASTC_3x3x3_OES, 32, slab);
        snprintf(d, sizeof d, "err=0x%x", glGetError());
        check_cpu("astc3d.subimage_upload", !strcmp(d, "err=0x0"), d);
        astc3d_fetch(pr, tex[0], 1, 1, 1, a);
        astc3d_fetch(pr, tex[0], 2, 2, 3, b);
        astc3d_fetch(pr, tex[0], 5, 1, 5, c);
        check("astc3d.subimage", NEAR_LDR(a) && IS(b, h1_v) && IS(c, h2_v),
              "(1,1,1)=%.4f,%.4f (2,2,3)=%g,%g,%g,%g (5,1,5)=%g,%g,%g,%g",
              a[0], a[1], b[0], b[1], b[2], b[3], c[0], c[1], c[2], c[3]);
        /* 3. A partial last slab: depth 4 is one full slab and one texel slice. */
        astc3d_bind(tex[1]);
        glCompressedTexImage3D(GL_TEXTURE_3D, 0, GL_COMPRESSED_RGBA_ASTC_3x3x3_OES, 3, 3, 4, 0, 32, part);
        snprintf(d, sizeof d, "err=0x%x", glGetError());
        check_cpu("astc3d.partial_upload", !strcmp(d, "err=0x0"), d);
        astc3d_fetch(pr, tex[1], 0, 0, 2, a);
        astc3d_fetch(pr, tex[1], 2, 2, 3, b);
        check("astc3d.partial", NEAR_LDR(a) && IS(b, h1_v), "(0,0,2)=%.4f,%.4f (2,2,3)=%g,%g,%g,%g",
              a[0], a[1], b[0], b[1], b[2], b[3]);
        /* 4. sRGB 3D blocks decode as LDR sRGB. */
        astc3d_bind(tex[2]);
        glCompressedTexImage3D(GL_TEXTURE_3D, 0, GL_COMPRESSED_SRGB8_ALPHA8_ASTC_3x3x3_OES, 3, 3, 3, 0, 16, ldr);
        snprintf(d, sizeof d, "err=0x%x", glGetError());
        check_cpu("astc3d.srgb_upload", !strcmp(d, "err=0x0"), d);
        astc3d_fetch(pr, tex[2], 1, 1, 1, a);
        const float s80 = powf((0x80 / 255.0f + 0.055f) / 1.055f, 2.4f), s40 = powf((0x40 / 255.0f + 0.055f) / 1.055f, 2.4f);
        check("astc3d.srgb", fabsf(a[0] - s80) <= tol && fabsf(a[1] - s40) <= tol && fabsf(a[2] - 1) <= tol &&
              fabsf(a[3] - 1) <= tol, "rgba=%.4f,%.4f,%.4f,%.4f want %.4f,%.4f,1,1", a[0], a[1], a[2], a[3], s80, s40);
#undef NEAR_LDR
#undef IS
        glDeleteTextures(4, tex);
        glDeleteVertexArrays(1, &vao);
        glDeleteProgram(pr);
    }
    eglBindAPI(EGL_OPENGL_API);
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, prev);
    eglDestroyContext(dpy, es);
    color = keep_color;
    fbo = keep_fbo;
}

int main(int argc, char **argv)
{
    nogpu = getenv("PROBE_NOGPU") != NULL;
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (!eglInitialize(dpy, NULL, NULL)) {
        printf("EGL init failed\n");
        return 2;
    }
    eglBindAPI(EGL_OPENGL_API);
    EGLContext ctx = EGL_NO_CONTEXT;
    for (int v = 46; v >= 40 && ctx == EGL_NO_CONTEXT; v--) {
        EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, v / 10, EGL_CONTEXT_MINOR_VERSION, v % 10,
                         EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                         EGL_NONE};
        ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    }
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
        printf("no GL 4.x context\n");
        return 2;
    }
    printf("CONTEXT %s | %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    target();
    for (int i = 1; i < argc || i == 1; i++) {
        const char *t = argc > 1 ? argv[i] : NULL;
        if (!t || !strcmp(t, "cull"))
            test_cull();
        if (!t || !strcmp(t, "derivative"))
            test_derivative();
        if (!t || !strcmp(t, "streams"))
            test_streams();
        if (!t || !strcmp(t, "fmtless"))
            test_fmtless();
        if (!t || !strcmp(t, "winrect"))
            test_winrect();
        if (!t || !strcmp(t, "vslayer"))
            test_vslayer();
        if (!t || !strcmp(t, "imagewrap"))
            test_imagewrap();
        if (!t || !strcmp(t, "pstats"))
            test_pstats();
        if (!t || !strcmp(t, "seamless"))
            test_seamless();
        if (!t || !strcmp(t, "varsize"))
            test_varsize();
        if (!t || !strcmp(t, "depthbounds"))
            test_depthbounds();
        if (!t || !strcmp(t, "fbfetchzs"))
            test_fbfetchzs();
        if (!t || !strcmp(t, "stencilexport")) {
            test_stencilexport();
            test_stencilexport_ops();
        }
        if (!t || !strcmp(t, "depthclampsep"))
            test_depthclampsep();
        if (!t || !strcmp(t, "floatfilter"))
            test_floatfilter();
        if (!t || !strcmp(t, "smallext"))
            test_smallext();
        if (!t || !strcmp(t, "astchdr"))
            test_astchdr();
        if (!t || !strcmp(t, "astc3d"))
            test_astc3d();
        if (t && !strcmp(t, "fp64time"))
            test_fp64time();
        if (!t)
            break;
    }
    printf("END checks=%d failed=%d%s\n", checks, failed, nogpu ? " (no GPU: pixels not checked)" : "");
    return failed != 0;
}
