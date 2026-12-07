#include <lib/gdi/egl/gegldc.h>

void gEGLDC::composeCompactWindowFrame(const gAnimationFrame& frame) {
	const eRect fullFrame(0, 0, m_width, m_height);
	const float visible = frame.show ? frame.progress : 1.0f - frame.progress;
	float alpha = visible;
	const eRect moving = animatedWindowDestRect(frame.source, visible, frame.show, frame.style, &alpha);
	drawCopiedFrameTexture(m_scene_frame_texture, fullFrame, fullFrame, 1.0f, false);
	if (frame.show)
		drawCompactTexture(frame.before, frame.source, 1.0f, false);
	drawCompactTexture(frame.show ? frame.after : frame.before, moving, alpha, true);
}

void gEGLDC::composeSelectionFrame(const gAnimationFrame& frame) {
	if (!frame.selection)
		return;
	const eRect fullFrame(0, 0, m_width, m_height);
	const gSelectionTransition& selection = *frame.selection;
	const eRect& from = selection.from;
	const eRect& to = selection.to;
	const eRect moving(from.x() + (int)((to.x() - from.x()) * frame.progress), from.y() + (int)((to.y() - from.y()) * frame.progress), from.width(), from.height());
	// Outside the damage rect the preserved frame already holds this content.
	const eRect base = frame.damage.empty() ? fullFrame : frame.damage;
	drawCopiedFrameTexture(frame.after, base, base, 1.0f, false);
	// The new frame already contains the old row unselected. Restore the
	// destination from the old frame as well, then animate only the focus bar.
	drawCopiedFrameTexture(frame.before, to, to, 1.0f, false);
	drawSelectionBar(moving, selection);
	// Inside the old and new row the bar is taken from the frame that shows
	// that row selected, so the row text stays on top of the bar.
	const eRect movingFrom = moving & from;
	const eRect movingTo = moving & to;
	if (!movingFrom.empty())
		drawCopiedFrameTexture(frame.before, movingFrom, movingFrom, 1.0f, false);
	if (!movingTo.empty())
		drawCopiedFrameTexture(frame.after, movingTo, movingTo, 1.0f, false);
}

void gEGLDC::composeWindowFrame(const gAnimationFrame& frame) {
	const float visible = frame.show ? frame.progress : 1.0f - frame.progress;
	if (!frame.damage.empty()) {
		drawCopiedFrameTexture(frame.show ? frame.before : frame.after, frame.damage, frame.damage, 1.0f, false);
		drawAnimatedWindowTexture(frame.show ? frame.after : frame.before, frame.source, visible, frame.show, frame.style);
		return;
	}
	const eRect fullFrame(0, 0, m_width, m_height);
	drawCopiedFrameTexture(frame.show ? frame.before : frame.after, fullFrame, fullFrame, 1.0f, false);
	drawAnimatedWindowTexture(frame.show ? frame.after : frame.before, frame.source, visible, frame.show, frame.style);
}
