#include <lib/gdi/egl/gselectionanimation.h>
#include <lib/gdi/egl/gegldc.h>
#include <lib/base/eerror.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {

int s_speed = 15;
constexpr int maxAnimatedRepeatRows = 2;

} // namespace

void gSelectionAnimation::setSpeed(int speed) {
	s_speed = std::clamp(speed, 1, 100);
}

int gSelectionAnimation::rowDurationMs() {
	return std::clamp(s_speed * 7, 90, 210);
}

int gSelectionAnimation::span(const eRect& from, const eRect& to) {
	return std::abs(to.x() - from.x()) > std::abs(to.y() - from.y())
		? from.width() : from.height();
}

int gSelectionAnimation::distance(const eRect& first, const eRect& second) {
	return std::max(std::abs(second.x() - first.x()), std::abs(second.y() - first.y()));
}

// Press stamps cover the whole batched move; the flush delta is the lower
// bound so a late flush slows the bar instead of over-speeding it.
static float computeIntervalMs(const gSelectionSpec& spec, unsigned long long flush_us, unsigned long long last_flush_us) {
	const unsigned long long press_us = (spec.press_us && spec.previous_press_us &&
		spec.press_us > spec.previous_press_us) ? spec.press_us - spec.previous_press_us : 0;
	const unsigned long long flush_delta = (last_flush_us && flush_us > last_flush_us) ?
		flush_us - last_flush_us : 0;
	const unsigned long long delta = std::max(press_us, flush_delta);
	return delta ? (float)delta / 1000.0f : 0.0f;
}

static bool repeatOverloaded(const gSelectionSpec& spec, float distance, int row, float interval_ms) {
	if (distance <= maxAnimatedRepeatRows * row)
		return false;
	if (spec.key_presses > maxAnimatedRepeatRows)
		return true;
	// A single key can skip hidden rows. Only a rapid repeat with more than
	// one extra row of existing lag should snap in this case.
	return spec.key_presses && interval_ms >= 1.0f &&
		interval_ms <= (float)gSelectionAnimation::rowDurationMs() &&
		distance > gSelectionAnimation::distance(spec.from, spec.to) + row;
}

int gSelectionAnimation::durationMs(int distance_px, int span_px) {
	const int distance = std::max(1, distance_px);
	const int axis = std::max(1, span_px);
	// The wrap time is 300 ms at the slowest setting (speed 30, 210 ms rows)
	// and scales with the row time; faster settings wrap proportionally faster.
	const int cap = rowDurationMs() * 300 / 210;
	return std::clamp(rowDurationMs() * distance / axis, 60, cap);
}

// A lone wrap is a long jump that should stay comparable to the synchronous
// path; longer distances use the same speed-scaled cap.
float gSelectionAnimation::wrapVelocity(float distance_px, int row_px) {
	const int duration = durationMs((int)std::lround(distance_px), row_px);
	return std::max(1.0f, distance_px) / (float)duration;
}

// The movement is clamped to the remaining distance each frame. Bound the
// distance used for acceleration so a key that skips hidden rows can still
// animate its move. A repeat with a backlog is handled by snapping instead.
float gSelectionAnimation::repeatVelocity(float distance_px, int row_px, float interval_ms, float configured) {
	if (interval_ms < 1.0f || interval_ms > (float)rowDurationMs()) {
		// A single press that skips hidden rows is a long move: bound it by the
		// distance-scaled duration, as the synchronous path does, instead of
		// running one row per row time.
		const int duration = durationMs((int)std::lround(distance_px), row_px);
		return std::max(configured, distance_px / (float)duration);
	}
	const float bounded_distance = std::min(distance_px, (float)(maxAnimatedRepeatRows * std::max(1, row_px)));
	return std::max(configured, bounded_distance / interval_ms);
}

void gSelectionAnimation::start(unsigned long long now_us) {
	m_sync = false;
	m_landing_pending = false;
	m_snap_after_landing = false;
	m_landing_hold = false;
	m_wrap_landing = false;
	m_reached = false;
	m_last_frame_us = now_us;
	m_x = m_spec.from.x();
	m_y = m_spec.from.y();
	m_target_x = m_spec.to.x();
	m_target_y = m_spec.to.y();

	const float interval_ms = computeIntervalMs(m_spec, now_us, 0);
	m_interval_ms = interval_ms;
	m_target_us = now_us;

	const int row = std::max(1, span(m_spec.from, m_spec.to));
	const float distance = (float)gSelectionAnimation::distance(m_spec.from, m_spec.to);
	m_configured_velocity = (float)row / (float)rowDurationMs();

	const bool rapid = interval_ms >= 1.0f && interval_ms <= (float)rowDurationMs();
	if ((m_spec.wrapped && rapid) || repeatOverloaded(m_spec, distance, row, interval_ms)) {
		// Compose the latest row immediately when a repeat cannot animate in time.
		m_x = m_spec.to.x();
		m_y = m_spec.to.y();
		m_velocity = m_configured_velocity;
	} else if (m_spec.wrapped) {
		// A lone wrap press: animate the sweep, capped like the synchronous path.
		// If a second spec follows before it lands, show the wrap row first.
		m_velocity = wrapVelocity(distance, row);
		m_wrap_landing = true;
	} else {
		m_velocity = repeatVelocity(distance, row, interval_ms, m_configured_velocity);
	}
}

void gSelectionAnimation::retarget(gSelectionSpec& spec, unsigned long long now_us) {
	// A from-rest wrap that is still animating has not shown its wrap row. A
	// second spec means a repeat: compose that row before following the new
	// target, so the first/last entry is actually seen.
	const bool landing = m_wrap_landing;
	const float wrap_x = m_target_x;
	const float wrap_y = m_target_y;
	m_wrap_landing = false;
	if (landing) {
		m_landing_pending = true;
		m_landing_x = wrap_x;
		m_landing_y = wrap_y;
		// The next advance composes the wrap row before moving; size the velocity
		// from that row, not from the interrupted sweep position.
		m_x = wrap_x;
		m_y = wrap_y;
	}

#ifdef ENABLE_GLES_TESTLAB
	m_sampled = false;
#endif
	m_reached = false;

	const float interval_ms = computeIntervalMs(spec, now_us, m_target_us);
	m_interval_ms = interval_ms;
	m_target_us = now_us;

	const int row = std::max(1, span(spec.from, spec.to));
	m_target_x = spec.to.x();
	m_target_y = spec.to.y();
	const float distance = std::max(std::abs(m_target_x - m_x), std::abs(m_target_y - m_y));
	const bool snapped = spec.wrapped || repeatOverloaded(spec, distance, row, interval_ms);
	// Keep the first wrap's landing frame before presenting a snapped target.
	m_snap_after_landing = landing && snapped;
	if (snapped) {
		m_x = spec.to.x();
		m_y = spec.to.y();
	}

	// The next ordinary spec animates from the snapped row.
	m_velocity = snapped
		? m_configured_velocity
		: repeatVelocity(distance, row, interval_ms, m_configured_velocity);

	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:listbox] target pos=%.1f,%.1f to=%d,%d interval_ms=%.1f velocity=%.3f snapped=%d wrapped=%d landed=%d",
			m_x, m_y, spec.to.x(), spec.to.y(), interval_ms, m_velocity,
			snapped ? 1 : 0, spec.wrapped ? 1 : 0, landing ? 1 : 0);
	m_spec.takeFrom(spec);
}

gSelectionAnimation::Step gSelectionAnimation::advance(unsigned long long now_us) {
	Step step;
	if (m_sync)
		return step;

	if (m_landing_pending) {
		// reached stays false for this frame so the renderer composes the wrap
		// row instead of taking the settle path.
		m_landing_pending = false;
		m_x = m_landing_x;
		m_y = m_landing_y;
		m_last_frame_us = now_us;
		m_reached = false;
		m_moving = eRect((int)std::lround(m_x), (int)std::lround(m_y),
			m_spec.from.width(), m_spec.from.height());
		step.landing = true;
		if (e2eglTraceGlEnabled())
			eDebug("[e2egl:listbox] frame pos=%.1f,%.1f target=%.1f,%.1f lag_px=%.1f",
				m_x, m_y, m_landing_x, m_landing_y, 0.0f);
		if (m_snap_after_landing) {
			// The next advance composes the snapped target and sets reached.
			// The following render finishes the gesture.
			m_x = m_target_x;
			m_y = m_target_y;
			m_snap_after_landing = false;
			m_landing_hold = true;
		}
		return step;
	}
	// A held landing already had its refresh; ordinary frames follow at once.
	m_landing_hold = false;

	// dt is the frame delta; cap it so a stalled frame does not teleport the bar.
	const float dt = m_last_frame_us
		? std::min(50.0f, (float)(now_us - m_last_frame_us) / 1000.0f) : 0.0f;
	m_last_frame_us = now_us;
	const float step_px = m_velocity * dt;
	const float dx = m_target_x - m_x;
	const float dy = m_target_y - m_y;
	m_x += std::max(-step_px, std::min(step_px, dx));
	m_y += std::max(-step_px, std::min(step_px, dy));
	if (std::abs(m_target_x - m_x) < 0.5f)
		m_x = m_target_x;
	if (std::abs(m_target_y - m_y) < 0.5f)
		m_y = m_target_y;
	m_reached = m_x == m_target_x && m_y == m_target_y;
	if (m_reached)
		m_wrap_landing = false;

	m_moving = eRect((int)std::lround(m_x), (int)std::lround(m_y),
		m_spec.from.width(), m_spec.from.height());
	step.reached = m_reached;
	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:listbox] frame pos=%.1f,%.1f target=%.1f,%.1f lag_px=%.1f",
			m_x, m_y, m_target_x, m_target_y,
			std::max(std::abs(m_target_x - m_x), std::abs(m_target_y - m_y)));
	return step;
}

float gSelectionAnimation::nextFrameDelayMs() const {
	// One refresh (20 ms covers 50 Hz panels) so the composed landing row is
	// actually presented; a 1 ms delay replaces it before the next scanout.
	if (m_landing_hold)
		return 20.0f;
	if (m_reached || m_sync)
		return 8.0f;
	if (m_velocity <= 0.0f)
		return 16.0f;
	const float remaining = std::max(std::abs(m_target_x - m_x), std::abs(m_target_y - m_y));
	return std::max(1.0f, std::min(16.0f, remaining / m_velocity));
}

void gSelectionAnimation::compose(gEGLDC& dc, const gAnimationFrame& frame) const {
	const eRect fullFrame(0, 0, dc.m_width, dc.m_height);
	const eRect moving = m_sync
		? eRect(m_spec.from.x() + (int)((m_spec.to.x() - m_spec.from.x()) * frame.progress),
			m_spec.from.y() + (int)((m_spec.to.y() - m_spec.from.y()) * frame.progress),
			m_spec.from.width(), m_spec.from.height())
		: m_moving;
	// Outside the damage rect the preserved frame already holds this content.
	const eRect base = frame.damage.empty() ? fullFrame : frame.damage;
	dc.drawCopiedFrameTexture(frame.after, base, base, 1.0f, false);
	// The new frame already contains the old row unselected. Restore the
	// destination from the old frame as well, then animate only the focus bar.
	dc.drawCopiedFrameTexture(frame.before, m_spec.to, m_spec.to, 1.0f, false);
	dc.drawBar(moving, m_spec.bar);
	// Inside the old and new row the bar is taken from the frame that shows
	// that row selected, so the row text stays on top of the bar.
	const eRect movingFrom = moving & m_spec.from;
	const eRect movingTo = moving & m_spec.to;
	if (!movingFrom.empty())
		dc.drawCopiedFrameTexture(frame.before, movingFrom, movingFrom, 1.0f, false);
	if (!movingTo.empty())
		dc.drawCopiedFrameTexture(frame.after, movingTo, movingTo, 1.0f, false);
}
