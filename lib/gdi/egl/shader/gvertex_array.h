#pragma once

#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#endif
#include <lib/gdi/egl/gles_version.h>

// A vertex array object holding one shader's fixed attribute layout, so a
// draw binds it instead of setting and enabling its attributes each time.
// GLES3 only. Without it (GLES2, or creation failed) bind() returns false
// and the caller sets its attributes per draw as before. Vertex arrays are
// not shared between contexts; the owning shader creates it on the context
// it draws on and releases it with its other objects.
class gVertexArray {
public:
	// Records the attribute state that setup() establishes (buffer binding
	// and attribute pointers and enables) and restores the previous binding.
	// Call again after replacing the vertex buffer: the vertex array keeps the
	// buffer that was bound when each attribute pointer was set.
	template <typename Setup> void create(Setup&& setup)
	{
#ifdef HAVE_GLES3
		if (!gles::isGLES3())
			return;
		// Created on this context: release() forgets it on a context change.
		if (m_vao) {
			glDeleteVertexArrays(1, &m_vao);
			m_vao = 0;
		}
		GLint previous = 0;
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previous);
		glGenVertexArrays(1, &m_vao);
		if (!m_vao)
			return;
		glBindVertexArray(m_vao);
		setup();
		glBindVertexArray((GLuint)previous);
#else
		(void)setup;
#endif
	}

	// Binds the vertex array. The caller still binds GL_ARRAY_BUFFER for
	// uploads, which is not part of vertex array state.
	bool bind()
	{
#ifdef HAVE_GLES3
		if (m_vao) {
			glBindVertexArray(m_vao);
			return true;
		}
		// Never set attributes into another shader's vertex array.
		if (gles::isGLES3())
			glBindVertexArray(0);
#endif
		return false;
	}

	bool active() const { return m_vao != 0; }

	void release(bool contextCurrent)
	{
#ifdef HAVE_GLES3
		if (contextCurrent && m_vao)
			glDeleteVertexArrays(1, &m_vao);
#else
		(void)contextCurrent;
#endif
		m_vao = 0;
	}

private:
	GLuint m_vao = 0;
};
