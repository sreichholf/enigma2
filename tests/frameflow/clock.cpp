#include <lib/gdi/egl/geventframeclock.h>
#include <cassert>

int main()
{
	gEventFrameClock clock;
	assert(!clock.paced());
	assert(!clock.defer(20000, 10000));
	assert(clock.next(12000, 13000, 8000) == 21000);
	assert(clock.next(12000, 13000, 16000) == 29000);
	assert(!clock.configuredPeriod(nullptr));
	assert(!clock.configuredPeriod("0"));
	assert(!clock.configuredPeriod("60Hz"));
	assert(!clock.configuredPeriod("60000x"));
	assert(!clock.configuredPeriod("999999999999999999999"));
	assert(!clock.periodUs(10, 0));
	assert(clock.configuredPeriod("50000") == 20000);
	assert(clock.configuredPeriod("59940") == 16683);
	assert(clock.periodUs(60000, 1001) == 16683);
	assert(clock.configuredPeriod("60000") == 16667);
	clock.start(20000);
	assert(clock.paced());
	assert(clock.missedSlots(19999) == 0);
	assert(clock.missedSlots(40000) == 2);
	const auto due = clock.next(80000, 80000, 16000);
	for (unsigned int now = 81000; now < 100000; now += 1000)
		assert(clock.defer(due, now));
	assert(!clock.defer(due, 100000));
	assert(!clock.defer(due, 110000));
	assert(clock.next(100000, 100700, 16000) == 120000);
	assert(clock.next(100000, 169000, 16000) == 189000);
	clock.start(0);
	assert(!clock.missedSlots(80000));
	assert(!clock.paced());
}
