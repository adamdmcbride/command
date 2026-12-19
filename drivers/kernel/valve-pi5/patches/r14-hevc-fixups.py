# Port-time edits for Pi's HEVC decoder against Valve 7.2: usage r14-hevc-fixups.py <tree root containing the copied files>
import sys, re
B = sys.argv[1]
d = B + '/drivers/media/platform/raspberrypi/hevc_dec/'
rd = lambda f: open(f).read()
def sub(f, a, b):
    s = rd(f); assert s.count(a) == 1, (f, a, s.count(a)); open(f, 'w').write(s.replace(a, b))
# Pi pixel formats (128-pixel wide column layouts) used by the decoder
sub(B + '/include/uapi/linux/videodev2.h', "#define V4L2_PIX_FMT_NV12M_8L128 ",
"""#define V4L2_PIX_FMT_NV12_COL128 v4l2_fourcc('N', 'C', '1', '2') /* 12  Y/CbCr 4:2:0 128 pixel wide column */
#define V4L2_PIX_FMT_NV12_10_COL128 v4l2_fourcc('N', 'C', '3', '0') /* 10-bit Y/CbCr 4:2:0 128 pixel wide column */
#define V4L2_PIX_FMT_NV12MT_COL128 v4l2_fourcc('N', 'c', '1', '2') /* 12  Y/CbCr 4:2:0 128 pixel wide column, multiplane */
#define V4L2_PIX_FMT_NV12MT_10_COL128 v4l2_fourcc('N', 'c', '3', '0') /* 10-bit Y/CbCr 4:2:0 128 pixel wide column, multiplane */
#define V4L2_PIX_FMT_NV12M_8L128 """)
sub(B + '/drivers/media/v4l2-core/v4l2-ioctl.c', '\tcase V4L2_PIX_FMT_NV12_8L128:',
'''\tcase V4L2_PIX_FMT_NV12_COL128: descr = "Y/CbCr 4:2:0 (128b cols)"; break;
\tcase V4L2_PIX_FMT_NV12_10_COL128: descr = "10-bit Y/CbCr 4:2:0 (128b cols)"; break;
\tcase V4L2_PIX_FMT_NV12MT_COL128: descr = "Y/CbCr 4:2:0 (128b cols)"; break;
\tcase V4L2_PIX_FMT_NV12MT_10_COL128: descr = "10-bit Y/CbCr 4:2:0 (128b cols)"; break;
\tcase V4L2_PIX_FMT_NV12_8L128:''')
# 7.2 mem2mem: no copy_frame_flags argument, and no vb2 wait_prepare/wait_finish ops
sub(d + 'hevc_d_h265.c', '\tv4l2_m2m_buf_copy_metadata(run.src, run.dst, true);',
'''\tv4l2_m2m_buf_copy_metadata(run.src, run.dst);
\trun.dst->flags &= ~(V4L2_BUF_FLAG_KEYFRAME | V4L2_BUF_FLAG_PFRAME | V4L2_BUF_FLAG_BFRAME);
\trun.dst->flags |= run.src->flags & (V4L2_BUF_FLAG_KEYFRAME | V4L2_BUF_FLAG_PFRAME | V4L2_BUF_FLAG_BFRAME);''')
s = rd(d + 'hevc_d_video.c')
s = re.sub(r'\t\.wait_prepare\s*=\s*vb2_ops_wait_prepare,\n', '', s)
s = re.sub(r'\t\.wait_finish\s*=\s*vb2_ops_wait_finish,\n', '', s)
open(d + 'hevc_d_video.c', 'w').write(s)
