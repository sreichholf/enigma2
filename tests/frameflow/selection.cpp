#include <lib/gdi/egl/gegldc.h>
#include <lib/gui/elistbox.h>
#include <cassert>
#include <cstdlib>

int debugLvl = 0;
void eDebugImpl(int, const char*, ...) { std::abort(); }
bool e2eglTraceGlEnabled() { return false; }
// Only the clock and gesture state run here. Drawing requires a GL context.
void gEGLDC::drawCopiedFrameTexture(GLuint, const eRect&, const eRect&, float, bool) { std::abort(); }
void gEGLDC::drawBar(const eRect&, const gBarStyle&) { std::abort(); }

int main()
{
	eListboxSelectionPaint paint;
	assert(paint.mayAnimate());
	paint.move = true;
	paint.invalidateGeometry();
	assert(!paint.move);
	// The renderer's before-frame still shows the old geometry; a later key
	// press in the same paint cycle snaps instead of gliding.
	assert(!paint.mayAnimate());
	const auto cancel = paint.take();
	assert(cancel.cancel && !cancel.move);
	assert(!paint.cancel && !paint.move && paint.mayAnimate());
	paint.move = true;
	const auto move = paint.take();
	assert(!move.cancel && move.move);
	// A cancel sent directly (new content, hide) also blocks moves until the
	// next paint, without sending a second cancel.
	paint.move = true;
	paint.cancelled();
	assert(!paint.mayAnimate() && !paint.move);
	const auto sent = paint.take();
	assert(!sent.cancel && !sent.move && paint.mayAnimate());
	// Scrolling by one row at the list end keeps the selection rect but not
	// the rows around it.
	const eListboxSelectionGeometry scrolled{eRect(0, 420, 800, 60), 0, 0, eSize(800, 480)};
	assert(scrolled != (eListboxSelectionGeometry{eRect(0, 420, 800, 60), 1, 0, eSize(800, 480)}));
	assert(scrolled != (eListboxSelectionGeometry{eRect(0, 420, 800, 60), 0, 0, eSize(800, 540)}));
	assert(scrolled == (eListboxSelectionGeometry{eRect(0, 420, 800, 60), 0, 0, eSize(800, 480)}));

	gSelectionGesture gesture;
	gesture.markRepaint(); // a spec arrived before the first drawing command
	assert(gesture.needsBeforeCapture());
	gesture.clearBefore(); // failed copy
	assert(!gesture.needsBeforeCapture()); // never snapshot partially painted rows
	gesture.endCycle();
	assert(gesture.needsBeforeCapture());
	gesture.setBefore(12);
	gesture.endCycle();
	assert(!gesture.needsBeforeCapture());
	assert(gesture.takeBefore() == 12);
	gesture.reset();
	assert(!gesture.beforeReady() && gesture.needsBeforeCapture());
	gesture.reset();
	const eRect list(0, 0, 800, 1200);
	auto row = [](int y) { return eRect(0, y, 800, 60); };
	gesture.beginDamage(list, row(0) | row(60));
	// Before a swap the previous bar must still be restored. Only after a
	// successful swap can we retire the part already matching the after-frame.
	for (int direction : {1, -1}) {
		int y = direction == 1 ? 0 : 1140;
		for (int i = 0; i < 19; ++i) {
			const auto target = row(y + direction * 60);
			gesture.addDamage(row(y) | target);
			for (int step = 0; step < 4; ++step) {
				const auto previous = row(y);
				y += direction * 15;
				assert(gesture.damage().contains(previous));
				assert(gesture.damage().contains(row(y)));
				gesture.retireDamage(row(y), target);
				assert(gesture.damage() == (row(y) | target));
				assert(gesture.damage().height() <= 120);
			}
			assert(gesture.takeErase(11).texture == 11 && !gesture.takeErase(11).texture);
			gesture.endCycle();
		}
	}
	gesture.addDamage(row(0) | row(1140));
	gesture.retireDamage(row(500), row(1140));
	assert(gesture.damage().contains(row(500)));
	const auto original = gesture.damage();
	gesture.retireDamage(row(-5), row(0));
	assert(gesture.damage() == original);
	// An abort may have to restore after releasing the gesture. A second
	// abort after the paint already erased the bar must leave new rows alone.
	const auto damage = gesture.damage();
	assert(!gesture.takeErase(0).texture);
	const auto restore = gesture.takeErase(17);
	assert(!gesture.takeErase(17).texture);
	gesture.reset();
	assert(gesture.damage().empty() && !gesture.takeErase(17).texture);
	assert(restore.texture == 17 && restore.damage == damage);
	// A spare is two paints old. Verify alternating updates against full
	// copies, including unrelated changes between selection specs.
	gesture.beginDamage(list, row(0) | row(60), true);
	int live[20] = {}, slots[2][20] = {};
	int spare = 0;
	for (int step = 1; step <= 19; ++step) {
		if (step == 6) {
			live[17] = slots[1 - spare][17] = 100;
			gesture.noteDirty(row(17 * 60));
			gesture.endCycle();
		}
		const auto move = row((step - 1) * 60) | row(step * 60);
		live[step - 1] = -step;
		live[step] = step;
		gesture.noteDirty(move);
		const auto copy = gesture.captureArea(move);
		if (step == 1)
			assert(copy == list);
		else if (step != 6)
			assert(copy.height() == 180);
		for (int i = 0; i < 20; ++i) {
			if (copy.contains(row(i * 60)))
				slots[spare][i] = live[i];
			assert(slots[spare][i] == live[i]);
		}
		gesture.rotated(move);
		spare = 1 - spare;
		gesture.endCycle();
	}
	gesture.invalidateRetained();
	assert(gesture.captureArea(row(600)) == list);
	gesture.reset();
	auto old = std::make_shared<gAnimationCompletion>();
	auto current = std::make_shared<gAnimationCompletion>();
	gSelectionSpec spec;
	spec.source = 7;
	spec.from = eRect(0, 0, 800, 60);
	spec.to = eRect(0, 60, 800, 60);
	spec.press_us = 100000;
	spec.timing = {100100, 100300, 100600};
	spec.bar.color = gRGB(0x00010203);
	for (unsigned int i = 0; i < 256; ++i)
		spec.bar.gradient.emplace_back((i << 24) | 0x010203);
	gesture.queue(spec, old);
	gesture.dropPending(8);
	assert(!old->done);
	const auto* storage = spec.bar.gradient.data();
	gesture.queue(std::move(spec), current);
	assert(old->done && !current->done);
	gAnimationToken token;
	gSelectionSpec next;
	assert(gesture.takePending(next, token));
	assert(token == current && !gesture.hasPending());
	assert(next.bar.gradient.data() == storage);
	const unsigned char minimum = (1.0f - 0.82f) * 255.0f;
	assert(next.bar.color.a == minimum);
	for (unsigned int i = 0; i < 256; ++i) {
		const auto& c = next.bar.gradient[i];
		assert(c.a == std::max<unsigned int>(i, minimum));
		assert((c.value & 0x00ffffff) == 0x010203);
	}
	{
		// A cancel without a source drops any list's pending move.
		auto dropped = std::make_shared<gAnimationCompletion>();
		gSelectionSpec other;
		other.source = 5;
		gesture.queue(std::move(other), dropped);
		gesture.dropPending(0);
		assert(dropped->done && !gesture.hasPending());
	}
	gSelectionAnimation animation(std::move(next));
	animation.start(100700);
	assert(animation.timing().invalidatedUs == 100100);
	assert(animation.timing().submittedUs == 100300);
	assert(animation.timing().dispatchedUs == 100600);
	// Advance across a missed presentation. Only the successful retry
	// samples this target, including when the retry is the final flip.
	animation.advance(115000);
	animation.advance(130000);
	assert(animation.takePressSample() == 100000 && !animation.takePressSample());
	assert(animation.moving().y() > 0 && animation.moving().y() < 60);
	gSelectionSpec repeated;
	repeated.from = animation.to();
	repeated.to = eRect(0, 240, 800, 60);
	repeated.key_presses = 3;
	repeated.press_us = 135000;
	animation.retarget(repeated, 140000);
	assert(animation.advance(140000).reached);
	assert(animation.takePressSample() == 135000 && !animation.takePressSample());
	assert(animation.moving() == animation.to());
	completeAnimation(token);
	assert(current->done);
}
