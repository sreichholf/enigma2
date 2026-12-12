#include <lib/gdi/egl/gegldc.h>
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
	gSelectionGesture gesture;
	auto old = std::make_shared<gAnimationCompletion>();
	auto current = std::make_shared<gAnimationCompletion>();
	gSelectionSpec spec;
	spec.source = 7;
	spec.from = eRect(0, 0, 800, 60);
	spec.to = eRect(0, 60, 800, 60);
	spec.press_us = 100000;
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
	gSelectionAnimation animation(std::move(next));
	animation.start(100000);
	assert(animation.takePressSample() == 100000 && !animation.takePressSample());
	animation.advance(130000);
	assert(animation.moving().y() > 0 && animation.moving().y() < 60);
	gSelectionSpec repeated;
	repeated.from = animation.to();
	repeated.to = eRect(0, 240, 800, 60);
	repeated.key_presses = 3;
	repeated.press_us = 135000;
	animation.retarget(repeated, 140000);
	assert(animation.takePressSample() == 135000);
	assert(animation.advance(140000).reached);
	assert(animation.moving() == animation.to());
	completeAnimation(token);
	assert(current->done);
}
