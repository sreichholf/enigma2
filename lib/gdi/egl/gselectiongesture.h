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

	// Only the first draw can still see the complete pre-paint scene. A
	// selection spec may have paused the gesture before that draw.
	bool needsBeforeCapture() {
		const bool capture = !m_scene_paint_started && !beforeReady();
		m_scene_paint_started = true;
		return capture;
	}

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
	void beginDamage(const eRect& bounds, const eRect& damage, bool retain = false) {
		m_bounds = bounds;
		m_damage = damage;
		m_retain = retain;
		// Only the after-frame is known to contain the entire list so far.
		m_spareDirty = bounds;
	}
	bool covers(const eRect& bounds) const { return m_bounds.contains(bounds); }
	const eRect& bounds() const { return m_bounds; }
	const eRect& damage() const { return m_damage; }
	void addDamage(const eRect& rect) { m_damage |= rect; }
	// After composition, the after-frame is already visible everywhere
	// except the moving bar and the target restored from the before-frame.
	void retireDamage(const eRect& moving, const eRect& target) {
		const eRect remaining = moving | target;
		if (!moving.empty() && !target.empty() && m_damage.contains(remaining))
			m_damage = remaining;
	}
	void noteDirty(const eRect& painted) {
		const eRect clipped = painted & m_bounds;
		m_dirty |= clipped;
		// Spec-less paints refresh only the live after-frame. The alternate
		// texture must also catch up with those writes at the next rotation.
		if (m_retain)
			m_spareDirty |= clipped;
	}
	void invalidateRetained() { m_retain = false; }
	eRect captureArea(const eRect& move) const {
		if (!m_retain || !covers(move))
			return m_bounds;
		return m_spareDirty | move;
	}
	void rotated(const eRect& move) {
		// The previous after-frame is now the next spare. It already holds
		// everything except changes made during this paint cycle.
		if (m_retain)
			m_spareDirty = (m_dirty | move) & m_bounds;
	}
	const eRect& dirty() const { return m_dirty; }
	// The after-frame and its damage can outlive an aborted gesture until
	// the preserved surface is current again. Restore at most once per cycle.
	struct BarRestore {
		unsigned int texture = 0;
		eRect damage;
	};
	BarRestore takeErase(unsigned int after);

	// A gesture ends: everything but the pending spec.
	void reset();
	void resetDamage();

private:
	bool m_pending = false;
	gSelectionSpec m_pending_spec;
	gAnimationToken m_pending_completion;

	bool m_repaint_pending = false;
	bool m_scene_paint_started = false;
	bool m_before_ready = false;
	unsigned int m_before_texture = 0;

	eRect m_bounds;
	eRect m_damage;
	bool m_bar_erased = false;
	eRect m_dirty;
	bool m_retain = false;
	eRect m_spareDirty;
};

#endif
