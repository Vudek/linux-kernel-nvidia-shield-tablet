// SPDX-License-Identifier: MIT
/*
 * Off-screen GPU benchmark for typical work: UI, post-processing, 3D scenes,
 * MSAA, reading back. Needs no window and no screen. The number at the end of
 * each line depends on the picture: it has to be the same for all settings.
 *
 *   gcc -O2 gpubench.c -o gpubench -lEGL -lGLESv2 -lm && ./gpubench
 *
 * With -w as the first argument, it draws into textures that are shared first,
 * like the buffers of a window. With -c it only clears, with different colors.
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

static int W = 1920, H = 1200;
static double seconds = 1.0;
static GLuint tex[4], depth[2], fbo[4], msrb[2], msfbo, image, grid_vbo, grid_ibo;
static GLuint p_color, p_tex, p_blur, p_scene, p_tri;
static int errors;

static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec * 1e-9;
}

static GLuint shader(GLenum type, const char *src)
{
	GLuint s = glCreateShader(type);
	char log[1024];
	GLint ok;

	glShaderSource(s, 1, &src, 0);
	glCompileShader(s);
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		glGetShaderInfoLog(s, sizeof(log), 0, log);
		printf("shader: %s\n%s\n", log, src);
		exit(1);
	}
	return s;
}

static GLuint program(const char *vs, const char *fs)
{
	GLuint p = glCreateProgram();
	GLint ok;

	glAttachShader(p, shader(GL_VERTEX_SHADER, vs));
	glAttachShader(p, shader(GL_FRAGMENT_SHADER, fs));
	glLinkProgram(p);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		printf("link error\n");
		exit(1);
	}
	return p;
}

#define VER "#version 300 es\nprecision highp float;\n"
/* rect: x, y, width, height in 0..1 */
static const char *vs_rect = VER
	"uniform vec4 rect; uniform float z; out vec2 uv;\n"
	"void main() { vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1); uv = p;\n"
	"  gl_Position = vec4((rect.xy + p * rect.zw) * 2.0 - 1.0, z, 1.0); }\n";
static const char *fs_color = VER
	"uniform vec4 color; out vec4 o; void main() { o = color; }\n";
static const char *fs_tex = VER
	"uniform sampler2D t; uniform vec4 color; in vec2 uv; out vec4 o;\n"
	"void main() { o = texture(t, uv) * color; }\n";
static const char *fs_blur = VER
	"uniform sampler2D t; uniform vec4 color; in vec2 uv; out vec4 o;\n"
	"void main() { vec2 d = color.xy; o = (texture(t, uv - d) + texture(t, uv + d) +\n"
	"  texture(t, uv + vec2(d.x, -d.y)) + texture(t, uv + vec2(-d.x, d.y))) * 0.25; }\n";
/* a wavy surface with lighting in the fragment shader */
static const char *vs_scene = VER
	"layout(location = 0) in vec2 pos; uniform vec4 rect; uniform float z; out vec3 n; out vec2 uv;\n"
	"void main() { float a = pos.x * 12.0, b = pos.y * 9.0; uv = pos;\n"
	"  float h = sin(a) * cos(b); n = vec3(cos(a) * cos(b), -sin(a) * sin(b), 1.5);\n"
	"  gl_Position = vec4((rect.xy + pos * rect.zw) * 2.0 - 1.0, z + h * 0.004, 1.0); }\n";
static const char *fs_scene = VER
	"uniform sampler2D t; uniform vec4 color; in vec3 n; in vec2 uv; out vec4 o;\n"
	"void main() { vec3 m = normalize(n); vec3 l = normalize(vec3(0.4, 0.6, 0.7));\n"
	"  float d = max(dot(m, l), 0.0); float s = pow(max(dot(reflect(-l, m), vec3(0, 0, 1)), 0.0), 24.0);\n"
	"  vec4 c = texture(t, uv * 4.0) * color; o = vec4(c.rgb * (0.2 + d) + s * 0.4, 1.0); }\n";

static void rect(GLuint p, float x, float y, float w, float h, float z)
{
	glUniform4f(glGetUniformLocation(p, "rect"), x, y, w, h);
	glUniform1f(glGetUniformLocation(p, "z"), z);
}

static void color(GLuint p, float r, float g, float b, float a)
{
	glUniform4f(glGetUniformLocation(p, "color"), r, g, b, a);
}

static void target(int i)
{
	glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
	glViewport(0, 0, W, H);
}

static void clear(float v)
{
	glClearColor(v, v * 0.5f, 0.25f, 1);
	glClearDepthf(1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}

static void quad(void) { glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }

/* ---- workloads: one call is one frame ---- */
static void t_clear(void)
{
	int i;

	target(0);
	glUseProgram(p_color);
	for (i = 0; i < 8; i++) {
		clear(i / 8.f);
		color(p_color, 1, i / 8.f, 0, 1);
		rect(p_color, i / 8.f, 0.1f, 0.1f, 0.1f, 0);
		quad();
	}
}

static void fill(int blend)
{
	int i;

	target(0);
	clear(0);
	glUseProgram(p_color);
	if (blend)
		glEnable(GL_BLEND);
	for (i = 0; i < 12; i++) {
		color(p_color, (i & 3) / 3.f, (i & 7) / 7.f, 0.5f, 0.25f);
		rect(p_color, 0, 0, 1, 1, 0);
		quad();
	}
	glDisable(GL_BLEND);
}
static void t_fill(void) { fill(0); }
static void t_blend(void) { fill(1); }

/* windows with shadows, icons and text-like small quads */
static void t_ui(void)
{
	int i, k;

	target(0);
	clear(0.2f);
	glEnable(GL_BLEND);
	for (i = 0; i < 6; i++) {
		glUseProgram(p_color);
		for (k = 0; k < 4; k++) {
			color(p_color, 0, 0, 0, 0.1f);
			rect(p_color, 0.05f + i * 0.08f - k * 0.003f, 0.05f + i * 0.07f - k * 0.004f,
			     0.5f + k * 0.006f, 0.5f + k * 0.008f, 0);
			quad();
		}
		color(p_color, 0.9f, 0.9f, 0.85f + i * 0.02f, 0.95f);
		rect(p_color, 0.05f + i * 0.08f, 0.05f + i * 0.07f, 0.5f, 0.5f, 0);
		quad();
		glUseProgram(p_tex);
		glBindTexture(GL_TEXTURE_2D, image);
		color(p_tex, 0.3f, 0.3f, 0.4f, 0.8f);
		for (k = 0; k < 150; k++) {
			rect(p_tex, 0.07f + i * 0.08f + (k % 25) * 0.018f, 0.08f + i * 0.07f + (k / 25) * 0.07f,
			     0.014f, 0.03f, 0);
			quad();
		}
	}
	glDisable(GL_BLEND);
}

/* draw to a texture and use it as the source of the next step */
static void t_post(void)
{
	int i;

	t_ui();
	glUseProgram(p_blur);
	for (i = 0; i < 6; i++) {
		target(1 + (i & 1));
		glBindTexture(GL_TEXTURE_2D, i ? tex[1 + !(i & 1)] : tex[0]);
		color(p_blur, (i + 0.5f) / W, (i + 0.5f) / H, 0, 0);
		rect(p_blur, 0, 0, 1, 1, 0);
		quad();
	}
	target(0);
	glBindTexture(GL_TEXTURE_2D, tex[2]);
	color(p_blur, 0, 0, 0, 0);
	quad();
}

static void scene(int back_to_front)
{
	int i, n = 24;

	clear(0.1f);
	glEnable(GL_DEPTH_TEST);
	glUseProgram(p_scene);
	glBindTexture(GL_TEXTURE_2D, image);
	glBindBuffer(GL_ARRAY_BUFFER, grid_vbo);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, grid_ibo);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
	for (i = 0; i < n; i++) {
		int k = back_to_front ? n - 1 - i : i;

		color(p_scene, 0.4f + (k % 3) * 0.3f, 0.4f + (k % 5) * 0.15f, 0.8f, 1);
		rect(p_scene, 0.02f * (k % 7), 0.02f * (k % 5), 0.85f, 0.85f, -0.9f + k * 0.07f);
		glDrawElements(GL_TRIANGLES, 32 * 32 * 6, GL_UNSIGNED_SHORT, 0);
	}
	glDisableVertexAttribArray(0);
	glDisable(GL_DEPTH_TEST);
}
static void t_scene_front(void) { target(0); scene(0); }
static void t_scene_back(void) { target(0); scene(1); }

static void t_msaa(void)
{
	glBindFramebuffer(GL_FRAMEBUFFER, msfbo);
	glViewport(0, 0, W, H);
	scene(1);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, msfbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[0]);
	glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

/* many small triangles */
static void t_small(void)
{
	int i;

	target(0);
	clear(0);
	glEnable(GL_DEPTH_TEST);
	glUseProgram(p_tri);
	glBindBuffer(GL_ARRAY_BUFFER, grid_vbo);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, grid_ibo);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
	for (i = 0; i < 100; i++) {
		color(p_tri, (i % 3) / 2.f, (i % 5) / 4.f, 0.5f, 1);
		rect(p_tri, (i % 10) * 0.1f, (i / 10) * 0.1f, 0.09f, 0.09f, 0);
		glDrawElements(GL_TRIANGLES, 32 * 32 * 6, GL_UNSIGNED_SHORT, 0);
	}
	glDisableVertexAttribArray(0);
	glDisable(GL_DEPTH_TEST);
}

/* change a part of a texture that has been drawn to, then use it */
static void t_upload(void)
{
	static uint32_t px[256 * 256];
	int i;

	if (!px[0])
		for (i = 0; i < 256 * 256; i++)
			px[i] = 0xff000000u | i * 257u;
	target(1);
	clear(0.3f);
	glBindTexture(GL_TEXTURE_2D, tex[1]);
	for (i = 0; i < 8; i++)
		glTexSubImage2D(GL_TEXTURE_2D, 0, i * (W - 256) / 8, i * (H - 256) / 8, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, px);
	target(0);
	glUseProgram(p_tex);
	color(p_tex, 1, 1, 1, 1);
	rect(p_tex, 0, 0, 1, 1, 0);
	quad();
}

static void t_read(void)
{
	static uint32_t *px;

	if (!px)
		px = malloc(W * H * 4);
	t_ui();
	glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

/* 8 clears of the whole picture. The GPU has a table of colors for which it
 * doesn't have to write the pixels of a compressed texture.
 */
static void clears(float v, float a)
{
	int i;

	target(0);
	glClearColor(v, v, v, a);
	for (i = 0; i < 8; i++) {
		glClear(GL_COLOR_BUFFER_BIT);
		color(p_color, 1, i / 8.f, 0, 1);
		rect(p_color, i / 8.f, 0.1f, 0.1f, 0.1f, 0);
		quad();
	}
}
static void t_clear_none(void) { glUseProgram(p_color); clears(0, 0); }
static void t_clear_white(void) { glUseProgram(p_color); clears(1, 1); }
static void t_clear_black(void) { glUseProgram(p_color); clears(0, 1); }
static void t_clear_grey(void) { glUseProgram(p_color); clears(0.4f, 1); }

struct work { const char *name; void (*fn)(void); };

static const struct work clear_work[] = {
	{ "clear, transparent (in the table)", t_clear_none },
	{ "clear, white (in the table)", t_clear_white },
	{ "clear, black", t_clear_black },
	{ "clear, grey", t_clear_grey },
};

static const struct work all_work[] = {
	{ "clear", t_clear }, { "opaque fill, 12 layers", t_fill },
	{ "blended fill, 12 layers", t_blend }, { "UI: windows, shadows, text", t_ui },
	{ "UI + 6 post-processing steps", t_post }, { "3D scene, near objects first", t_scene_front },
	{ "3D scene, far objects first", t_scene_back }, { "3D scene with 4x MSAA", t_msaa },
	{ "small triangles", t_small }, { "change a texture and draw it", t_upload },
	{ "UI + read all pixels", t_read },
};

static uint32_t checksum(void)
{
	uint32_t *px = malloc(W * H * 4), h = 2166136261u;
	int i;

	glFinish();
	glBindFramebuffer(GL_FRAMEBUFFER, fbo[0]);
	glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
	for (i = 0; i < W * H; i++)
		h = (h ^ px[i]) * 16777619u;
	free(px);
	return h;
}

static uint32_t checksum(void);

/* what browsers and video players may do with a texture */
/* Export a texture as a dma-buf, like the buffers of a window */
static int export_tex(EGLDisplay d, EGLContext c, GLuint t)
{
	PFNEGLCREATEIMAGEKHRPROC create = (void *)eglGetProcAddress("eglCreateImageKHR");
	PFNEGLEXPORTDMABUFIMAGEMESAPROC export = (void *)eglGetProcAddress("eglExportDMABUFImageMESA");
	EGLint stride = 0, offset = 0;
	EGLImageKHR img;
	int fd = -1;

	img = create ? create(d, c, EGL_GL_TEXTURE_2D_KHR, (EGLClientBuffer)(uintptr_t)t, 0) : 0;
	return img && export && export(d, img, &fd, &stride, &offset) && fd >= 0;
}

static void share(EGLDisplay d, EGLContext c)
{
	PFNEGLCREATEIMAGEKHRPROC create = (void *)eglGetProcAddress("eglCreateImageKHR");
	PFNEGLEXPORTDMABUFIMAGEMESAPROC export = (void *)eglGetProcAddress("eglExportDMABUFImageMESA");
	EGLint stride = 0, offset = 0;
	EGLImageKHR img;
	uint32_t before;
	int fd = -1;

	/* fbo[0] has the picture of the last test */
	before = checksum();
	img = create ? create(d, c, EGL_GL_TEXTURE_2D_KHR, (EGLClientBuffer)(uintptr_t)tex[0], 0) : 0;
	if (!img || !export || !strstr(eglQueryString(d, EGL_EXTENSIONS), "EGL_MESA_image_dma_buf_export"))
		printf("share a texture: this Mesa doesn't support it\n");
	else if (!export(d, img, &fd, &stride, &offset) || fd < 0)
		printf("share a texture: FAILS\n");
	else
		printf("share a texture: ok\n");
	if (checksum() != before) {
		errors++;
		printf("the picture changed when it was shared!\n");
	}
	/* and use it again */
	target(1);
	glUseProgram(p_tex);
	glBindTexture(GL_TEXTURE_2D, tex[0]);
	color(p_tex, 1, 1, 1, 1);
	rect(p_tex, 0, 0, 1, 1, 0);
	quad();
	glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo[1]);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[0]);
	glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	if (checksum() != before) {
		errors++;
		printf("the shared texture is wrong when it's used again!\n");
	}
}

static int by_value(const void *a, const void *b)
{
	double x = *(double *)a, y = *(double *)b;

	return x < y ? -1 : x > y;
}

static void param(const char *name)
{
	char path[128], v[256] = "?";
	FILE *f;

	snprintf(path, sizeof(path), "/sys/module/nouveau/parameters/%s", name);
	f = fopen(path, "r");
	if (f) {
		if (fgets(v, sizeof(v), f))
			v[strcspn(v, "\n")] = 0;
		fclose(f);
	}
	printf("%s=%s\n", name, v);
}

static void setup(void)
{
	static uint32_t px[64 * 64];
	float *v = malloc(33 * 33 * 8);
	uint16_t *ix = malloc(32 * 32 * 12);
	int i, x, y;

	p_color = program(vs_rect, fs_color);
	p_tex = program(vs_rect, fs_tex);
	p_blur = program(vs_rect, fs_blur);
	p_scene = program(vs_scene, fs_scene);
	p_tri = program(vs_scene, fs_color);
	for (i = 0; i < 64 * 64; i++)
		px[i] = ((i ^ (i >> 6)) & 8 ? 0xffc0d0e0u : 0x80ffffffu) - (i & 63) * 0x010101u;
	glGenTextures(1, &image);
	glBindTexture(GL_TEXTURE_2D, image);
	glTexStorage2D(GL_TEXTURE_2D, 7, GL_RGBA8, 64, 64);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, px);
	glGenerateMipmap(GL_TEXTURE_2D);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);

	glGenTextures(3, tex);
	glGenFramebuffers(3, fbo);
	glGenRenderbuffers(1, depth);
	glBindRenderbuffer(GL_RENDERBUFFER, depth[0]);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
	for (i = 0; i < 3; i++) {
		glBindTexture(GL_TEXTURE_2D, tex[i]);
		glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth[0]);
	}
	glGenRenderbuffers(2, msrb);
	glGenFramebuffers(1, &msfbo);
	glBindFramebuffer(GL_FRAMEBUFFER, msfbo);
	glBindRenderbuffer(GL_RENDERBUFFER, msrb[0]);
	glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, W, H);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msrb[0]);
	glBindRenderbuffer(GL_RENDERBUFFER, msrb[1]);
	glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8, W, H);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, msrb[1]);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		printf("framebuffer incomplete\n");
		exit(1);
	}

	for (y = 0; y < 33; y++)
		for (x = 0; x < 33; x++) {
			v[(y * 33 + x) * 2] = x / 32.f;
			v[(y * 33 + x) * 2 + 1] = y / 32.f;
		}
	for (i = y = 0; y < 32; y++)
		for (x = 0; x < 32; x++) {
			int a = y * 33 + x;

			ix[i++] = a; ix[i++] = a + 1; ix[i++] = a + 33;
			ix[i++] = a + 1; ix[i++] = a + 34; ix[i++] = a + 33;
		}
	glGenBuffers(1, &grid_vbo);
	glBindBuffer(GL_ARRAY_BUFFER, grid_vbo);
	glBufferData(GL_ARRAY_BUFFER, 33 * 33 * 8, v, GL_STATIC_DRAW);
	glGenBuffers(1, &grid_ibo);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, grid_ibo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, 32 * 32 * 12, ix, GL_STATIC_DRAW);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	free(v);
	free(ix);
}

int main(int argc, char **argv)
{
	static const EGLint ctx_attr[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE };
	static const EGLint cfg_attr[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE };
	PFNEGLGETPLATFORMDISPLAYEXTPROC get = (void *)eglGetProcAddress("eglGetPlatformDisplayEXT");
	EGLDisplay d = get ? get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, 0) : EGL_NO_DISPLAY;
	EGLConfig cfg;
	EGLContext c;
	EGLint n;
	unsigned int i;
	int window = argc > 1 && !strcmp(argv[1], "-w");
	int clr = argc > 1 && !strcmp(argv[1], "-c");
	const struct work *work = clr ? clear_work : all_work;
	unsigned int count = clr ? sizeof(clear_work) / sizeof(*work) : sizeof(all_work) / sizeof(*work);

	argc -= window || clr;
	argv += window || clr;
	if (argc > 1)
		seconds = atof(argv[1]);
	if (argc > 3) {
		W = atoi(argv[2]);
		H = atoi(argv[3]);
	}
	if (!eglInitialize(d, 0, 0) || !eglChooseConfig(d, cfg_attr, &cfg, 1, &n) || !n)
		return printf("no EGL display\n"), 1;
	eglBindAPI(EGL_OPENGL_ES_API);
	c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, ctx_attr);
	if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c))
		return printf("no context\n"), 1;
	printf("%s, %s, %dx%d\n", glGetString(GL_RENDERER), glGetString(GL_VERSION), W, H);
	param("tegra_comp");
	param("tegra_zcull");
	setup();
	if (window) {
		for (i = 0; i < 3; i++)
			if (!export_tex(d, c, tex[i]))
				return printf("can't share a texture\n"), 1;
		printf("drawing into shared textures, like the buffers of a window\n");
	}

	printf("%-34s %12s %10s\n", "", "ms per frame", "picture");
	for (i = 0; i < count; i++) {
		double r[2000], start, t, u;
		uint32_t a;
		int k = 0;

		/* warm up, and let the GPU clock rise */
		start = now();
		do {
			work[i].fn();
			glFinish();
		} while (now() - start < seconds * 0.4);
		start = t = now();
		do {
			work[i].fn();
			glFinish();
			u = now();
			r[k++] = (u - t) * 1e3;
			t = u;
		} while (k < 5 || (u - start < seconds && k < 2000));
		qsort(r, k, sizeof(*r), by_value);
		a = checksum();
		work[i].fn();
		if (checksum() != a) {
			errors++;
			printf("the next line changes from frame to frame!\n");
		}
		printf("%-34s %12.3f   %08x\n", work[i].name, r[k / 2], a);
		while ((n = glGetError())) {
			errors++;
			printf("GL error 0x%x\n", n);
		}
	}
	share(d, c);
	printf(errors ? "%d errors\n" : "no errors\n", errors);
	return errors != 0;
}
