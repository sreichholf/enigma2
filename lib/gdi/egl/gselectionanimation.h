#ifndef __lib_gdi_egl_gselectionanimation_h
#define __lib_gdi_egl_gselectionanimation_h

#include <lib/gdi/egl/ganimationeffects.h>
#include <utility>

class gEGLDC;
struct gAnimationFrame;

// Geometry and style of one listbox focus move.
struct gSelectionSpec : gSelectionMove {
	gBarStyle bar;

	// ePtr has copy-only assignment. Transfer the vector separately so the
	// generated copy assignment only handles the fixed-size fields and pixmap.
	void takeFrom(gSelectionSpec& other) {
		std::vector<gRGB> gradient;
		gradient.swap(other.bar.gradient);
		*this = other;
		bar.gradient.swap(gradient);
	}
};

// Listbox focus animation. The event renderer drives advance() once per composed
// frame and the synchronous renderer calls compose() with an eased progress.
class gSelectionAnimation : public gAnimationEffect {
public:
	struct Step {
		bool reached = false;
		bool landing = false;
	};

	gSelectionAnimation() = default;
	explicit gSelectionAnimation(gSelectionSpec spec) : m_spec(std::move(spec)) {}

	// The animation speed setting is policy for the selection model.
	static void setSpeed(int speed);
	static int rowDurationMs();
	static int span(const eRect& from, const eRect& to);
	static int distance(const eRect& first, const eRect& second);
	static int durationMs(int distance_px, int span_px);

	const eRect& from() const { return m_spec.from; }
	const eRect& to() const { return m_spec.to; }
	const eRect& bounds() const { return m_spec.bounds; }
	bool wrapped() const { return m_spec.wrapped; }
	unsigned long long source() const { return m_spec.source; }

	// Event mode: start a gesture, then advance once per composed frame.
	void start(unsigned long long now_us);
	void retarget(gSelectionSpec& spec, unsigned long long now_us);
	Step advance(unsigned long long now_us);
	// Synchronous per-chunk mode: compose(frame.progress) drives the bar.
	void startSync() { m_sync = true; }

#ifdef ENABLE_GLES_TESTLAB
	const gSelectionMove::Timing& timing() const { return m_spec.timing; }
	unsigned long long takePressSample() {
		const auto press = m_sampled ? 0 : m_spec.press_us;
		m_sampled = true;
		return press;
	}
#endif
	const eRect& moving() const { return m_moving; }
	bool reached() const { return m_reached; }
	float velocity() const { return m_velocity; }
	float intervalMs() const { return m_interval_ms; }
	unsigned long long pressUs() const { return m_spec.press_us; }
	unsigned long long previousPressUs() const { return m_spec.previous_press_us; }
	// Milliseconds until the next frame, bounded to 1..16 except for the single
	// held refresh after a wrap landing.
	float nextFrameDelayMs() const;

	bool isSelection() const override { return true; }
	gAnimationEasing easing() const override { return gAnimationEasingSmoothStep; }
	eRect damage() const override { return m_spec.from | m_spec.to; }
	void compose(gEGLDC& dc, const gAnimationFrame& frame) const override;

private:
	static float wrapVelocity(float distance_px, int row_px);
	static float repeatVelocity(float distance_px, int row_px, float interval_ms, float configured);

	gSelectionSpec m_spec;
#ifdef ENABLE_GLES_TESTLAB
	bool m_sampled = false;
#endif
	bool m_sync = false;

	float m_x = 0.0f;
	float m_y = 0.0f;
	float m_target_x = 0.0f;
	float m_target_y = 0.0f;
	float m_velocity = 0.0f;
	float m_configured_velocity = 0.0f;
	unsigned long long m_target_us = 0;
	unsigned long long m_last_frame_us = 0;
	bool m_wrap_landing = false;
	bool m_landing_pending = false;
	bool m_snap_after_landing = false;
	bool m_landing_hold = false;
	float m_landing_x = 0.0f;
	float m_landing_y = 0.0f;
	bool m_reached = false;
	float m_interval_ms = 0.0f;
	eRect m_moving;
};

#endif
