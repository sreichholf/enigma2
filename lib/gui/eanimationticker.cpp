#include <lib/gui/eanimationticker.h>
#include <lib/base/ebase.h>
#include <utility>

eAnimationTicker::eAnimationTicker()
{
}

eAnimationTicker::~eAnimationTicker()
{
	stop();
}

void eAnimationTicker::start(int durationMs, gAnimationEasing easing, Step step, bool loop, bool yoyo)
{
	if (m_timer)
		m_timer->stop();
	++m_generation;
	m_step = std::move(step);
	const unsigned long long now = gAnimationNowUs();
	m_clock.start(now, durationMs, easing, loop, yoyo);
	m_active = true;
	const gAnimationState state = m_clock.sample(now);
	m_t = state.t;
	m_value = state.value;
	if (state.done)
		m_active = false;
	const unsigned int generation = m_generation;
	auto immediate = m_step; /* local copy: the step may restart us */
	if (immediate)
		immediate(m_t, m_value);
	if (generation != m_generation || !m_active)
		return;
	if (!m_timer) {
		m_timer = eTimer::create(eApp);
		CONNECT(m_timer->timeout, eAnimationTicker::tick);
	}
	m_timer->start(16, false);
}

void eAnimationTicker::stop()
{
	/* m_step stays: a running step may call stop(), and calls use a local copy. */
	if (m_timer)
		m_timer->stop();
	m_clock.stop();
	m_active = false;
}

void eAnimationTicker::tick()
{
	const gAnimationState state = m_clock.sample(gAnimationNowUs());
	m_t = state.t;
	m_value = state.value;
	const unsigned int generation = m_generation;
	auto step = m_step; /* local copy: the step may restart or stop us */
	if (step)
		step(m_t, m_value);
	if (state.done && generation == m_generation)
		stop();
}
