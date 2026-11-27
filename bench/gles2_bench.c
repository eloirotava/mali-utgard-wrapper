// SPDX-License-Identifier: GPL-2.0
/*
 * gles2_bench.c - zero-header-dependency GBM + EGL + GLESv2 GPU benchmark
 * for comparing ARM/Rockchip libmali (mali.ko) vs mainline Mesa Lima (lima.ko)
 * on Mali-400 MP2 (RK3228/RK3229).
 *
 * Uses dlopen() on libgbm.so.1, libEGL.so.1, libGLESv2.so.2 so it cross-compiles
 * with a bare C toolchain and runs identically against both stacks.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ---- Minimal GBM / EGL / GLES2 ABI definitions -------------------- */
struct gbm_device;
struct gbm_surface;
#define GBM_FORMAT_XRGB8888	0x34325258u
#define GBM_FORMAT_ARGB8888	0x34325241u
#define GBM_BO_USE_SCANOUT	(1u << 0)
#define GBM_BO_USE_RENDERING	(1u << 2)

typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLContext;
typedef void *EGLSurface;
typedef unsigned int EGLBoolean;
typedef int32_t EGLint;
typedef unsigned int EGLenum;

#define EGL_NO_DISPLAY			((EGLDisplay)0)
#define EGL_NO_CONTEXT			((EGLContext)0)
#define EGL_NO_SURFACE			((EGLSurface)0)
#define EGL_SURFACE_TYPE		0x3033
#define EGL_WINDOW_BIT			0x0004
#define EGL_RED_SIZE			0x3024
#define EGL_GREEN_SIZE			0x3023
#define EGL_BLUE_SIZE			0x3022
#define EGL_ALPHA_SIZE			0x3021
#define EGL_DEPTH_SIZE			0x3025
#define EGL_RENDERABLE_TYPE		0x3040
#define EGL_OPENGL_ES2_BIT		0x0004
#define EGL_NATIVE_VISUAL_ID		0x302E
#define EGL_NONE			0x3038
#define EGL_CONTEXT_CLIENT_VERSION	0x3098
#define EGL_OPENGL_ES_API		0x30A0
#define EGL_PLATFORM_GBM_KHR		0x31D7

typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef int GLint;
typedef int GLsizei;
typedef unsigned int GLuint;
typedef float GLfloat;
typedef char GLchar;

#define GL_FALSE			0
#define GL_TRIANGLES			0x0004
#define GL_SRC_ALPHA			0x0302
#define GL_ONE_MINUS_SRC_ALPHA		0x0303
#define GL_BLEND			0x0BE2
#define GL_TEXTURE_2D			0x0DE1
#define GL_UNSIGNED_BYTE		0x1401
#define GL_FLOAT			0x1406
#define GL_RGBA				0x1908
#define GL_VENDOR			0x1F00
#define GL_RENDERER			0x1F01
#define GL_VERSION			0x1F02
#define GL_NEAREST			0x2600
#define GL_TEXTURE_MAG_FILTER		0x2800
#define GL_TEXTURE_MIN_FILTER		0x2801
#define GL_CLAMP_TO_EDGE		0x812F
#define GL_TEXTURE_WRAP_S		0x2802
#define GL_TEXTURE_WRAP_T		0x2803
#define GL_COLOR_BUFFER_BIT		0x4000
#define GL_FRAGMENT_SHADER		0x8B30
#define GL_VERTEX_SHADER		0x8B31
#define GL_COMPILE_STATUS		0x8B81
#define GL_LINK_STATUS			0x8B82
#define GL_SHADING_LANGUAGE_VERSION	0x8B8C
#define GL_ARRAY_BUFFER			0x8892
#define GL_STATIC_DRAW			0x88E4
#define GL_FRAMEBUFFER			0x8D40
#define GL_COLOR_ATTACHMENT0		0x8CE0
#define GL_FRAMEBUFFER_COMPLETE		0x8CD5

static double now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

#define LOAD_SYM(lib, name)						\
	do {								\
		p_##name = dlsym(lib, #name);				\
		if (!p_##name) {					\
			fprintf(stderr, "missing symbol %s\n", #name);	\
			return 1;					\
		}							\
	} while (0)

static struct gbm_device *(*p_gbm_create_device)(int);
static void (*p_gbm_device_destroy)(struct gbm_device *);
static struct gbm_surface *(*p_gbm_surface_create)(struct gbm_device *,
						   uint32_t, uint32_t,
						   uint32_t, uint32_t);
static void (*p_gbm_surface_destroy)(struct gbm_surface *);

static EGLDisplay (*p_eglGetDisplay)(void *);
static EGLDisplay (*p_eglGetPlatformDisplayEXT)(EGLenum, void *, const EGLint *);
static EGLBoolean (*p_eglInitialize)(EGLDisplay, EGLint *, EGLint *);
static EGLBoolean (*p_eglBindAPI)(EGLenum);
static EGLBoolean (*p_eglChooseConfig)(EGLDisplay, const EGLint *, EGLConfig *,
				       EGLint, EGLint *);
static EGLBoolean (*p_eglGetConfigAttrib)(EGLDisplay, EGLConfig, EGLint, EGLint *);
static EGLContext (*p_eglCreateContext)(EGLDisplay, EGLConfig, EGLContext,
					const EGLint *);
static EGLSurface (*p_eglCreateWindowSurface)(EGLDisplay, EGLConfig, void *,
					      const EGLint *);
static EGLSurface (*p_eglCreatePbufferSurface)(EGLDisplay, EGLConfig,
					       const EGLint *);
static EGLBoolean (*p_eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface,
				      EGLContext);
static EGLint (*p_eglGetError)(void);

static const unsigned char *(*p_glGetString)(GLenum);
static GLuint (*p_glCreateShader)(GLenum);
static void (*p_glShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
static void (*p_glCompileShader)(GLuint);
static void (*p_glGetShaderiv)(GLuint, GLenum, GLint *);
static void (*p_glGetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
static GLuint (*p_glCreateProgram)(void);
static void (*p_glAttachShader)(GLuint, GLuint);
static void (*p_glBindAttribLocation)(GLuint, GLuint, const GLchar *);
static void (*p_glLinkProgram)(GLuint);
static void (*p_glGetProgramiv)(GLuint, GLenum, GLint *);
static void (*p_glUseProgram)(GLuint);
static GLint (*p_glGetUniformLocation)(GLuint, const GLchar *);
static void (*p_glUniform1f)(GLint, GLfloat);
static void (*p_glUniform2f)(GLint, GLfloat, GLfloat);
static void (*p_glGenFramebuffers)(GLsizei, GLuint *);
static void (*p_glBindFramebuffer)(GLenum, GLuint);
static void (*p_glGenTextures)(GLsizei, GLuint *);
static void (*p_glBindTexture)(GLenum, GLuint);
static void (*p_glTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint,
			      GLenum, GLenum, const void *);
static void (*p_glTexParameteri)(GLenum, GLenum, GLint);
static void (*p_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
static GLenum (*p_glCheckFramebufferStatus)(GLenum);
static void (*p_glViewport)(GLint, GLint, GLsizei, GLsizei);
static void (*p_glClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
static void (*p_glClear)(GLbitfield);
static void (*p_glGenBuffers)(GLsizei, GLuint *);
static void (*p_glBindBuffer)(GLenum, GLuint);
static void (*p_glBufferData)(GLenum, ptrdiff_t, const void *, GLenum);
static void (*p_glEnableVertexAttribArray)(GLuint);
static void (*p_glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean,
				       GLsizei, const void *);
static void (*p_glEnable)(GLenum);
static void (*p_glDisable)(GLenum);
static void (*p_glBlendFunc)(GLenum, GLenum);
static void (*p_glDrawArrays)(GLenum, GLint, GLsizei);
static void (*p_glFinish)(void);
static void (*p_glReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum,
			      void *);

static GLuint build_prog(const char *vs_src, const char *fs_src)
{
	GLint ok = 0;
	char log[512];
	GLuint vs = p_glCreateShader(GL_VERTEX_SHADER);
	GLuint fs = p_glCreateShader(GL_FRAGMENT_SHADER);
	GLuint prg;

	p_glShaderSource(vs, 1, &vs_src, NULL);
	p_glCompileShader(vs);
	p_glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		p_glGetShaderInfoLog(vs, sizeof(log), NULL, log);
		fprintf(stderr, "VS compile failed: %s\n", log);
		exit(2);
	}
	p_glShaderSource(fs, 1, &fs_src, NULL);
	p_glCompileShader(fs);
	p_glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		p_glGetShaderInfoLog(fs, sizeof(log), NULL, log);
		fprintf(stderr, "FS compile failed: %s\n", log);
		exit(2);
	}
	prg = p_glCreateProgram();
	p_glAttachShader(prg, vs);
	p_glAttachShader(prg, fs);
	p_glBindAttribLocation(prg, 0, "aPos");
	p_glLinkProgram(prg);
	p_glGetProgramiv(prg, GL_LINK_STATUS, &ok);
	if (!ok) {
		fprintf(stderr, "Program link failed\n");
		exit(2);
	}
	return prg;
}

int main(int argc, char **argv)
{
	const char *devs[] = {
		argc > 1 ? argv[1] : "/dev/dri/card0",
		"/dev/dri/renderD128",
		"/dev/dri/card1",
		NULL
	};
	void *libgbm = dlopen("libgbm.so.1", RTLD_LAZY | RTLD_GLOBAL);
	void *libegl = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_GLOBAL);
	void *libgl  = dlopen("libGLESv2.so.2", RTLD_LAZY | RTLD_GLOBAL);
	int drm_fd = -1;
	struct gbm_device *gbm = NULL;
	struct gbm_surface *gs = NULL;
	EGLDisplay dpy = EGL_NO_DISPLAY;
	EGLConfig cfgs[32], chosen = NULL;
	EGLint ncfg = 0, maj = 0, min = 0;
	uint32_t chosen_fmt = GBM_FORMAT_XRGB8888;
	const char *opened_dev = NULL;

	if (!libgbm || !libegl || !libgl) {
		fprintf(stderr, "dlopen failed: gbm=%p egl=%p gl=%p (%s)\n",
			libgbm, libegl, libgl, dlerror());
		return 1;
	}

	LOAD_SYM(libgbm, gbm_create_device);
	LOAD_SYM(libgbm, gbm_device_destroy);
	LOAD_SYM(libgbm, gbm_surface_create);
	LOAD_SYM(libgbm, gbm_surface_destroy);

	LOAD_SYM(libegl, eglGetDisplay);
	p_eglGetPlatformDisplayEXT = dlsym(libegl, "eglGetPlatformDisplayEXT");
	LOAD_SYM(libegl, eglInitialize);
	LOAD_SYM(libegl, eglBindAPI);
	LOAD_SYM(libegl, eglChooseConfig);
	LOAD_SYM(libegl, eglGetConfigAttrib);
	LOAD_SYM(libegl, eglCreateContext);
	LOAD_SYM(libegl, eglCreateWindowSurface);
	LOAD_SYM(libegl, eglCreatePbufferSurface);
	LOAD_SYM(libegl, eglMakeCurrent);
	LOAD_SYM(libegl, eglGetError);

	LOAD_SYM(libgl, glGetString);
	LOAD_SYM(libgl, glCreateShader);
	LOAD_SYM(libgl, glShaderSource);
	LOAD_SYM(libgl, glCompileShader);
	LOAD_SYM(libgl, glGetShaderiv);
	LOAD_SYM(libgl, glGetShaderInfoLog);
	LOAD_SYM(libgl, glCreateProgram);
	LOAD_SYM(libgl, glAttachShader);
	LOAD_SYM(libgl, glBindAttribLocation);
	LOAD_SYM(libgl, glLinkProgram);
	LOAD_SYM(libgl, glGetProgramiv);
	LOAD_SYM(libgl, glUseProgram);
	LOAD_SYM(libgl, glGetUniformLocation);
	LOAD_SYM(libgl, glUniform1f);
	LOAD_SYM(libgl, glUniform2f);
	LOAD_SYM(libgl, glGenFramebuffers);
	LOAD_SYM(libgl, glBindFramebuffer);
	LOAD_SYM(libgl, glGenTextures);
	LOAD_SYM(libgl, glBindTexture);
	LOAD_SYM(libgl, glTexImage2D);
	LOAD_SYM(libgl, glTexParameteri);
	LOAD_SYM(libgl, glFramebufferTexture2D);
	LOAD_SYM(libgl, glCheckFramebufferStatus);
	LOAD_SYM(libgl, glViewport);
	LOAD_SYM(libgl, glClearColor);
	LOAD_SYM(libgl, glClear);
	LOAD_SYM(libgl, glGenBuffers);
	LOAD_SYM(libgl, glBindBuffer);
	LOAD_SYM(libgl, glBufferData);
	LOAD_SYM(libgl, glEnableVertexAttribArray);
	LOAD_SYM(libgl, glVertexAttribPointer);
	LOAD_SYM(libgl, glEnable);
	LOAD_SYM(libgl, glDisable);
	LOAD_SYM(libgl, glBlendFunc);
	LOAD_SYM(libgl, glDrawArrays);
	LOAD_SYM(libgl, glFinish);
	LOAD_SYM(libgl, glReadPixels);

	for (int i = 0; devs[i]; i++) {
		drm_fd = open(devs[i], O_RDWR | O_CLOEXEC);
		if (drm_fd < 0)
			continue;
		gbm = p_gbm_create_device(drm_fd);
		if (!gbm) {
			close(drm_fd);
			drm_fd = -1;
			continue;
		}
		if (p_eglGetPlatformDisplayEXT)
			dpy = p_eglGetPlatformDisplayEXT(EGL_PLATFORM_GBM_KHR, gbm, NULL);
		if (dpy == EGL_NO_DISPLAY)
			dpy = p_eglGetDisplay(gbm);
		if (dpy != EGL_NO_DISPLAY && p_eglInitialize(dpy, &maj, &min)) {
			opened_dev = devs[i];
			break;
		}
		p_gbm_device_destroy(gbm);
		gbm = NULL;
		close(drm_fd);
		drm_fd = -1;
	}
	if (!opened_dev) {
		fprintf(stderr, "Failed to initialize GBM+EGL on any /dev/dri node\n");
		return 1;
	}

	p_eglBindAPI(EGL_OPENGL_ES_API);
	const EGLint attribs[] = {
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
		EGL_RED_SIZE, 8,
		EGL_GREEN_SIZE, 8,
		EGL_BLUE_SIZE, 8,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_NONE
	};
	if (!p_eglChooseConfig(dpy, attribs, cfgs, 32, &ncfg) || ncfg < 1) {
		fprintf(stderr, "eglChooseConfig failed (0x%x)\n", p_eglGetError());
		return 1;
	}
	chosen = cfgs[0];
	for (int i = 0; i < ncfg; i++) {
		EGLint vid = 0, rtype = 0, stype = 0, cid = 0;
		p_eglGetConfigAttrib(dpy, cfgs[i], 0x3028 /* CONFIG_ID */, &cid);
		p_eglGetConfigAttrib(dpy, cfgs[i], EGL_NATIVE_VISUAL_ID, &vid);
		p_eglGetConfigAttrib(dpy, cfgs[i], EGL_RENDERABLE_TYPE, &rtype);
		p_eglGetConfigAttrib(dpy, cfgs[i], EGL_SURFACE_TYPE, &stype);
		if (i < 6)
			fprintf(stderr, "cfg[%d]: id=%d vid=0x%x rtype=0x%x stype=0x%x\n",
				i, cid, vid, rtype, stype);
		if (((uint32_t)vid == GBM_FORMAT_XRGB8888 ||
		     (uint32_t)vid == GBM_FORMAT_ARGB8888) &&
		    (rtype & EGL_OPENGL_ES2_BIT)) {
			chosen = cfgs[i];
			chosen_fmt = (uint32_t)vid;
			break;
		}
	}

	gs = p_gbm_surface_create(gbm, 256, 256, chosen_fmt,
				  GBM_BO_USE_RENDERING | GBM_BO_USE_SCANOUT);
	if (!gs)
		gs = p_gbm_surface_create(gbm, 256, 256, chosen_fmt,
					  GBM_BO_USE_RENDERING);
	if (!gs) {
		fprintf(stderr, "gbm_surface_create failed\n");
		return 1;
	}

	const EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	EGLContext ctx = p_eglCreateContext(dpy, chosen, EGL_NO_CONTEXT, ctx_attr);
	if (ctx == EGL_NO_CONTEXT) {
		fprintf(stderr, "eglCreateContext failed (0x%x)\n", p_eglGetError());
		return 1;
	}
	EGLSurface sfc = EGL_NO_SURFACE;
	if (gs)
		sfc = p_eglCreateWindowSurface(dpy, chosen, gs, NULL);
	if (sfc == EGL_NO_SURFACE) {
		const EGLint pb_cfg_attr[] = {
			EGL_SURFACE_TYPE, 0x0001 /* EGL_PBUFFER_BIT */,
			EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
			EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
			EGL_NONE
		};
		EGLConfig pb_cfg = chosen;
		EGLint npb = 0;
		if (p_eglChooseConfig(dpy, pb_cfg_attr, &pb_cfg, 1, &npb) && npb > 0) {
			const EGLint pb_attr[] = { 0x3057 /* WIDTH */, 64, 0x3056 /* HEIGHT */, 64, EGL_NONE };
			ctx = p_eglCreateContext(dpy, pb_cfg, EGL_NO_CONTEXT, ctx_attr);
			sfc = p_eglCreatePbufferSurface(dpy, pb_cfg, pb_attr);
		}
	}
	if (!p_eglMakeCurrent(dpy, sfc, sfc, ctx)) {
		fprintf(stderr, "eglMakeCurrent failed (sfc=%p err=0x%x)\n", sfc, p_eglGetError());
		return 1;
	}

	printf("DRM_DEVICE   : %s (EGL %d.%d)\n", opened_dev, maj, min);
	printf("GL_VENDOR    : %s\n", (const char *)p_glGetString(GL_VENDOR));
	printf("GL_RENDERER  : %s\n", (const char *)p_glGetString(GL_RENDERER));
	printf("GL_VERSION   : %s\n", (const char *)p_glGetString(GL_VERSION));
	printf("GL_SL_VER    : %s\n", (const char *)p_glGetString(GL_SHADING_LANGUAGE_VERSION));

	/* Create 1280x720 offscreen FBO so vsync never throttles comparisons */
	const int W = 1280, H = 720;
	GLuint fbo = 0, tex = 0;
	p_glGenTextures(1, &tex);
	p_glBindTexture(GL_TEXTURE_2D, tex);
	p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0,
		       GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	p_glGenFramebuffers(1, &fbo);
	p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
				 GL_TEXTURE_2D, tex, 0);
	if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		fprintf(stderr, "FBO incomplete!\n");
		return 1;
	}
	p_glViewport(0, 0, W, H);

	/* Compile shaders & time shader compiler */
	double t0 = now_ms();
	const char *quad_vs =
		"attribute vec2 aPos;\n"
		"varying vec2 vUV;\n"
		"void main() {\n"
		"  vUV = aPos * 0.5 + 0.5;\n"
		"  gl_Position = vec4(aPos, 0.0, 1.0);\n"
		"}\n";
	const char *alu_fs =
		"precision mediump float;\n"
		"varying vec2 vUV;\n"
		"uniform float uTime;\n"
		"void main() {\n"
		"  vec2 c = (vUV - vec2(0.65, 0.5)) * vec2(2.6, 1.8);\n"
		"  vec2 z = c;\n"
		"  float it = 0.0;\n"
		"  for (int i = 0; i < 32; i++) {\n"
		"    float x = z.x * z.x - z.y * z.y + c.x + 0.05 * sin(uTime);\n"
		"    float y = 2.0 * z.x * z.y + c.y;\n"
		"    z = vec2(x, y);\n"
		"    if (dot(z, z) < 4.0) it += 1.0;\n"
		"  }\n"
		"  float f = it / 32.0;\n"
		"  gl_FragColor = vec4(f, f * 0.7 + 0.15, 1.0 - f * 0.5, 1.0);\n"
		"}\n";
	const char *geom_vs =
		"attribute vec2 aPos;\n"
		"uniform float uPhase;\n"
		"varying vec3 vCol;\n"
		"void main() {\n"
		"  float s = sin(uPhase + aPos.x * 3.1);\n"
		"  float c = cos(uPhase + aPos.y * 2.7);\n"
		"  vec2 p = vec2(aPos.x * c - aPos.y * s * 0.25, aPos.y * c + aPos.x * s * 0.25);\n"
		"  vCol = vec3(0.5 + 0.5 * s, 0.5 + 0.5 * c, 0.7);\n"
		"  gl_Position = vec4(p, 0.0, 1.0);\n"
		"}\n";
	const char *geom_fs =
		"precision mediump float;\n"
		"varying vec3 vCol;\n"
		"void main() {\n"
		"  gl_FragColor = vec4(vCol, 0.65);\n"
		"}\n";

	GLuint prg_alu  = build_prog(quad_vs, alu_fs);
	GLuint prg_geom = build_prog(geom_vs, geom_fs);
	double shader_ms = now_ms() - t0;
	printf("SHADER_COMP  : %.2f ms\n", shader_ms);

	/* Fullscreen quad VBO */
	const float quad[12] = {
		-1.f, -1.f,  1.f, -1.f, -1.f,  1.f,
		-1.f,  1.f,  1.f, -1.f,  1.f,  1.f
	};
	GLuint vbo_quad = 0;
	p_glGenBuffers(1, &vbo_quad);
	p_glBindBuffer(GL_ARRAY_BUFFER, vbo_quad);
	p_glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);

	/* Pass 1: Fragment ALU (PP0 + PP1) @ 1280x720, 60 frames */
	p_glDisable(GL_BLEND);
	p_glUseProgram(prg_alu);
	GLint u_time = p_glGetUniformLocation(prg_alu, "uTime");
	p_glBindBuffer(GL_ARRAY_BUFFER, vbo_quad);
	p_glEnableVertexAttribArray(0);
	p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (const void *)0);
	p_glUniform1f(u_time, 0.1f);
	p_glDrawArrays(GL_TRIANGLES, 0, 6);
	p_glFinish(); /* warm-up */

	const int ALU_FRAMES = 60;
	t0 = now_ms();
	for (int f = 0; f < ALU_FRAMES; f++) {
		p_glUniform1f(u_time, (float)f * 0.05f);
		p_glDrawArrays(GL_TRIANGLES, 0, 6);
	}
	p_glFinish();
	double alu_ms = now_ms() - t0;
	printf("BENCH_ALU_720P: %d frames in %.2f ms -> %.2f FPS (%.2f MPix/s)\n",
	       ALU_FRAMES, alu_ms,
	       (ALU_FRAMES * 1000.0) / alu_ms,
	       (ALU_FRAMES * (double)W * (double)H / 1e6) / (alu_ms / 1000.0));

	uint8_t px[16] = { 0 };
	p_glReadPixels(W / 2, H / 2, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
	uint32_t csum = 0;
	for (int i = 0; i < 16; i++)
		csum = csum * 131u + px[i];
	printf("READBACK_RGBA: (%u,%u,%u,%u) checksum=0x%08x\n",
	       px[0], px[1], px[2], px[3], csum);

	/* Pass 2: Geometry / GP + tile-list + alpha blend (16,384 tris/frame x 80 frames) */
	const int NX = 128, NY = 64; /* 128 * 64 * 2 = 16,384 triangles = 49,152 verts */
	const int NVERTS = NX * NY * 6;
	float *mesh = malloc((size_t)NVERTS * 2 * sizeof(float));
	int idx = 0;
	for (int y = 0; y < NY; y++) {
		for (int x = 0; x < NX; x++) {
			float x0 = -0.95f + 1.9f * ((float)x / NX);
			float y0 = -0.95f + 1.9f * ((float)y / NY);
			float x1 = x0 + (1.7f / NX);
			float y1 = y0 + (1.7f / NY);
			mesh[idx++] = x0; mesh[idx++] = y0;
			mesh[idx++] = x1; mesh[idx++] = y0;
			mesh[idx++] = x0; mesh[idx++] = y1;
			mesh[idx++] = x0; mesh[idx++] = y1;
			mesh[idx++] = x1; mesh[idx++] = y0;
			mesh[idx++] = x1; mesh[idx++] = y1;
		}
	}
	GLuint vbo_mesh = 0;
	p_glGenBuffers(1, &vbo_mesh);
	p_glBindBuffer(GL_ARRAY_BUFFER, vbo_mesh);
	p_glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)((size_t)NVERTS * 2 * sizeof(float)),
		       mesh, GL_STATIC_DRAW);
	free(mesh);

	p_glEnable(GL_BLEND);
	p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	p_glUseProgram(prg_geom);
	GLint u_phase = p_glGetUniformLocation(prg_geom, "uPhase");
	p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (const void *)0);
	p_glClearColor(0.08f, 0.09f, 0.12f, 1.0f);
	p_glClear(GL_COLOR_BUFFER_BIT);
	p_glUniform1f(u_phase, 0.0f);
	p_glDrawArrays(GL_TRIANGLES, 0, NVERTS);
	p_glFinish(); /* warm-up */

	const int GEOM_FRAMES = 80;
	t0 = now_ms();
	for (int f = 0; f < GEOM_FRAMES; f++) {
		p_glClear(GL_COLOR_BUFFER_BIT);
		p_glUniform1f(u_phase, (float)f * 0.04f);
		p_glDrawArrays(GL_TRIANGLES, 0, NVERTS);
	}
	p_glFinish();
	double geom_ms = now_ms() - t0;
	double mtris_s = ((double)GEOM_FRAMES * (NVERTS / 3.0) / 1e6) / (geom_ms / 1000.0);
	printf("BENCH_GEOM_GP : %d frames (%d tris/f) in %.2f ms -> %.2f FPS (%.2f Mtri/s)\n",
	       GEOM_FRAMES, NVERTS / 3, geom_ms,
	       (GEOM_FRAMES * 1000.0) / geom_ms, mtris_s);

	return 0;
}
