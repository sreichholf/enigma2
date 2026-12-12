#pragma once

#include <EGL/egl.h>
#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#endif
#include <GLES2/gl2ext.h>

// TestLab only. Queries are owned by one EGL context and the render thread.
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
		auto gen = reinterpret_cast<PFNGLGENQUERIESEXTPROC>(eglGetProcAddress("glGenQueriesEXT"));
		remove = reinterpret_cast<PFNGLDELETEQUERIESEXTPROC>(eglGetProcAddress("glDeleteQueriesEXT"));
		beginQuery = reinterpret_cast<PFNGLBEGINQUERYEXTPROC>(eglGetProcAddress("glBeginQueryEXT"));
		endQuery = reinterpret_cast<PFNGLENDQUERYEXTPROC>(eglGetProcAddress("glEndQueryEXT"));
		available = reinterpret_cast<PFNGLGETQUERYOBJECTUIVEXTPROC>(eglGetProcAddress("glGetQueryObjectuivEXT"));
		result = reinterpret_cast<PFNGLGETQUERYOBJECTUI64VEXTPROC>(eglGetProcAddress("glGetQueryObjectui64vEXT"));
		if (gen && remove && beginQuery && endQuery && available && result)
			gen(capacity, ids);
		return ids[0] != 0;
#else
		return false;
#endif
	}

	void release(bool current)
	{
#ifdef GL_EXT_disjoint_timer_query
		if (current && ids[0])
			remove(capacity, ids);
#endif
		*this = {};
	}

	void begin(unsigned long long startUs)
	{
#ifdef GL_EXT_disjoint_timer_query
		if (!ids[0] || pending == capacity || active)
			return;
		const unsigned int slot = (first + pending) % capacity;
		stamps[slot] = startUs;
		beginQuery(GL_TIME_ELAPSED_EXT, ids[slot]);
		active = true;
#endif
	}

	void end()
	{
#ifdef GL_EXT_disjoint_timer_query
		if (active) {
			endQuery(GL_TIME_ELAPSED_EXT);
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
		available(ids[first], GL_QUERY_RESULT_AVAILABLE_EXT, &ready);
		if (!ready)
			return {};
		GLuint64 ns = 0;
		result(ids[first], GL_QUERY_RESULT_EXT, &ns);
		GLint disjoint = 0;
		glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
		if (disjoint) {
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
	GLuint ids[capacity] = {};
	unsigned long long stamps[capacity] = {};
	unsigned int first = 0, pending = 0;
	bool active = false;
	PFNGLDELETEQUERIESEXTPROC remove = nullptr;
	PFNGLBEGINQUERYEXTPROC beginQuery = nullptr;
	PFNGLENDQUERYEXTPROC endQuery = nullptr;
	PFNGLGETQUERYOBJECTUIVEXTPROC available = nullptr;
	PFNGLGETQUERYOBJECTUI64VEXTPROC result = nullptr;
#endif
};
