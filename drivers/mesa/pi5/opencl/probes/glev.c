// OpenCL lane probe: cl_khr_gl_event, cl_khr_egl_event, cl_khr_egl_image and cl_khr_gl_sharing on the GPU.
// Surfaceless EGL + GLES 3.1 context, OpenCL context shared with it.
//   glev            prints one line per check and "GLEV ALL PASS" / "GLEV FAILED"
// libEGL is opened at run time (dlopen), every other EGL/GL entry comes from eglGetProcAddress,
// so this builds without EGL/GL libraries. Headers: Mesa include/ (EGL, GLES3, KHR).
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <CL/cl_gl.h>
#include <CL/cl_egl.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { int ok_ = (c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) fails++; } while (0)

static PFNEGLGETPROCADDRESSPROC gpa;
#define P(type, name) type name = (type)gpa(#name)

static const char *src =
	"__kernel void inc(__global uint *b) { size_t i = get_global_id(0); b[i] = b[i] * 3u + 1u; }\n"
	"__kernel void rd(__read_only image2d_t im, __global uint *o) {\n"
	"  int x = get_global_id(0), y = get_global_id(1);\n"
	"  float4 c = read_imagef(im, (int2)(x, y));\n"
	"  o[y * get_global_size(0) + x] = (uint)(c.x * 255.0f + 0.5f) | (uint)(c.y * 255.0f + 0.5f) << 8 |\n"
	"                                  (uint)(c.z * 255.0f + 0.5f) << 16 | (uint)(c.w * 255.0f + 0.5f) << 24; }\n"
	"__kernel void wr(__write_only image2d_t im) {\n"
	"  int x = get_global_id(0), y = get_global_id(1);\n"
	"  write_imagef(im, (int2)(x, y), (float4)(x / 255.0f, y / 255.0f, 0.5f, 1.0f)); }\n";

int main(void)
{
	void *egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
	if (!egl) { printf("FAIL no libEGL.so.1\nGLEV FAILED\n"); return 1; }
	gpa = (PFNEGLGETPROCADDRESSPROC)dlsym(egl, "eglGetProcAddress");
	P(PFNEGLGETPLATFORMDISPLAYEXTPROC, eglGetPlatformDisplayEXT);
	P(PFNEGLINITIALIZEPROC, eglInitialize);
	P(PFNEGLBINDAPIPROC, eglBindAPI);
	P(PFNEGLCHOOSECONFIGPROC, eglChooseConfig);
	P(PFNEGLCREATECONTEXTPROC, eglCreateContext);
	P(PFNEGLMAKECURRENTPROC, eglMakeCurrent);
	P(PFNEGLCREATESYNCKHRPROC, eglCreateSyncKHR);
	P(PFNEGLDESTROYSYNCKHRPROC, eglDestroySyncKHR);
	P(PFNGLGENBUFFERSPROC, glGenBuffers);
	P(PFNGLBINDBUFFERPROC, glBindBuffer);
	P(PFNGLBUFFERDATAPROC, glBufferData);
	P(PFNGLMAPBUFFERRANGEPROC, glMapBufferRange);
	P(PFNGLUNMAPBUFFERPROC, glUnmapBuffer);
	P(PFNGLFENCESYNCPROC, glFenceSync);
	P(PFNGLDELETESYNCPROC, glDeleteSync);
	P(PFNGLFINISHPROC, glFinish);
	P(PFNGLGETSTRINGPROC, glGetString);
	P(PFNEGLCREATEIMAGEKHRPROC, eglCreateImageKHR);
	P(PFNEGLDESTROYIMAGEKHRPROC, eglDestroyImageKHR);
	P(PFNGLGENTEXTURESPROC, glGenTextures);
	P(PFNGLBINDTEXTUREPROC, glBindTexture);
	P(PFNGLTEXSTORAGE2DPROC, glTexStorage2D);
	P(PFNGLTEXSUBIMAGE2DPROC, glTexSubImage2D);
	P(PFNGLTEXPARAMETERIPROC, glTexParameteri);
	P(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers);
	P(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer);
	P(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D);
	P(PFNGLREADPIXELSPROC, glReadPixels);

	EGLDisplay dpy = eglGetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
	EGLint maj, min;
	if (!dpy || !eglInitialize(dpy, &maj, &min)) { printf("FAIL EGL init\nGLEV FAILED\n"); return 1; }
	eglBindAPI(EGL_OPENGL_ES_API);
	EGLint cattr[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE };
	EGLConfig cfg; EGLint n = 0;
	eglChooseConfig(dpy, cattr, &cfg, 1, &n);
	EGLint xattr[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE };
	EGLContext gctx = eglCreateContext(dpy, n ? cfg : EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, xattr);
	if (!gctx || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, gctx)) {
		printf("FAIL GLES context\nGLEV FAILED\n"); return 1;
	}
	printf("GL %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));

	cl_platform_id plat; cl_device_id dev; cl_int err;
	clGetPlatformIDs(1, &plat, NULL);
	clGetDeviceIDs(plat, CL_DEVICE_TYPE_GPU, 1, &dev, NULL);
	char ext[8192] = "";
	clGetDeviceInfo(dev, CL_DEVICE_EXTENSIONS, sizeof ext, ext, NULL);
	CHECK(strstr(ext, "cl_khr_gl_event") != NULL, "cl_khr_gl_event reported");
	CHECK(strstr(ext, "cl_khr_egl_event") != NULL, "cl_khr_egl_event reported");
	CHECK(strstr(ext, "cl_khr_gl_sharing") != NULL, "cl_khr_gl_sharing reported");

	cl_context_properties props[] = {
		CL_CONTEXT_PLATFORM, (cl_context_properties)plat,
		CL_GL_CONTEXT_KHR, (cl_context_properties)gctx,
		CL_EGL_DISPLAY_KHR, (cl_context_properties)dpy, 0 };
	cl_context ctx = clCreateContext(props, 1, &dev, NULL, NULL, &err);
	CHECK(err == CL_SUCCESS, "GL-shared CL context (%d)", err);
	if (err) { printf("GLEV FAILED\n"); return 1; }
	cl_command_queue q = clCreateCommandQueueWithProperties(ctx, dev, NULL, &err);

	clCreateEventFromGLsyncKHR_fn mkgl = (clCreateEventFromGLsyncKHR_fn)
		clGetExtensionFunctionAddressForPlatform(plat, "clCreateEventFromGLsyncKHR");
	clCreateEventFromEGLSyncKHR_fn mkegl = (clCreateEventFromEGLSyncKHR_fn)
		clGetExtensionFunctionAddressForPlatform(plat, "clCreateEventFromEGLSyncKHR");
	clCreateFromGLBuffer_fn fromgl = (clCreateFromGLBuffer_fn)
		clGetExtensionFunctionAddressForPlatform(plat, "clCreateFromGLBuffer");
	clEnqueueAcquireGLObjects_fn acq = (clEnqueueAcquireGLObjects_fn)
		clGetExtensionFunctionAddressForPlatform(plat, "clEnqueueAcquireGLObjects");
	clEnqueueReleaseGLObjects_fn rel = (clEnqueueReleaseGLObjects_fn)
		clGetExtensionFunctionAddressForPlatform(plat, "clEnqueueReleaseGLObjects");
	CHECK(mkgl && mkegl && fromgl && acq && rel, "extension entry points");
	if (!(mkgl && mkegl && fromgl && acq && rel)) { printf("GLEV FAILED\n"); return 1; }

	// GL buffer 0..N-1
	enum { N = 4096 };
	static cl_uint init[N];
	for (int i = 0; i < N; i++) init[i] = i;
	GLuint buf; glGenBuffers(1, &buf); glBindBuffer(GL_ARRAY_BUFFER, buf);
	glBufferData(GL_ARRAY_BUFFER, sizeof init, init, GL_DYNAMIC_DRAW);

	// cl_khr_gl_event: a GL fence after the upload
	GLsync gs = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
	cl_event gev = mkgl(ctx, (cl_GLsync)gs, &err);
	CHECK(err == CL_SUCCESS && gev, "clCreateEventFromGLsyncKHR (%d)", err);
	cl_command_type ty = 0;
	if (gev) {
		clGetEventInfo(gev, CL_EVENT_COMMAND_TYPE, sizeof ty, &ty, NULL);
		CHECK(ty == CL_COMMAND_GL_FENCE_SYNC_OBJECT_KHR, "GL event command type 0x%x", (unsigned)ty);
		CHECK(clSetUserEventStatus(gev, CL_COMPLETE) == CL_INVALID_EVENT, "clSetUserEventStatus rejects a GL event");
		CHECK(clWaitForEvents(1, &gev) == CL_SUCCESS, "GL event completes");
		cl_int st = 1; clGetEventInfo(gev, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof st, &st, NULL);
		CHECK(st == CL_COMPLETE, "GL event status CL_COMPLETE (%d)", st);
	}
	cl_event bad = mkgl(ctx, (cl_GLsync)(uintptr_t)0x1234, &err);
	CHECK(!bad && err == CL_INVALID_GL_OBJECT, "bogus GLsync gives CL_INVALID_GL_OBJECT (%d)", err);

	// cl_khr_gl_sharing: acquire (waiting on the GL event), kernel b = 3b+1, release
	cl_mem m = fromgl(ctx, CL_MEM_READ_WRITE, buf, &err);
	CHECK(err == CL_SUCCESS, "clCreateFromGLBuffer (%d)", err);
	cl_program prog = clCreateProgramWithSource(ctx, 1, &src, NULL, &err);
	err = clBuildProgram(prog, 1, &dev, "", NULL, NULL);
	cl_kernel k = clCreateKernel(prog, "inc", &err);
	clSetKernelArg(k, 0, sizeof m, &m);
	size_t gsz = N;
	cl_event aev = NULL;
	err = acq(q, 1, &m, gev ? 1 : 0, gev ? &gev : NULL, &aev);
	CHECK(err == CL_SUCCESS, "acquire with the GL event in the wait list (%d)", err);
	err = clEnqueueNDRangeKernel(q, k, 1, NULL, &gsz, NULL, 0, NULL, NULL);
	err |= rel(q, 1, &m, 0, NULL, NULL);
	err |= clFinish(q);
	CHECK(err == CL_SUCCESS, "kernel + release + finish (%d)", err);
	const cl_uint *p = glMapBufferRange(GL_ARRAY_BUFFER, 0, sizeof init, GL_MAP_READ_BIT);
	int wrong = 0;
	for (int i = 0; p && i < N; i++) wrong += p[i] != (cl_uint)i * 3u + 1u;
	CHECK(p && !wrong, "GL reads the CL result (%d wrong of %d)", p ? wrong : -1, N);
	if (p) glUnmapBuffer(GL_ARRAY_BUFFER);

	// cl_khr_egl_event
	EGLSyncKHR es = eglCreateSyncKHR(dpy, EGL_SYNC_FENCE_KHR, NULL);
	cl_event eev = es ? mkegl(ctx, (CLeglSyncKHR)es, (CLeglDisplayKHR)dpy, &err) : NULL;
	CHECK(eev && err == CL_SUCCESS, "clCreateEventFromEGLSyncKHR (%d)", err);
	if (eev) {
		clGetEventInfo(eev, CL_EVENT_COMMAND_TYPE, sizeof ty, &ty, NULL);
		CHECK(ty == CL_COMMAND_EGL_FENCE_SYNC_OBJECT_KHR, "EGL event command type 0x%x", (unsigned)ty);
		CHECK(clWaitForEvents(1, &eev) == CL_SUCCESS, "EGL event completes");
		cl_event mev;
		err = clEnqueueMarkerWithWaitList(q, 1, &eev, &mev);
		CHECK(err == CL_SUCCESS && clWaitForEvents(1, &mev) == CL_SUCCESS, "EGL event in an enqueue wait list");
	}
	cl_event bad2 = mkegl(ctx, (CLeglSyncKHR)(uintptr_t)0x1234, (CLeglDisplayKHR)dpy, &err);
	CHECK(!bad2 && err == CL_INVALID_EGL_OBJECT_KHR, "bogus EGLSync gives CL_INVALID_EGL_OBJECT_KHR (%d)", err);

	// cl_khr_egl_image: a GL RGBA8 texture as an EGLImage, read and written by kernels
	clCreateFromEGLImageKHR_fn fromegl = (clCreateFromEGLImageKHR_fn)
		clGetExtensionFunctionAddressForPlatform(plat, "clCreateFromEGLImageKHR");
	clEnqueueAcquireEGLObjectsKHR_fn acqe = (clEnqueueAcquireEGLObjectsKHR_fn)
		clGetExtensionFunctionAddressForPlatform(plat, "clEnqueueAcquireEGLObjectsKHR");
	clEnqueueReleaseEGLObjectsKHR_fn rele = (clEnqueueReleaseEGLObjectsKHR_fn)
		clGetExtensionFunctionAddressForPlatform(plat, "clEnqueueReleaseEGLObjectsKHR");
	CHECK(strstr(ext, "cl_khr_egl_image") && fromegl && acqe && rele, "cl_khr_egl_image reported with entry points");
	enum { W = 64, H = 32 };
	static cl_uint px[W * H], got[W * H];
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			px[y * W + x] = x | y << 8 | (x ^ y) << 16 | 0xffu << 24;
	GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
	glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	EGLImageKHR img = eglCreateImageKHR(dpy, gctx, EGL_GL_TEXTURE_2D_KHR,
	                                    (EGLClientBuffer)(uintptr_t)tex, NULL);
	glFinish();
	CHECK(img != EGL_NO_IMAGE_KHR, "eglCreateImageKHR from a GL texture");
	if (fromegl && img) {
		cl_mem im = fromegl(ctx, (CLeglDisplayKHR)dpy, (CLeglImageKHR)img, CL_MEM_READ_WRITE, NULL, &err);
		CHECK(err == CL_SUCCESS && im, "clCreateFromEGLImageKHR (%d)", err);
		if (im) {
			size_t w = 0, h = 0; cl_image_format f = {0};
			clGetImageInfo(im, CL_IMAGE_WIDTH, sizeof w, &w, NULL);
			clGetImageInfo(im, CL_IMAGE_HEIGHT, sizeof h, &h, NULL);
			clGetImageInfo(im, CL_IMAGE_FORMAT, sizeof f, &f, NULL);
			CHECK(w == W && h == H, "EGL image size %zux%zu", w, h);
			CHECK(f.image_channel_order == CL_RGBA && f.image_channel_data_type == CL_UNORM_INT8,
			      "EGL image format 0x%x/0x%x", f.image_channel_order, f.image_channel_data_type);
			cl_mem ob = clCreateBuffer(ctx, CL_MEM_WRITE_ONLY, sizeof got, NULL, &err);
			cl_kernel kr = clCreateKernel(prog, "rd", &err), kw = clCreateKernel(prog, "wr", &err);
			clSetKernelArg(kr, 0, sizeof im, &im); clSetKernelArg(kr, 1, sizeof ob, &ob);
			clSetKernelArg(kw, 0, sizeof im, &im);
			size_t g2[2] = { W, H };
			err = acqe(q, 1, &im, 0, NULL, NULL);
			err |= clEnqueueNDRangeKernel(q, kr, 2, NULL, g2, NULL, 0, NULL, NULL);
			err |= clEnqueueReadBuffer(q, ob, CL_TRUE, 0, sizeof got, got, 0, NULL, NULL);
			int bad1 = 0; for (int i = 0; i < W * H; i++) bad1 += got[i] != px[i];
			CHECK(err == CL_SUCCESS && !bad1, "kernel reads the GL texture through the EGL image (%d wrong)", bad1);
			err = clEnqueueNDRangeKernel(q, kw, 2, NULL, g2, NULL, 0, NULL, NULL);
			err |= rele(q, 1, &im, 0, NULL, NULL);
			err |= clFinish(q);
			GLuint fb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
			glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, got);
			int bad2 = 0;
			for (int y = 0; y < H; y++)
				for (int x = 0; x < W; x++)
					bad2 += got[y * W + x] != ((cl_uint)x | (cl_uint)y << 8 | 128u << 16 | 0xffu << 24);
			CHECK(err == CL_SUCCESS && !bad2, "GL reads what the kernel wrote to the EGL image (%d wrong)", bad2);
			cl_mem notegl = clCreateBuffer(ctx, CL_MEM_READ_WRITE, 64, NULL, &err);
			CHECK(acqe(q, 1, &notegl, 0, NULL, NULL) == CL_INVALID_EGL_OBJECT_KHR,
			      "acquire of a non-EGL object gives CL_INVALID_EGL_OBJECT_KHR");
		}
		cl_mem badim = fromegl(ctx, (CLeglDisplayKHR)dpy, (CLeglImageKHR)(uintptr_t)0x1234, CL_MEM_READ_ONLY, NULL, &err);
		CHECK(!badim && err == CL_INVALID_EGL_OBJECT_KHR, "bogus EGLImage gives CL_INVALID_EGL_OBJECT_KHR (%d)", err);
		eglDestroyImageKHR(dpy, img);
	}

	printf("GLEV %s (%d failed)\n", fails ? "FAILED" : "ALL PASS", fails);
	if (es) eglDestroySyncKHR(dpy, es);
	if (gs) glDeleteSync(gs);
	return fails != 0;
}
