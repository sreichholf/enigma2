#include <lib/gdi/grendertest.h>
#include <cassert>
#include <iostream>

int main()
{
	assert(!gRenderTest::submissionTime());
	assert(gRenderTest::startCapture(2));
	assert(!gRenderTest::startCapture());
	const auto submitted = gRenderTest::submissionTime();
	assert(submitted);
	gRenderTest::recordDequeue(submitted, 12);
	gRenderTest::recordDequeue(submitted, 3);

	gRenderTestFrame frame{};
	frame.values[0] = gRenderTest::submissionTime();
	frame.values[34] = 1920 * 1080;
	gRenderTest::recordFrame(frame);
	gRenderTest::recordFrame(frame);
	gRenderTest::recordFrame(frame);
	std::cout << gRenderTest::stopCapture() << '\n';
	assert(!gRenderTest::submissionTime());
}
