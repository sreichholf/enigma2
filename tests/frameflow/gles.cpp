#include <EGL/egl.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/egl/shader/gshader.h>
#include <lib/gdi/egl/shader/gtexture_shader.h>
#include <lib/gdi/egl/shader/gadvanced_shader.h>
#include <lib/gdi/egl/geventgputimer.h>
#include <cstring>
#include <cassert>
#include <cstdio>
#include <cstdlib>

int debugLvl = 0;
void eDebugImpl(int, const char*, ...) { std::abort(); }

static void checkShaders(int version)
{
	gles::version = version;
	const auto display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	assert(eglInitialize(display, nullptr, nullptr));
	const EGLint configAttrs[] = {
		EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE
	};
	EGLConfig config;
	EGLint count = 0;
	assert(eglChooseConfig(display, configAttrs, &config, 1, &count) && count == 1);
	const EGLint surfaceAttrs[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
	const EGLint contextAttrs[] = { EGL_CONTEXT_CLIENT_VERSION, version, EGL_NONE };
	auto surface = eglCreatePbufferSurface(display, config, surfaceAttrs);
	auto context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttrs);
	assert(eglMakeCurrent(display, surface, surface, context));

	gEventGpuTimer timer;
	const bool timing = std::strstr(reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS)),
		"GL_EXT_disjoint_timer_query") && timer.init();
	gShader solid;
	gTextureShader texture;
	gAdvancedShader advanced;
	assert(solid.init() && texture.init() && advanced.init());
	solid.setResolution(16, 16);
	texture.setResolution(16, 16);
	advanced.setResolution(16, 16);
	const unsigned char green[] = {0, 255, 0, 255};
	GLuint id;
	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D, id);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, green);
	const unsigned char red[] = {255, 0, 0, 255};
	GLuint previous;
	glGenTextures(1, &previous);
	glBindTexture(GL_TEXTURE_2D, previous);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, red);
	for (int pass = 0; pass < 3; ++pass) {
		if (pass == 2) {
			texture.release();
			assert(texture.init());
			texture.setResolution(16, 16);
		}
		timer.begin(pass + 1);
		solid.drawRect(0, 0, 16, 16, 1, 0, 0, 1);
		texture.drawTexture(4, 0, 4, 16, id);
		texture.drawTexture(0, 0, 4, 16, id, 1, 0, 0, 0, 0, 1, 1, 0, false,
			0, 0, -1, -1, false, previous, 0);
		advanced.drawAdvancedRect(8, 0, 4, 16, 0, 0, {}, 0, false, 0, 1, gRGB(0x000000ff));
		const float vertices[] = {12,0, 12,16, 16,0, 16,0, 12,16, 16,16};
		solid.drawRectBatch(vertices, 6, 1, 1, 1, 1);
		timer.end();
		unsigned char pixels[16][16][4];
		glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
		const auto sample = timer.poll();
		if (sample.startUs)
			assert(timing && sample.startUs <= static_cast<unsigned int>(pass + 1));
		assert(glGetError() == GL_NO_ERROR);
		for (auto& row : pixels)
			for (int x = 0; x < 16; ++x)
				for (int c = 0; c < 4; ++c)
					assert(row[x][c] == ((c == 3 || x >= 12 || c == x / 4) ? 255 : 0));
	}
	std::printf("GLES%d shader output OK (%s)\n", version, glGetString(GL_RENDERER));
	std::printf("GPU timer extension enabled: %d\n", timing);
	timer.release(true);
	glDeleteTextures(1, &id);
	glDeleteTextures(1, &previous);
	advanced.release();
	texture.release();
	solid.release();
	eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	eglDestroyContext(display, context);
	eglDestroySurface(display, surface);
	eglTerminate(display);
}

int main()
{
	checkShaders(2);
#ifdef HAVE_GLES3
	checkShaders(3);
#endif
}
