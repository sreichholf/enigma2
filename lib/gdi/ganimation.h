#ifndef __lib_gdi_ganimation_h
#define __lib_gdi_ganimation_h

// Progress is wall-clock based so frame timing never changes motion, and the clock stays GL-free so non-EGL builds share it.

enum gAnimationEasing {
	gAnimationEasingLinear,
	gAnimationEasingSmoothStep,
	gAnimationEasingEaseOut,
	gAnimationEasingEaseIn,
};

float gAnimationEase(gAnimationEasing easing, float t);

unsigned long long gAnimationNowUs();

struct gAnimationState {
	float t = 1.0f;
	float value = 1.0f;
	bool done = true;
	unsigned int iteration = 0;
};

class gAnimationClock {
public:
	void start(unsigned long long nowUs, int durationMs, gAnimationEasing easing = gAnimationEasingSmoothStep, bool loop = false, bool yoyo = false);
	void stop();
	bool active() const { return m_active; }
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
