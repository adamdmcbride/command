# Move 0061's new logic out of the C files into st_astc_hdr.cpp (R-0663: new driver code is
# C++). Runs on the tree right after astc_shadow.py. The C files keep only their hooks.
import sys, re
root = sys.argv[1] + '/src/mesa/'
def rd(p): return open(root + p).read()
def wr(p, s): open(root + p, 'w').write(s)
def cut(s, start, end_marker):
    i = s.index(start); j = s.index(end_marker, i) + len(end_marker)
    return s[:i] + s[j:], s[i:j]

T = 'state_tracker/st_texture.c'
s = rd(T)
for inc in ['#include "main/errors.h"\n', '#include "main/teximage.h"\n',
            '#include "util/texcompress_astc_full.h"\n']:
    assert s.count(inc) == 1; s = s.replace(inc, '', 1)
i = s.index('/** The LDR resource format that holds the blocks')
j = s.index('st_astc_shadow_validate(struct st_context *st,')
j = s.index('\n}\n', j) + 3
body = s[i:j]; s = s[:i] + s[j:]
wr(T, s)

C = 'state_tracker/st_cb_texture.c'
s = rd(C)
s, up = cut(s, '/** Does the uploaded data (user memory or PBO) hold an HDR ASTC block? */\nstatic bool\nastc_upload_has_hdr(', '\n}\n')
assert s.count('astc_upload_has_hdr(') == 1
s = s.replace('astc_upload_has_hdr(', 'st_astc_upload_has_hdr(')
wr(C, s)
up = up.replace('static bool\nastc_upload_has_hdr(', 'bool\nst_astc_upload_has_hdr(')

K = 'state_tracker/st_cb_copyimage.c'
s = rd(K)
i = s.rindex('/**', 0, s.index('static bool\ncopy_may_bring_hdr('))
j = s.index('\n}\n', i) + 3
cp = s[i:j]; s = s[:i] + s[j:]
s = s.replace('copy_may_bring_hdr(', 'st_astc_copy_may_bring_hdr(')
wr(K, s)
cp = cp.replace('static bool\ncopy_may_bring_hdr(', 'bool\nst_astc_copy_may_bring_hdr(')

H = 'state_tracker/st_texture.h'
s = rd(H)
old = '''void
st_astc_shadow_validate(struct st_context *st,'''
assert s.count(old) == 1
s = s.replace(old, '''bool
st_astc_upload_has_hdr(struct gl_context *ctx, GLuint dims,
                       struct gl_texture_image *texImage,
                       GLsizei w, GLsizei h, GLsizei d,
                       size_t imageSize, const void *data);

bool
st_astc_copy_may_bring_hdr(const struct gl_texture_image *src);

''' + old)
wr(H, s)

# C++ adjustments: void * results need casts.
body = body.replace('const uint8_t *map =\n         pipe_texture_map(', 'const uint8_t *map = (const uint8_t *)\n         pipe_texture_map(')
body = body.replace('const uint8_t *src =\n      pipe_texture_map(', 'const uint8_t *src = (const uint8_t *)\n      pipe_texture_map(')
body = body.replace('uint8_t *dst =\n      pipe_texture_map(', 'uint8_t *dst = (uint8_t *)\n      pipe_texture_map(')
body = body.replace('switch ((enum pipe_format)format)', 'switch ((int)format)')
cxx = '''/*
 * Copyright 2026 Command contributors
 * SPDX-License-Identifier: MIT
 *
 * KHR_texture_compression_astc_hdr on drivers that sample only LDR ASTC: the
 * RGBA16F decode that linear sampling of HDR data reads (see struct
 * st_astc_shadow in st_texture.h). C++ (Command: new driver code is C++ or
 * Rust); the C files of st call it through st_texture.h.
 */

#include "main/errors.h"
#include "main/formats.h"
#include "main/glformats.h"
#include "main/mtypes.h"
#include "main/teximage.h"
#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "util/compiler.h"
#include "util/format/u_format.h"
#include "util/macros.h"
#include "util/simple_mtx.h"
#include "util/u_atomic.h"
#include "util/u_inlines.h"
#include "util/u_memory.h"
#include "util/u_sampler.h"
#include "util/texcompress_astc_full.h"
#include "st_context.h"
#include "st_format.h"

/* These headers have no C++ guards of their own. */
extern "C" {
#include "main/pbo.h"
#include "main/texstore.h"
#include "st_sampler_view.h"
#include "st_texture.h"
}

''' + body + '\n' + up + '\n' + cp
wr('state_tracker/st_astc_hdr.cpp', cxx)

M = 'meson.build'
s = rd(M)
old = "  'state_tracker/st_texture.c',\n"
assert s.count(old) == 1
s = s.replace(old, old + "  'state_tracker/st_astc_hdr.cpp',\n")
wr(M, s)
print('cxx61 ok')
