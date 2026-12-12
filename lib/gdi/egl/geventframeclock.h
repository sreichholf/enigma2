#pragma once

// A display rate is optional. Unknown rates keep the backend's original
// adaptive selection delay and 16 ms window timer.
class gEventFrameClock {
public:
	static unsigned int periodUs(unsigned int numerator, unsigned int denominator)
	{
		if (!numerator || !denominator || numerator < 20ULL * denominator || numerator > 240ULL * denominator)
			return 0;
		return (1000000ULL * denominator + numerator / 2) / numerator;
	}

	static unsigned int configuredPeriod(const char* milliHz)
	{
		unsigned int value = 0;
		if (!milliHz)
			return 0;
		for (; *milliHz; ++milliHz) {
			if (*milliHz < '0' || *milliHz > '9' || value > 24000)
				return 0;
			value = value * 10 + (*milliHz - '0');
		}
		return periodUs(value, 1000);
	}

	void start(unsigned int period) { m_period = period; }
	bool paced() const { return m_period != 0; }
	unsigned long long missedSlots(unsigned long long lateUs) const {
		return m_period ? lateUs / m_period : 0;
	}

	// Only called after a complete repaint. Keep the pending wakeup when
	// multiple targets or live repaints arrive within one display interval.
	bool defer(unsigned long long due, unsigned long long now) const
	{
		return paced() && due > now;
	}

	unsigned long long next(unsigned long long due, unsigned long long started, unsigned int fallback) const
	{
		if (!m_period)
			return started + fallback;
		// Keep the phase across small wakeup delays. Rebase after a long
		// stall rather than issuing a burst of catch-up presentations.
		if (!due || started < due || started - due >= m_period / 2)
			return started + m_period;
		return due + m_period;
	}

private:
	unsigned int m_period = 0;
};
