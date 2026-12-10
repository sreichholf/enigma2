#ifndef __lib_gdi_egl_gselectiongesture_h
#define __lib_gdi_egl_gselectiongesture_h

#include <lib/gdi/egl/gselectionanimation.h>
#include <lib/gdi/grc.h>

// State of the listbox selection gesture between paint cycles: the queued spec,
// the repaint pause, the scene path's before-frame and the damage bookkeeping
// of a gesture on a preserved surface. No GL: gEGLDC does the copies and draws
// and keeps this state consistent through the calls below.
class gSelectionGesture {
public:
	// The newest spec of a paint cycle, run at its flush. A superseded spec
	// completes its token.
	void queue(gSelectionSpec spec, gAnimationToken completion);
	bool hasPending() const { return m_pending; }
	bool takePending(gSelectionSpec& spec, gAnimationToken& completion);
	void dropPending();
	// A viewport-move cancel drops only the sender's pending spec.
	void dropPending(unsigned long long source);
	// ...and ends the running gesture only when it belongs to the sender; a
	// cancel without a source ends any gesture.
	static bool cancelEnds(unsigned long long source, const gSelectionAnimation* running) {
		return !source || (running && running->source() == source);
	}

	// A repaint of the gesture's scene is in progress; frames pause until the
	// flush absorbs it.
	void markRepaint() { m_repaint_pending = true; }
	void clearRepaint() { m_repaint_pending = false; }
	bool repaintPending() const { return m_repaint_pending; }
	// The paint cycle is complete.
	void endCycle();

	// Scene path: the before-frame captured at the previous spec-bearing flush.
	void setBefore(unsigned int texture) { m_before_texture = texture; m_before_ready = true; }
	void clearBefore() { m_before_texture = 0; m_before_ready = false; }
	bool beforeReady() const { return m_before_ready && m_before_texture; }
	unsigned int takeBefore();

	// Preserved surface: the listbox rect every copy stays inside, the area
	// composed so far and the part of the listbox the cycle repainted.
	static eRect boundsFor(const eRect& listbox, const eRect& move, const eRect& screen) {
		return listbox.empty() ? screen : (listbox | move) & screen;
	}
	void beginDamage(const eRect& bounds, const eRect& damage) { m_bounds = bounds; m_damage = damage; }
	bool covers(const eRect& bounds) const { return m_bounds.contains(bounds); }
	const eRect& bounds() const { return m_bounds; }
	const eRect& damage() const { return m_damage; }
	void addDamage(const eRect& rect) { m_damage |= rect; }
	void noteDirty(const eRect& painted) { m_dirty |= painted & m_bounds; }
	const eRect& dirty() const { return m_dirty; }
	// The bar is in the surface: true once per cycle, when it must be erased.
	bool takeErase();

	// A gesture ends: everything but the pending spec.
	void reset();
	void resetDamage();

private:
	bool m_pending = false;
	gSelectionSpec m_pending_spec;
	gAnimationToken m_pending_completion;

	bool m_repaint_pending = false;
	bool m_before_ready = false;
	unsigned int m_before_texture = 0;

	eRect m_bounds;
	eRect m_damage;
	bool m_bar_erased = false;
	eRect m_dirty;
};

#endif
