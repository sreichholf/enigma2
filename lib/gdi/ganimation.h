#ifndef __lib_gdi_ganimation_h
#define __lib_gdi_ganimation_h

#include <lib/gdi/erect.h>

// Progress is wall-clock based so frame timing never changes motion, and the clock stays GL-free so non-EGL builds share it.

enum gAnimationEasing {
	gAnimationEasingLinear,
	gAnimationEasingSmoothStep,
	gAnimationEasingEaseOut,
};

float gAnimationEase(gAnimationEasing easing, float t);

unsigned long long gAnimationNowUs();

// One listbox focus move, as the listbox reports it and the renderer animates it.
struct gSelectionMove {
#ifdef ENABLE_GLES_TESTLAB
	struct Timing {
		unsigned long long invalidatedUs = 0;
		unsigned long long submittedUs = 0;
		unsigned long long dispatchedUs = 0;
	} timing;
#endif
	eRect from, to;
	// The selection index wrapped past the list end in the key's direction.
	bool wrapped = false;
	// Lifetime token of the sending listbox and its newest press stamps.
	unsigned long long source = 0;
	unsigned long long press_us = 0;
	unsigned long long previous_press_us = 0;
	// Key-driven moves coalesced into this paint, independent of rows skipped.
	unsigned int key_presses = 0;
	// The listbox on screen. A renderer without a scene texture copies and
	// redraws only inside it, so every row the bar can reach must lie within.
	eRect bounds;
};

struct gAnimationState {
	float t = 1.0f;
	float value = 1.0f;
	bool done = true;
	unsigned long long iteration = 0;
};

/* Progress follows the wall clock. sample() is read-only, so it is safe to call at paint time.
   A looping clock never reports done; the owner must call stop() to end it. yoyo reverses
   direction on every other iteration, and iteration counts completed cycles. */
class gAnimationClock {
public:
	void start(unsigned long long nowUs, int durationMs, gAnimationEasing easing = gAnimationEasingSmoothStep, bool loop = false, bool yoyo = false);
	void stop();
	gAnimationState sample(unsigned long long nowUs) const;

private:
	unsigned long long m_startUs = 0;
	int m_durationMs = 0;
	gAnimationEasing m_easing = gAnimationEasingSmoothStep;
	bool m_loop = false;
	bool m_yoyo = false;
	bool m_active = false;
};

#endif
