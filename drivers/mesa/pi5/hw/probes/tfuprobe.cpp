// SPDX-License-Identifier: MIT
// Pi 5 hw lane: TFU SAND128 -> raster probe (audit row 16, VA-API GetImage).
// Upstream Mesa only detiles SAND into tiled (LT/UIF) images. This probe asks
// whether the 7.1 TFU also writes a *raster* destination, which is what
// vaGetImage needs (NV12 or P010 with a plain pitch).
//
// For 8-bit (NV12) and 10-bit (P030 -> P010), it fills a SAND128 luma and
// chroma plane with a known pattern, runs the TFU to a raster BO, checks
// every sample, and times:
//   cpu: CPU detile, SAND BO -> malloc'd image (what va/sand128.patch does)
//   tfu: TFU to a raster BO, then memcpy of that BO -> malloc'd image
// Usage: tfuprobe [W H iters]   (default 3840 2160 20)
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <xf86drm.h>
extern "C" {
#include "v3d_drm.h"
}

#define TFU_ICFG_OTYPE_SHIFT 16
#define TFU_ICFG_IFORMAT_SHIFT 23
#define TFU_ICFG_FORMAT_SAND 1
#define TFU_ICFG_SVSWIZ_SHIFT 28
#define TFU_ICFG_SVTWID_SHIFT 26
#define TFU_ICFG_ICFMT_SHIFT 8
#define TFU_ICFMT_8BIT 1
#define TFU_ICFMT_101010_2 3
#define TFU_IOC_FORMAT_SHIFT 12
#define TFU_IOC_STRIDE_SHIFT 16
#define TEX_R8 0
#define TEX_RG8 2
#define TEX_RG10X6 117
#define TEX_R10X6 118

static int fd;
struct bo { uint32_t handle, offset, size; uint8_t *map; };

static struct bo bo_new(uint32_t size)
{
	struct bo b = {};
	struct drm_v3d_create_bo c = { .size = size };
	if (drmIoctl(fd, DRM_IOCTL_V3D_CREATE_BO, &c)) { perror("create_bo"); exit(2); }
	struct drm_v3d_mmap_bo m = { .handle = c.handle };
	if (drmIoctl(fd, DRM_IOCTL_V3D_MMAP_BO, &m)) { perror("mmap_bo"); exit(2); }
	b.map = (uint8_t *)mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, m.offset);
	if (b.map == MAP_FAILED) { perror("mmap"); exit(2); }
	b.handle = c.handle; b.offset = c.offset; b.size = size;
	return b;
}

static double now_ms(void)
{
	struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* SAND128: 128-byte columns, each CH rows tall, columns CH*128 bytes apart. */
static inline size_t sand_off(uint32_t xb, uint32_t y, uint32_t ch)
{
	return (size_t)(xb / 128) * 128 * ch + (size_t)y * 128 + xb % 128;
}

static uint32_t syncobj;

static int tfu(struct bo *dst, struct bo *src, uint32_t ch, uint32_t w, uint32_t h,
	       uint32_t otype, uint32_t icfmt, uint32_t stride_px)
{
	struct drm_v3d_submit_tfu t = {
		.iia = src->offset, .iis = ch, .ioa = dst->offset,
		.ios = (h << 16) | w,
		.bo_handles = { dst->handle, src->handle },
		.out_sync = syncobj,
	};
	t.icfg = (15u << TFU_ICFG_SVSWIZ_SHIFT) | (0u << TFU_ICFG_SVTWID_SHIFT) |
		 (TFU_ICFG_FORMAT_SAND << TFU_ICFG_IFORMAT_SHIFT) |
		 (otype << TFU_ICFG_OTYPE_SHIFT) | (icfmt << TFU_ICFG_ICFMT_SHIFT);
	t.v71.ioc = (0u << TFU_IOC_FORMAT_SHIFT) | (stride_px << TFU_IOC_STRIDE_SHIFT);
	if (drmIoctl(fd, DRM_IOCTL_V3D_SUBMIT_TFU, &t)) { perror("submit_tfu"); return -1; }
	return 0;
}

static void wait_done(void)
{
	if (drmSyncobjWait(fd, &syncobj, 1, INT64_MAX, DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, NULL))
		perror("syncobj_wait");
}

static uint8_t pat8(uint32_t x, uint32_t y, uint32_t c) { return (uint8_t)(x * 7 + y * 13 + c * 101 + (x >> 5) * (y >> 3)); }
static uint16_t pat10(uint32_t x, uint32_t y, uint32_t c) { return (uint16_t)((x * 7 + y * 13 + c * 301 + (x >> 4) * (y >> 2)) & 1023); }

int main(int argc, char **argv)
{
	uint32_t W = argc > 1 ? atoi(argv[1]) : 3840, H = argc > 2 ? atoi(argv[2]) : 2160;
	int iters = argc > 3 ? atoi(argv[3]) : 20;
	fd = open("/dev/dri/renderD128", O_RDWR);
	if (fd < 0) { perror("renderD128"); return 2; }
	drmVersionPtr v = drmGetVersion(fd);
	if (!v || strcmp(v->name, "v3d")) { fprintf(stderr, "renderD128 is %s, not v3d\n", v ? v->name : "?"); return 2; }
	if (drmSyncobjCreate(fd, 0, &syncobj)) { perror("syncobj"); return 2; }
	const uint32_t CH = (H + 7) & ~7u, CHc = ((H / 2) + 7) & ~7u;
	int fails = 0;

	for (int depth = 8; depth <= 10; depth += 2) {
		/* bytes per SAND row of the luma plane; P030 packs 96 samples per 128 bytes */
		uint32_t lw_bytes = depth == 8 ? W : (W + 95) / 96 * 128;
		uint32_t cw_bytes = depth == 8 ? W : (W / 2 + 95) / 96 * 128 * 2 / 2; /* chroma: W/2 pairs */
		if (depth == 10) cw_bytes = ((W / 2) * 2 + 95) / 96 * 128; /* interleaved Cb,Cr samples */
		uint32_t lcols = (lw_bytes + 127) / 128, ccols = (cw_bytes + 127) / 128;
		struct bo sl = bo_new(lcols * 128 * CH), sc = bo_new(ccols * 128 * CHc);
		uint32_t opx = depth == 8 ? 1 : 2;
		struct bo dl = bo_new(W * H * opx), dc = bo_new(W * (H / 2) * opx);
		/* fill SAND in cached memory, then copy into the (write-combined) BOs */
		uint8_t *Ls = (uint8_t *)calloc(1, sl.size), *Cs = (uint8_t *)calloc(1, sc.size);
		for (uint32_t y = 0; y < H; y++)
			for (uint32_t x = 0; x < W; x++) {
				if (depth == 8) Ls[sand_off(x, y, CH)] = pat8(x, y, 0);
				else {
					uint32_t xb = (x / 3) * 4; uint32_t *wd = (uint32_t *)&Ls[sand_off(xb, y, CH)];
					uint32_t sh = (x % 3) * 10; *wd = (*wd & ~(1023u << sh)) | ((uint32_t)pat10(x, y, 0) << sh);
				}
			}
		for (uint32_t y = 0; y < H / 2; y++)
			for (uint32_t s = 0; s < W; s++) { /* s = interleaved chroma sample index (Cb,Cr,...) */
				if (depth == 8) Cs[sand_off(s, y, CHc)] = pat8(s, y, 1);
				else {
					uint32_t xb = (s / 3) * 4; uint32_t *wd = (uint32_t *)&Cs[sand_off(xb, y, CHc)];
					uint32_t sh = (s % 3) * 10; *wd = (*wd & ~(1023u << sh)) | ((uint32_t)pat10(s, y, 1) << sh);
				}
			}
		memcpy(sl.map, Ls, sl.size); memcpy(sc.map, Cs, sc.size); free(Ls); free(Cs);
		memset(dl.map, 0xee, dl.size); memset(dc.map, 0xee, dc.size);
		uint32_t ot_l = depth == 8 ? TEX_R8 : TEX_R10X6, ot_c = depth == 8 ? TEX_RG8 : TEX_RG10X6;
		uint32_t icf = depth == 8 ? TFU_ICFMT_8BIT : TFU_ICFMT_101010_2;
		if (tfu(&dl, &sl, CH, W, H, ot_l, icf, W) || tfu(&dc, &sc, CHc, W / 2, H / 2, ot_c, icf, W / 2)) return 3;
		wait_done();
		/* check, from cached copies of the outputs */
		uint8_t *Lo = (uint8_t *)malloc(dl.size), *Co = (uint8_t *)malloc(dc.size);
		memcpy(Lo, dl.map, dl.size); memcpy(Co, dc.map, dc.size);
		uint32_t bad = 0, first = 0; int64_t fx = -1, fy = -1;
		for (uint32_t y = 0; y < H; y++)
			for (uint32_t x = 0; x < W; x++) {
				uint32_t got = depth == 8 ? Lo[y * W + x] : ((uint16_t *)Lo)[y * W + x];
				uint32_t want = depth == 8 ? pat8(x, y, 0) : (uint32_t)pat10(x, y, 0) << 6;
				if (got != want && !bad++) { first = got << 16 | want; fx = x; fy = y; }
			}
		uint32_t badc = 0, firstc = 0; int64_t cx = -1, cy = -1;
		for (uint32_t y = 0; y < H / 2; y++)
			for (uint32_t s = 0; s < W; s++) {
				uint32_t got = depth == 8 ? Co[y * W + s] : ((uint16_t *)Co)[y * W + s];
				uint32_t want = depth == 8 ? pat8(s, y, 1) : (uint32_t)pat10(s, y, 1) << 6;
				if (got != want && !badc++) { firstc = got << 16 | want; cx = s; cy = y; }
			}
		printf("CHECK depth=%d %ux%u luma_bad=%u (first x=%lld y=%lld got/want=%08x) chroma_bad=%u (first s=%lld y=%lld got/want=%08x)\n",
		       depth, W, H, bad, (long long)fx, (long long)fy, first, badc, (long long)cx, (long long)cy, firstc);
		fails += bad + badc; free(Lo); free(Co);
		/* timing: image in cached memory, as vaGetImage delivers it */
		uint8_t *img = (uint8_t *)malloc((size_t)W * H * opx * 3 / 2);
		double t0 = now_ms();
		for (int i = 0; i < iters; i++) {
			if (depth == 8) {
				for (uint32_t y = 0; y < H; y++)
					for (uint32_t c = 0; c < lcols; c++) {
						uint32_t n = c == lcols - 1 ? W - c * 128 : 128;
						memcpy(img + (size_t)y * W + c * 128, sl.map + sand_off(c * 128, y, CH), n);
					}
				for (uint32_t y = 0; y < H / 2; y++)
					for (uint32_t c = 0; c < ccols; c++) {
						uint32_t n = c == ccols - 1 ? W - c * 128 : 128;
						memcpy(img + (size_t)W * H + (size_t)y * W + c * 128, sc.map + sand_off(c * 128, y, CHc), n);
					}
			} else {
				uint16_t *o = (uint16_t *)img;
				for (uint32_t y = 0; y < H; y++) {
					uint32_t row[32];
					for (uint32_t c = 0; c < lcols; c++) {
						memcpy(row, sl.map + sand_off(c * 128, y, CH), 128);
						for (uint32_t k = 0; k < 32; k++) for (uint32_t j = 0; j < 3; j++) {
							uint32_t x = c * 96 + k * 3 + j; if (x < W) o[(size_t)y * W + x] = ((row[k] >> (j * 10)) & 1023) << 6;
						}
					}
				}
				o += (size_t)W * H;
				for (uint32_t y = 0; y < H / 2; y++) {
					uint32_t row[32];
					for (uint32_t c = 0; c < ccols; c++) {
						memcpy(row, sc.map + sand_off(c * 128, y, CHc), 128);
						for (uint32_t k = 0; k < 32; k++) for (uint32_t j = 0; j < 3; j++) {
							uint32_t s = c * 96 + k * 3 + j; if (s < W) o[(size_t)y * W + s] = ((row[k] >> (j * 10)) & 1023) << 6;
						}
					}
				}
			}
		}
		double cpu = (now_ms() - t0) / iters;
		t0 = now_ms();
		double gpu_only = 0;
		for (int i = 0; i < iters; i++) {
			double g0 = now_ms();
			tfu(&dl, &sl, CH, W, H, ot_l, icf, W); tfu(&dc, &sc, CHc, W / 2, H / 2, ot_c, icf, W / 2);
			wait_done();
			gpu_only += now_ms() - g0;
			memcpy(img, dl.map, dl.size); memcpy(img + dl.size, dc.map, dc.size);
		}
		double tf = (now_ms() - t0) / iters;
		printf("TIME depth=%d %ux%u cpu_detile_ms=%.2f tfu_plus_copy_ms=%.2f tfu_only_ms=%.2f iters=%d\n",
		       depth, W, H, cpu, tf, gpu_only / iters, iters);
		free(img);
	}
	printf("RESULT %s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
