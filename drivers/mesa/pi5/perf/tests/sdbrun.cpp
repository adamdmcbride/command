// sdbrun: compile and link every .shader_test file given (as written by MESA_SHADER_CAPTURE_PATH) on the
// current EGL driver, through a surfaceless context. With V3D_DEBUG=shaderdb the V3D compiler prints one
// SHADER-DB line per compiled stage, so two driver builds can be compared shader by shader (instructions,
// threads, spills/fills, max-temps, nops). A minimal stand-in for shader-db's run.c (no epoxy needed).
//   sdbrun FILE.shader_test...      prints "SDB file=... link=ok|fail" per program
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

static PFNGLCREATESHADERPROC CreateShader; static PFNGLSHADERSOURCEPROC ShaderSource; static PFNGLCOMPILESHADERPROC CompileShader;
static PFNGLCREATEPROGRAMPROC CreateProgram; static PFNGLATTACHSHADERPROC AttachShader; static PFNGLLINKPROGRAMPROC LinkProgram;
static PFNGLGETPROGRAMIVPROC GetProgramiv; static PFNGLDELETEPROGRAMPROC DeleteProgram; static PFNGLDELETESHADERPROC DeleteShader;
static PFNGLUSEPROGRAMPROC UseProgram; static PFNGLPROGRAMPARAMETERIPROC ProgramParameteri;

static EGLDisplay dpy;
static std::map<std::string, EGLContext> ctxs;

static EGLContext context(bool es, int major, int minor)
{
	std::string key = std::string(es ? "es" : "gl") + std::to_string(major) + std::to_string(minor);
	auto it = ctxs.find(key); if (it != ctxs.end()) return it->second;
	eglBindAPI(es ? EGL_OPENGL_ES_API : EGL_OPENGL_API);
	EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, major, EGL_CONTEXT_MINOR_VERSION, minor,
		EGL_CONTEXT_OPENGL_PROFILE_MASK, es ? 0 : EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT, EGL_NONE};
	if (es) attr[4] = EGL_NONE;
	EGLContext c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr);
	if (c == EGL_NO_CONTEXT && !es) { attr[5] = EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT; c = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attr); }
	ctxs[key] = c; return c;
}

int main(int argc, char **argv)
{
	dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
	if (!eglInitialize(dpy, nullptr, nullptr)) { std::fprintf(stderr, "eglInitialize failed\n"); return 1; }
#define L(n, t) n = (t)eglGetProcAddress("gl" #n)
	L(CreateShader, PFNGLCREATESHADERPROC); L(ShaderSource, PFNGLSHADERSOURCEPROC); L(CompileShader, PFNGLCOMPILESHADERPROC);
	L(CreateProgram, PFNGLCREATEPROGRAMPROC); L(AttachShader, PFNGLATTACHSHADERPROC); L(LinkProgram, PFNGLLINKPROGRAMPROC);
	L(GetProgramiv, PFNGLGETPROGRAMIVPROC); L(DeleteProgram, PFNGLDELETEPROGRAMPROC); L(DeleteShader, PFNGLDELETESHADERPROC);
	L(UseProgram, PFNGLUSEPROGRAMPROC); L(ProgramParameteri, PFNGLPROGRAMPARAMETERIPROC);
	int ok = 0, bad = 0;
	for (int a = 1; a < argc; a++) {
		std::ifstream f(argv[a]); std::stringstream ss; ss << f.rdbuf(); std::string text = ss.str();
		bool es = false; int ver = 330; bool sso = false;
		std::vector<std::pair<GLenum, std::string>> stages; GLenum cur = 0; std::string body;
		std::istringstream in(text); std::string line;
		auto flush = [&]() { if (cur) stages.push_back({cur, body}); body.clear(); };
		while (std::getline(in, line)) {
			if (!line.empty() && line[0] == '[') {
				flush(); cur = 0;
				if (line.find("[vertex shader") == 0) cur = GL_VERTEX_SHADER;
				else if (line.find("[fragment shader") == 0) cur = GL_FRAGMENT_SHADER;
				else if (line.find("[geometry shader") == 0) cur = GL_GEOMETRY_SHADER;
				else if (line.find("[tessellation control shader") == 0) cur = GL_TESS_CONTROL_SHADER;
				else if (line.find("[tessellation evaluation shader") == 0) cur = GL_TESS_EVALUATION_SHADER;
				else if (line.find("[compute shader") == 0) cur = GL_COMPUTE_SHADER;
				continue;
			}
			if (cur) { body += line; body += '\n'; continue; }
			if (line.find("GLSL ES >=") != std::string::npos) { es = true; ver = int(atof(line.substr(line.find(">=") + 2).c_str()) * 100 + 0.5); }
			else if (line.find("GLSL >=") != std::string::npos) ver = int(atof(line.substr(line.find(">=") + 2).c_str()) * 100 + 0.5);
			else if (line.find("SSO ENABLED") != std::string::npos) sso = true;
		}
		flush();
		int major = es ? (ver >= 320 ? 3 : ver >= 310 ? 3 : ver >= 300 ? 3 : 2) : (ver >= 400 ? 4 : 3);
		int minor = es ? (ver >= 320 ? 2 : ver >= 310 ? 1 : 0) : (ver >= 400 ? 0 : 3);
		EGLContext c = context(es, major, minor);
		if (c == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { std::printf("SDB file=%s link=nocontext\n", argv[a]); bad++; continue; }
		GLuint p = CreateProgram(); std::vector<GLuint> sh;
		if (sso && ProgramParameteri) ProgramParameteri(p, GL_PROGRAM_SEPARABLE, GL_TRUE);
		for (auto &s : stages) { GLuint o = CreateShader(s.first); const char *src = s.second.c_str(); ShaderSource(o, 1, &src, nullptr); CompileShader(o); AttachShader(p, o); sh.push_back(o); }
		LinkProgram(p); GLint st = 0; GetProgramiv(p, GL_LINK_STATUS, &st);
		if (st) UseProgram(p);   // forces the driver's first variant compile for most stages
		std::printf("SDB file=%s link=%s\n", argv[a], st ? "ok" : "fail"); std::fflush(stdout);
		(st ? ok : bad)++;
		UseProgram(0); for (GLuint o : sh) DeleteShader(o); DeleteProgram(p);
	}
	std::printf("SDB_DONE ok=%d bad=%d\n", ok, bad);
	return 0;
}
