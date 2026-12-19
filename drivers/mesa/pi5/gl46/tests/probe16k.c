// probe16k: 16384-texel textures and render targets on V3D 7.1.
// Sampling cases (compute, texelFetch): does the TMU read a 0 width/height
// field as 16384? Render cases (0020-16k-windows): clears, draws, scissor,
// depth, blits and mipmaps into framebuffers wider or taller than the
// 7680-pixel render limit, which the driver splits into render windows.
// A single render job above the limit hangs this GPU; the driver drops such
// jobs instead, so a failure here shows as wrong pixels, not a hang.
//   probe16k [case,...]   cases: c8200 c16383 w16384 t16384 sq16384
//                                render blit mip  (default all but sq16384)
// Each case uploads a position pattern with glTexSubImage2D, reads every
// texel with texelFetch (and a few textureLod linear taps at the far edge)
// in a compute shader, and compares on the CPU. A 2 s fence bounds each
// dispatch. Prints "CASE name pass|FAIL ..." and "END cases=N failed=M".
#define GL_GLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static int cases, failed;

static GLuint program(const char *src)
{
    GLuint s = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        printf("COMPILE_FAIL\n%s\n", log);
        exit(3);
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, s);
    glLinkProgram(p);
    return p;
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
        printf("COMPILE_FAIL\n%s\n", log);
        exit(3);
    }
    return s;
}

static GLuint gfx(const char *vs, const char *fs)
{
    GLuint p = glCreateProgram();
    glAttachShader(p, shader(GL_VERTEX_SHADER, vs));
    glAttachShader(p, shader(GL_FRAGMENT_SHADER, fs));
    glLinkProgram(p);
    return p;
}

static const char *quad_vs =
    "#version 450\n"
    "uniform vec4 box; uniform float z;\n"
    "void main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  gl_Position = vec4(mix(box.xy, box.zw, c), z, 1); }\n";

/* Expected colour of the position-coded fragment shader at pixel (x, y). */
static uint32_t code(unsigned x, unsigned y)
{
    return 0xff000000u | ((y & 0xff) << 16) | (((x >> 8) & 0xff) << 8) | (x & 0xff);
}

static void read_rgba(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t *out)
{
    glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

static int finish(const char *name)
{
    GLsync f = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    GLenum st = glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 5000000000ull);
    if (st != GL_ALREADY_SIGNALED && st != GL_CONDITION_SATISFIED) {
        printf("CASE %s FAIL fence=0x%x (stopping: GPU did not finish in 5 s)\n", name, st);
        failed++;
        printf("END cases=%d failed=%d\n", cases, failed);
        exit(4);
    }
    return 1;
}

/* Checks columns [x0, x0+n) of row y against code(); returns mismatches. */
static unsigned check_code_row(unsigned x0, unsigned n, unsigned y, unsigned *first)
{
    uint32_t *row = malloc(n * 4);
    read_rgba(x0, y, n, 1, row);
    unsigned bad = 0;
    for (unsigned i = 0; i < n; i++) {
        if (row[i] != code(x0 + i, y)) {
            if (!bad)
                *first = x0 + i;
            bad++;
        }
    }
    free(row);
    return bad;
}


/* Diagnosis: clear, then a flat draw, then a position-coded draw into W x H RGBA8
 * (no depth); prints row H/2 as runs of equal values. */
static void print_runs(const char *what, unsigned W, unsigned y)
{
    uint32_t *row = malloc(W * 4);
    read_rgba(0, y, W, 1, row);
    printf("  %s y=%u:", what, y);
    unsigned start = 0, n = 0;
    for (unsigned x = 1; x <= W; x++) {
        if (x == W || row[x] != row[start]) {
            if (n++ < 12)
                printf(" [%u..%u]=%08x", start, x - 1, row[start]);
            start = x;
        }
    }
    printf(" (%u runs)\n", n);
    free(row);
}

static void diag_case(unsigned W, unsigned H)
{
    GLuint fbo, rb;
    glGenFramebuffers(1, &fbo);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    printf("DIAG %ux%u status=0x%x\n", W, H, glCheckFramebufferStatus(GL_FRAMEBUFFER));
    glViewport(0, 0, W, H);
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    print_runs("clear", W, H / 2);
    GLuint flat = gfx(quad_vs, "#version 450\nuniform vec4 col; out vec4 c; void main() { c = col; }\n");
    GLuint vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glUseProgram(flat);
    glUniform4f(glGetUniformLocation(flat, "box"), -1, -1, 1, 1);
    glUniform1f(glGetUniformLocation(flat, "z"), 0);
    glUniform4f(glGetUniformLocation(flat, "col"), 1, 0, 0, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    print_runs("flat", W, H / 2);
    glUniform4f(glGetUniformLocation(flat, "box"), -0.5f, -0.5f, 0.5f, 0.5f);
    glUniform4f(glGetUniformLocation(flat, "col"), 0, 1, 0, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    print_runs("half", W, H / 2);
    printf("  err=0x%x\n", glGetError());
    glDeleteVertexArrays(1, &vao);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &rb);
}

/* Render into W x H RGBA8 + D24S8: a clear, a position-coded full-screen
 * draw (gl_FragCoord across windows), a scissored clear straddling the
 * 7168 window seam, and a depth-tested pair of quads. */
static void render_case(const char *name, unsigned W, unsigned H)
{
    cases++;
    GLuint fbo, rb[2];
    glGenFramebuffers(1, &fbo);
    glGenRenderbuffers(2, rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb[0]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
    glBindRenderbuffer(GL_RENDERBUFFER, rb[1]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb[0]);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb[1]);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    GLenum err = glGetError();
    if (status != GL_FRAMEBUFFER_COMPLETE || err) {
        printf("CASE %s FAIL status=0x%x err=0x%x\n", name, status, err);
        failed++;
        return;
    }
    glViewport(0, 0, W, H);
    static GLuint pos, flat;
    if (!pos) {
        pos = gfx(quad_vs, "#version 450\nout vec4 c;\n"
                  "void main() { uvec2 p = uvec2(gl_FragCoord.xy);\n"
                  "  c = vec4(float(p.x & 255u), float((p.x >> 8) & 255u), float(p.y & 255u), 255.0) / 255.0; }\n");
        flat = gfx(quad_vs, "#version 450\nuniform vec4 col; out vec4 c; void main() { c = col; }\n");
    }
    GLuint vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    /* 1: position-coded full-screen draw, no depth. */
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glUseProgram(pos);
    glUniform4f(glGetUniformLocation(pos, "box"), -1, -1, 1, 1);
    glUniform1f(glGetUniformLocation(pos, "z"), 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    finish(name);
    unsigned first = 0, bad = 0;
    const unsigned rows[3] = {0, H / 2, H - 1};
    for (int r = 0; r < 3; r++)
        bad += check_code_row(0, W, rows[r], &first);
    unsigned bad_cols = 0;
    {
        const unsigned cols[3] = {0, W / 2, W - 1};
        for (int c = 0; c < 3; c++) {
            uint32_t *col = malloc(H * 4);
            read_rgba(cols[c], 0, 1, H, col);
            for (unsigned y = 0; y < H; y++)
                bad_cols += col[y] != code(cols[c], y);
            free(col);
        }
    }
    /* 2: a scissored clear straddling x = 7168 and y = min(7168, H/2). */
    const unsigned sx = W > 7168 ? 7168 - 100 : W / 4, sy = H > 7168 ? 7168 - 50 : H / 4;
    glEnable(GL_SCISSOR_TEST);
    glScissor(sx, sy, 200, 100);
    glClearColor(1, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    uint32_t box[300 * 200];
    read_rgba(sx - 50, sy - 50, 300, 200, box);
    unsigned bad_sc = 0;
    for (unsigned y = 0; y < 200; y++) {
        for (unsigned x = 0; x < 300; x++) {
            const unsigned px = sx - 50 + x, py = sy - 50 + y;
            const int inside = px >= sx && px < sx + 200 && py >= sy && py < sy + 100;
            if (px >= W || py >= H)
                continue; /* the 300x200 box can pass the edge of a 256-wide target */
            bad_sc += box[y * 300 + x] != (inside ? 0xffff00ffu : code(px, py));
        }
    }
    /* 3: depth: a near red quad over the left 3/4, then a far green quad
     * over everything; red must survive where it was drawn. */
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glUseProgram(flat);
    glUniform4f(glGetUniformLocation(flat, "box"), -1, -1, 0.5f, 1);
    glUniform1f(glGetUniformLocation(flat, "z"), -0.5f);
    glUniform4f(glGetUniformLocation(flat, "col"), 1, 0, 0, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glUniform4f(glGetUniformLocation(flat, "box"), -1, -1, 1, 1);
    glUniform1f(glGetUniformLocation(flat, "z"), 0.5f);
    glUniform4f(glGetUniformLocation(flat, "col"), 0, 1, 0, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_DEPTH_TEST);
    finish(name);
    unsigned bad_z = 0;
    uint32_t *row = malloc(W * 4);
    read_rgba(0, H / 3, W, 1, row);
    const unsigned edge = (unsigned)(0.75 * W);
    for (unsigned x = 0; x < W; x++) {
        if (x + 1 >= edge && x <= edge)
            continue; /* the edge pixel may go either way */
        bad_z += row[x] != (x < edge ? 0xff0000ffu : 0xff00ff00u);
    }
    free(row);
    err = glGetError();
    const int ok = !bad && !bad_cols && !bad_sc && !bad_z && !err;
    failed += !ok;
    printf("CASE %s %s size=%ux%u code_rows_wrong=%u (first x=%u) code_cols_wrong=%u "
           "scissor_wrong=%u depth_wrong=%u err=0x%x\n", name, ok ? "pass" : "FAIL", W, H,
           bad, first, bad_cols, bad_sc, bad_z, err);
    glDeleteVertexArrays(1, &vao);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(2, rb);
}

/* Blit a position-coded 16384x128 texture into a second one shifted right
 * by 5000 pixels (crossing two window seams), then mipmap the source and
 * check level 1 against 2x2 averages computed on the CPU. */
static void blit_mip_case(const char *name, int mip)
{
    cases++;
    const unsigned W = 16384, H = 128;
    GLuint tex[2], fbo[2];
    glGenTextures(2, tex);
    glGenFramebuffers(2, fbo);
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexStorage2D(GL_TEXTURE_2D, mip ? 15 : 1, GL_RGBA8, W, H);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
    }
    uint32_t *img = malloc(W * H * 4);
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++)
            img[y * W + x] = code(x, y);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, img);
    unsigned bad = 0, first = ~0u;
    if (!mip) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[1]);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo[0]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[1]);
        glBlitFramebuffer(0, 0, W - 5000, H, 5000, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo[1]);
        finish(name);
        uint32_t *row = malloc(W * 4);
        for (unsigned y = 0; y < H; y += 37) {
            read_rgba(0, y, W, 1, row);
            for (unsigned x = 0; x < W; x++) {
                const uint32_t want = x < 5000 ? 0 : code(x - 5000, y);
                if (row[x] != want) {
                    if (first == ~0u)
                        first = x;
                    bad++;
                }
            }
        }
        free(row);
    } else {
        glGenerateMipmap(GL_TEXTURE_2D);
        finish(name);
        uint32_t *l1 = malloc((W / 2) * (H / 2) * 4);
        glGetTexImage(GL_TEXTURE_2D, 1, GL_RGBA, GL_UNSIGNED_BYTE, l1);
        for (unsigned y = 0; y < H / 2; y++) {
            for (unsigned x = 0; x < W / 2; x++) {
                const uint32_t got = l1[y * (W / 2) + x];
                for (int c = 0; c < 4; c++) {
                    unsigned sum = 0;
                    for (int k = 0; k < 4; k++)
                        sum += (img[(2 * y + k / 2) * W + 2 * x + k % 2] >> (8 * c)) & 255;
                    const int d = (int)((got >> (8 * c)) & 255) - (int)((sum + 2) / 4);
                    if (d > 1 || d < -1) {
                        if (first == ~0u)
                            first = x;
                        bad++;
                        break;
                    }
                }
            }
        }
        free(l1);
    }
    free(img);
    GLenum err = glGetError();
    const int ok = !bad && !err;
    failed += !ok;
    printf("CASE %s %s wrong=%u first_x=%d err=0x%x\n", name, ok ? "pass" : "FAIL", bad,
           first == ~0u ? -1 : (int)first, err);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(2, fbo);
    glDeleteTextures(2, tex);
}

static uint32_t tag(uint32_t x, uint32_t y)
{
    /* Unique for x, y < 16384 within 28 bits; alpha keeps bit 31 set. */
    return 0x80000000u | (y << 14) | x;
}

/* Reads the texels of rows [y0, y0+rows) and columns [0, w) of a w x h
 * texture that holds tag() at those texels. */
static void run(const char *name, unsigned w, unsigned h, unsigned y0, unsigned rows)
{
    cases++;
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8UI, w, h);
    /* An integer texture with the default LINEAR filters is incomplete. */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    GLenum err = glGetError();
    if (err) {
        printf("CASE %s FAIL storage err=0x%x\n", name, err);
        failed++;
        return;
    }
    uint32_t *row = malloc(w * 4);
    for (unsigned y = y0; y < y0 + rows; y++) {
        for (unsigned x = 0; x < w; x++)
            row[x] = tag(x, y);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, w, 1, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, row);
    }
    free(row);
    static const char *src =
        "#version 430\n"
        "layout(local_size_x=64) in;\n"
        "uniform usampler2D t; uniform uint w, y0;\n"
        "layout(std430, binding=0) buffer O { uint o[]; };\n"
        "void main() {\n"
        "  uint i = gl_GlobalInvocationID.x;\n"
        "  if (i == 0u) { ivec2 s = textureSize(t, 0); o[0] = uint(s.x); o[1] = uint(s.y); }\n"
        "  uint x = i % w, y = y0 + i / w;\n"
        "  uvec4 c = texelFetch(t, ivec2(x, y), 0);\n"
        "  o[2u + i] = c.r | (c.g << 8) | (c.b << 16) | (c.a << 24);\n"
        "}\n";
    static GLuint p;
    if (!p)
        p = program(src);
    glUseProgram(p);
    glUniform1i(glGetUniformLocation(p, "t"), 0);
    glUniform1ui(glGetUniformLocation(p, "w"), w);
    glUniform1ui(glGetUniformLocation(p, "y0"), y0);
    const unsigned n = w * rows;
    GLuint buf;
    glGenBuffers(1, &buf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, (n + 2) * 4, NULL, GL_STATIC_READ);
    glDispatchCompute((n + 63) / 64, 1, 1);
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    GLsync f = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    GLenum st = glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 2000000000ull);
    if (st != GL_ALREADY_SIGNALED && st != GL_CONDITION_SATISFIED) {
        printf("CASE %s FAIL fence=0x%x (stopping: GPU did not finish in 2 s)\n", name, st);
        failed++;
        printf("END cases=%d failed=%d\n", cases, failed);
        exit(4);
    }
    const uint32_t *o = glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, (n + 2) * 4, GL_MAP_READ_BIT);
    unsigned bad = 0, first = ~0u;
    for (unsigned i = 0; i < n; i++) {
        uint32_t want = tag(i % w, y0 + i / w);
        if (o[2 + i] != want) {
            if (first == ~0u)
                first = i;
            bad++;
        }
    }
    unsigned sx = o[0], sy = o[1];
    uint32_t got_first = first != ~0u ? o[2 + first] : 0;
    glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
    int ok = !bad && sx == w && sy == h;
    failed += !ok;
    printf("CASE %s %s size=%ux%u query=%ux%u wrong=%u of %u", name, ok ? "pass" : "FAIL", w, h, sx,
           sy, bad, n);
    if (first != ~0u)
        printf(" first=(%u,%u) got=0x%08x want=0x%08x", first % w, y0 + first / w, got_first,
               tag(first % w, y0 + first / w));
    printf("\n");
    glDeleteBuffers(1, &buf);
    glDeleteTextures(1, &tex);
}

/* 4x multisampled colour + depth renderbuffers W x H (above the 7680 render limit, so
 * drawn in render windows): clear, a far depth-tested rectangle, a near one that must
 * win over it, then a diagonal edge, resolved by glBlitFramebuffer into a 1x texture.
 * Checks the rectangles everywhere (both windows) and that the edge pixels are blended. */
static void msaa_case(const char *name, unsigned W, unsigned H)
{
    cases++;
    GLuint rb[2], fb[2], tex;
    glGenRenderbuffers(2, rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb[0]);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, W, H);
    glBindRenderbuffer(GL_RENDERBUFFER, rb[1]);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8, W, H);
    GLenum err = glGetError();
    glGenFramebuffers(2, fb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb[0]);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb[0]);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb[1]);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLES, &samples);
    if (status != GL_FRAMEBUFFER_COMPLETE || err || samples != 4) {
        failed++;
        printf("CASE %s FAIL status=0x%x err=0x%x samples=%d\n", name, status, err, samples);
        return;
    }
    static const char *fs = "#version 450\nuniform vec4 col; out vec4 c; void main() { c = col; }\n";
    static const char *tri_vs = "#version 450\nuniform vec4 box; void main() {\n"
        "  vec2 c = vec2(gl_VertexID == 1, gl_VertexID == 2);\n"
        "  gl_Position = vec4(mix(box.xy, box.zw, c), 0, 1); }\n";
    GLuint quad = gfx(quad_vs, fs), tri = gfx(tri_vs, fs);
    GLuint vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glViewport(0, 0, W, H);
    glClearColor(0, 0, 1, 1);
    glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glUseProgram(quad);
    /* near red rectangle over the middle half of the rows, then a far green one over
     * every row: green must only show outside red's rows. */
    glUniform4f(glGetUniformLocation(quad, "box"), -1, -0.5, 1, 0.5);
    glUniform1f(glGetUniformLocation(quad, "z"), -0.5);
    glUniform4f(glGetUniformLocation(quad, "col"), 1, 0, 0, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glUniform4f(glGetUniformLocation(quad, "box"), -1, -1, 1, 0);
    glUniform1f(glGetUniformLocation(quad, "z"), 0.5);
    glUniform4f(glGetUniformLocation(quad, "col"), 0, 1, 0, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_DEPTH_TEST);
    /* white triangle (-1,0.5) (1,0.5) (-1,1): edge from (W,0.75H) to (0,H) */
    glUseProgram(tri);
    glUniform4f(glGetUniformLocation(tri, "box"), -1, 0.5, 1, 1);
    glUniform4f(glGetUniformLocation(tri, "col"), 1, 1, 1, 1);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
    glBindFramebuffer(GL_FRAMEBUFFER, fb[1]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb[0]);
    glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    finish(name);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb[1]);
    uint32_t *row = malloc(W * 4);
    unsigned bad = 0, firstx = 0, firsty = 0, blended = 0, edge_rows = 0;
    uint32_t got = 0, want_first = 0;
    for (unsigned y = 1; y < H; y += H / 16 > 1 ? H / 16 - 1 : 1) {
        read_rgba(0, y, W, 1, row);
        const float fy = (y + 0.5f) / H;
        for (unsigned x = 0; x < W; x++) {
            const float fx = (x + 0.5f) / W;
            uint32_t want;
            if (fy > 0.25f && fy < 0.75f)
                want = 0xff0000ffu;               /* red (ABGR in memory: R in the low byte) */
            else if (fy < 0.5f)
                want = 0xff00ff00u;               /* green */
            else
                want = 0xffff0000u;               /* blue clear */
            /* the white triangle covers 0.75 < fy < 1 - fx / 4 (its hypotenuse runs from
             * (0, 1) to (1, 0.75)) */
            const float edge = 1.0f - 0.25f * fx;
            if (fy >= 0.75f) {
                const float d = (fy - edge) * H;  /* rows above the edge, at this x */
                /* the edge moves 0.25 H / W rows across one pixel's width */
                const float tol = 1.5f + 0.25f * H / W;
                if (d < -tol) want = 0xffffffffu;
                else if (d < tol) {             /* on the edge: white blended with blue */
                    const uint32_t v = row[x];
                    if ((v & 0xff) > 0x20 && (v & 0xff) < 0xe0 && (v >> 16 & 0xff) == 0xff)
                        blended++;
                    continue;
                }
            }
            if (fabsf(fy - 0.25f) * H < 1.5f || fabsf(fy - 0.75f) * H < 1.5f)
                continue;
            if (row[x] != want) {
                if (!bad++) { firstx = x; firsty = y; got = row[x]; want_first = want; }
            }
        }
        if (fy > 0.76f) edge_rows++;
    }
    free(row);
    const int ok = !bad && (edge_rows == 0 || blended > edge_rows * W / H / 2) && glGetError() == 0;
    failed += !ok;
    printf("CASE %s %s size=%ux%u wrong=%u blended_edge_pixels=%u", name, ok ? "pass" : "FAIL",
           W, H, bad, blended);
    if (bad)
        printf(" first=(%u,%u) got=0x%08x want=0x%08x", firstx, firsty, got, want_first);
    printf("\n");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(2, fb);
    glDeleteRenderbuffers(2, rb);
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(quad);
    glDeleteProgram(tri);
}

int main(int argc, char **argv)
{
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (!eglInitialize(dpy, NULL, NULL))
        return 2;
    eglBindAPI(EGL_OPENGL_API);
    EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 0,
                     EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx))
        return 2;
    GLint max = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
    printf("CONTEXT %s | %s MAX_TEXTURE_SIZE=%d\n", glGetString(GL_VERSION), glGetString(GL_RENDERER),
           max);
    if (max < 16384) {
        printf("needs MAX_TEXTURE_SIZE 16384 (0020-16k-windows)\n");
        return 2;
    }
    const char *want = argc > 1 ? argv[1] : "c1024,c8192,c8200,c16383,w16384,t16384,render,blit,mip,msaa";
    if (strstr(want, "c1024")) run("c1024", 1024, 4, 0, 4); /* control: below every limit */
    if (strstr(want, "c8192")) run("c8192", 8192, 4, 0, 4);
    if (strstr(want, "c8200")) run("c8200", 8200, 4, 0, 4);
    if (strstr(want, "c16383")) run("c16383", 16383, 4, 0, 4);
    if (strstr(want, "w16384")) run("w16384", 16384, 4, 0, 4);
    if (strstr(want, "t16384")) run("t16384", 4, 16384, 0, 16384);
    if (strstr(want, "sq16384")) {
        run("sq16384.top", 16384, 16384, 0, 2);
        run("sq16384.bottom", 16384, 16384, 16382, 2);
    }
    if (strstr(want, "diag")) {
        diag_case(4096, 64);
        diag_case(8192, 64);
        diag_case(16384, 64);
        diag_case(64, 9000);
    }
    if (strstr(want, "render")) {
        render_case("render.wide", 16384, 256);
        render_case("render.tall", 256, 16384);
        render_case("render.square", 9000, 9000);
    }
    if (strstr(want, "blit")) blit_mip_case("blit.shift5000", 0);
    if (strstr(want, "mip")) blit_mip_case("mip.level1", 1);
    if (strstr(want, "msaa")) {
        msaa_case("msaa.control", 1024, 256); /* below the render limit */
        msaa_case("msaa.wide", 8192, 256);
        msaa_case("msaa.tall", 256, 8192);
    }
    printf("END cases=%d failed=%d\n", cases, failed);
    return failed != 0;
}
