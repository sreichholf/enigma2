#pragma once

#include <EGL/egl.h>
#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#endif
#include <GLES2/gl2ext.h>
#include <dlfcn.h>
#include <string>

// TestLab only. Queries are owned by one EGL context and the render thread.
// GL_EXT_disjoint_timer_query forbids nested time-elapsed queries, so at most
// one timer of one gEventGpuTimer or gFrameGpuTimer may be active at a time.
struct gGpuQueryApi {
#ifdef GL_EXT_disjoint_timer_query
	PFNGLGENQUERIESEXTPROC gen = nullptr;
	PFNGLDELETEQUERIESEXTPROC remove = nullptr;
	PFNGLBEGINQUERYEXTPROC beginQuery = nullptr;
	PFNGLENDQUERYEXTPROC endQuery = nullptr;
	PFNGLGETQUERYIVEXTPROC queryiv = nullptr;
	PFNGLGETQUERYOBJECTUIVEXTPROC available = nullptr;
	PFNGLGETQUERYOBJECTUI64VEXTPROC result = nullptr;
#endif

	// Some drivers export the entry points without returning them from eglGetProcAddress.
	template <typename T>
	static T proc(const char* name)
	{
		void* function = reinterpret_cast<void*>(eglGetProcAddress(name));
		if (!function)
			function = dlsym(RTLD_DEFAULT, name);
		return reinterpret_cast<T>(function);
	}

	// core: the GLES3 query object functions, for drivers that accept the
	// time-elapsed target without advertising the extension.
	bool load(bool core = false)
	{
#ifdef GL_EXT_disjoint_timer_query
		gen = proc<PFNGLGENQUERIESEXTPROC>(core ? "glGenQueries" : "glGenQueriesEXT");
		remove = proc<PFNGLDELETEQUERIESEXTPROC>(core ? "glDeleteQueries" : "glDeleteQueriesEXT");
		beginQuery = proc<PFNGLBEGINQUERYEXTPROC>(core ? "glBeginQuery" : "glBeginQueryEXT");
		endQuery = proc<PFNGLENDQUERYEXTPROC>(core ? "glEndQuery" : "glEndQueryEXT");
		queryiv = proc<PFNGLGETQUERYIVEXTPROC>(core ? "glGetQueryiv" : "glGetQueryivEXT");
		available = proc<PFNGLGETQUERYOBJECTUIVEXTPROC>(core ? "glGetQueryObjectuiv" : "glGetQueryObjectuivEXT");
		result = proc<PFNGLGETQUERYOBJECTUI64VEXTPROC>("glGetQueryObjectui64vEXT");
		return gen && remove && beginQuery && endQuery && available && result;
#else
		return false;
#endif
	}

	// Counter bits of a query target, -1 when the driver cannot report them.
	int bits(unsigned int target) const
	{
#ifdef GL_EXT_disjoint_timer_query
		if (!queryiv)
			return -1;
		GLint value = -1;
		queryiv(target, GL_QUERY_COUNTER_BITS_EXT, &value);
		return value;
#else
		return -1;
#endif
	}

	static bool disjoint()
	{
#ifdef GL_EXT_disjoint_timer_query
		GLint value = 0;
		glGetIntegerv(GL_GPU_DISJOINT_EXT, &value);
		return value != 0;
#else
		return false;
#endif
	}
};

// Missing extensions, disjoint results and a full ring all skip measurements.
class gEventGpuTimer {
public:
	struct Sample {
		unsigned long long startUs = 0;
		unsigned long long ns = 0;
	};

	bool init()
	{
#ifdef GL_EXT_disjoint_timer_query
		if (api.load())
			api.gen(capacity, ids);
		return ids[0] != 0;
#else
		return false;
#endif
	}

	void release(bool current)
	{
#ifdef GL_EXT_disjoint_timer_query
		if (current && ids[0])
			api.remove(capacity, ids);
#endif
		*this = {};
	}

	bool running() const
	{
#ifdef GL_EXT_disjoint_timer_query
		return active;
#else
		return false;
#endif
	}

	void begin(unsigned long long startUs)
	{
#ifdef GL_EXT_disjoint_timer_query
		if (!ids[0] || pending == capacity || active)
			return;
		const unsigned int slot = (first + pending) % capacity;
		stamps[slot] = startUs;
		api.beginQuery(GL_TIME_ELAPSED_EXT, ids[slot]);
		active = true;
#endif
	}

	void end()
	{
#ifdef GL_EXT_disjoint_timer_query
		if (active) {
			api.endQuery(GL_TIME_ELAPSED_EXT);
			active = false;
			++pending;
		}
#endif
	}

	bool hasPending() const
	{
#ifdef GL_EXT_disjoint_timer_query
		return pending != 0;
#else
		return false;
#endif
	}

	Sample poll()
	{
#ifdef GL_EXT_disjoint_timer_query
		if (!pending)
			return {};
		GLuint ready = 0;
		api.available(ids[first], GL_QUERY_RESULT_AVAILABLE_EXT, &ready);
		if (!ready)
			return {};
		GLuint64 ns = 0;
		api.result(ids[first], GL_QUERY_RESULT_EXT, &ns);
		if (gGpuQueryApi::disjoint()) {
			pending = 0;
			return {};
		}
		const auto startUs = stamps[first];
		first = (first + 1) % capacity;
		--pending;
		return {startUs, ns};
#else
		return {};
#endif
	}

private:
#ifdef GL_EXT_disjoint_timer_query
	static constexpr unsigned int capacity = 8;
	gGpuQueryApi api;
	GLuint ids[capacity] = {};
	unsigned long long stamps[capacity] = {};
	unsigned int first = 0, pending = 0;
	bool active = false;
#endif
};

// Per-frame GPU time of whole passes. On a tiling GPU every draw into one
// framebuffer runs as one job, so finer queries would read zero or a whole pass.
class gFrameGpuTimer {
public:
	enum Pass { Scene, Present, passes };
	struct Sample {
		unsigned long long frameStartUs = 0;
		unsigned long long ns[passes] = {};
		bool disjoint = false;
	};

	// Returns an empty string when ready, otherwise why the timer is off.
	std::string init()
	{
#ifdef GL_EXT_disjoint_timer_query
		const std::string extension = init(false);
		if (extension.empty())
			return {};
		const std::string core = init(true);
		return core.empty() ? std::string() : "extension: " + extension + "; core queries: " + core;
#else
		return "built without GL_EXT_disjoint_timer_query";
#endif
	}

#ifdef GL_EXT_disjoint_timer_query
	std::string init(bool core)
	{
		*this = {};
		if (!api.load(core))
			return "entry points missing";
		while (glGetError() != GL_NO_ERROR) {}
		for (auto& slot : slots)
			api.gen(passes, slot.ids);
		if (!slots[frames - 1].ids[0])
			return "no query objects, error " + std::to_string(glGetError());
		api.beginQuery(GL_TIME_ELAPSED_EXT, slots[0].ids[0]);
		api.endQuery(GL_TIME_ELAPSED_EXT);
		if (const GLenum error = glGetError(); error != GL_NO_ERROR) {
			release(true);
			return "time elapsed query error " + std::to_string(error);
		}
		this->core = core;
		return {};
	}
#endif

	bool usesCoreQueries() const
	{
#ifdef GL_EXT_disjoint_timer_query
		return core;
#else
		return false;
#endif
	}

	void release(bool current)
	{
#ifdef GL_EXT_disjoint_timer_query
		if (current && slots[0].ids[0])
			for (auto& slot : slots)
				api.remove(passes, slot.ids);
#endif
		*this = {};
	}

	int bits(unsigned int target) const
	{
#ifdef GL_EXT_disjoint_timer_query
		return api.bits(target);
#else
		return -1;
#endif
	}

	bool running() const
	{
#ifdef GL_EXT_disjoint_timer_query
		return active != passes;
#else
		return false;
#endif
	}

	// Each pass is timed at most once per frame; a second begin is ignored.
	void begin(Pass pass, unsigned long long frameStartUs)
	{
#ifdef GL_EXT_disjoint_timer_query
		if (!slots[0].ids[0] || active != passes)
			return;
		if (!open) {
			if (pending == frames)
				return;
			Slot& slot = slots[(first + pending) % frames];
			slot.frameStartUs = frameStartUs;
			for (bool& used : slot.used)
				used = false;
			open = true;
		}
		Slot& slot = slots[(first + pending) % frames];
		if (slot.used[pass])
			return;
		slot.used[pass] = true;
		api.beginQuery(GL_TIME_ELAPSED_EXT, slot.ids[pass]);
		active = pass;
#endif
	}

	void end()
	{
#ifdef GL_EXT_disjoint_timer_query
		if (active != passes) {
			api.endQuery(GL_TIME_ELAPSED_EXT);
			active = passes;
		}
#endif
	}

	void finishFrame()
	{
#ifdef GL_EXT_disjoint_timer_query
		end();
		if (open) {
			open = false;
			++pending;
		}
#endif
	}

	// Returns the oldest finished frame once all of its queries are available.
	// A disjoint sample spans a GPU clock change and must not be used.
	bool poll(Sample& sample)
	{
#ifdef GL_EXT_disjoint_timer_query
		if (!pending)
			return false;
		Slot& slot = slots[first];
		for (unsigned int pass = 0; pass < passes; ++pass) {
			if (!slot.used[pass])
				continue;
			GLuint ready = 0;
			api.available(slot.ids[pass], GL_QUERY_RESULT_AVAILABLE_EXT, &ready);
			if (!ready)
				return false;
		}
		sample = {slot.frameStartUs, {}};
		for (unsigned int pass = 0; pass < passes; ++pass) {
			if (!slot.used[pass])
				continue;
			GLuint64 ns = 0;
			if (core) {
				// The 64-bit getter belongs to the unadvertised extension; 32 bits hold 4 s.
				GLuint value = 0;
				api.available(slot.ids[pass], GL_QUERY_RESULT_EXT, &value);
				ns = value;
			} else
				api.result(slot.ids[pass], GL_QUERY_RESULT_EXT, &ns);
			sample.ns[pass] = ns;
		}
		first = (first + 1) % frames;
		--pending;
		sample.disjoint = gGpuQueryApi::disjoint();
		return true;
#else
		return false;
#endif
	}

private:
#ifdef GL_EXT_disjoint_timer_query
	static constexpr unsigned int frames = 4;
	struct Slot {
		GLuint ids[passes] = {};
		unsigned long long frameStartUs = 0;
		bool used[passes] = {};
	};
	gGpuQueryApi api;
	Slot slots[frames];
	unsigned int first = 0, pending = 0;
	unsigned int active = passes;
	bool open = false;
	bool core = false;
#endif
};
