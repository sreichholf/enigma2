#pragma once

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <cstdint>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

class fbClass;

// Renders straight into the OSD framebuffer pages: every page of fb0 is
// imported from the OSD dma-buf as an EGLImage and bound to its own FBO.
class AmlogicFramebufferOutput {
public:
	static const int MAX_PAGES = 3;

	AmlogicFramebufferOutput() = default;
	~AmlogicFramebufferOutput();
	AmlogicFramebufferOutput(const AmlogicFramebufferOutput&) = delete;
	AmlogicFramebufferOutput& operator=(const AmlogicFramebufferOutput&) = delete;

	// Needs a current GL context.
	bool create(EGLDisplay display, int width, int height);
	void destroy();

	bool active() const { return m_pages > 0; }
	int pages() const { return m_pages; }
	GLuint backFramebuffer() const { return active() && pageReady ? m_framebuffers[m_back_page] : 0; }

	// Reuse only after a VSync timestamp confirms the pan away from this page.
	bool waitBackPage();
	// CLOCK_MONOTONIC ns of the latest vsync, 0 before the first.
	int64_t lastVsyncNs() const { return observedVsync.load(); }

	void clearPages();
	// Shows the back page once the GPU is done with it and moves on to the next one.
	// With E2EGL_ASYNC_PRESENT=1 the OSD driver waits for the GPU, otherwise this call does.
	bool present(fbClass* fb);
	// GPU time of the latest finished frame that present() did not wait for, 0 if it waited.
	unsigned int unwaitedGpuUs();

private:
	bool presentWithFence();
	void closeFences();
	bool waitUntilHidden(int page);
	void watchVsync();
	std::thread vsyncThread;
	std::atomic<bool> watchRunning{false};
	std::atomic<bool> vsyncFailed{false};
	std::atomic<int64_t> observedVsync{0};
	std::mutex vsyncMutex;
	std::condition_variable vsyncChanged;
	bool pageReady = true;

	EGLDisplay m_display = EGL_NO_DISPLAY;
	int m_fb_fd = -1;
	int m_dmabuf_fd = -1;
	int m_pages = 0;
	int m_back_page = 0;
	int m_shown_page = 0;
	int m_height = 0;
	// Time of the pan that hid the page, 0 once a vsync has latched it.
	int64_t m_hidden_since_ns[MAX_PAGES] = {};
	PFNEGLCREATESYNCKHRPROC m_create_sync = nullptr;
	PFNEGLDESTROYSYNCKHRPROC m_destroy_sync = nullptr;
	PFNEGLDUPNATIVEFENCEFDANDROIDPROC m_dup_fence = nullptr;
	bool m_async = false;
	// Fence of the OSD driver for a page: signals once the page shown after it is on screen.
	int m_release_fence[MAX_PAGES] = {-1, -1, -1};
	int m_gpu_fence = -1;
	int64_t m_gpu_submit_ns = 0;
	unsigned int m_gpu_us = 0;
	EGLImageKHR m_images[MAX_PAGES] = {};
	GLuint m_textures[MAX_PAGES] = {};
	GLuint m_framebuffers[MAX_PAGES] = {};
};
