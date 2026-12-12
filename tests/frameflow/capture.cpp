#include <lib/gdi/grendertest.h>
#include <cassert>
#include <iostream>

int main()
{
	assert(!gRenderTest::captureTime());
	assert(gRenderTest::startCapture(2));
	assert(!gRenderTest::startCapture());
	const auto submitted = gRenderTest::captureTime();
	assert(submitted);
	gRenderTest::recordDequeue(submitted, 12);
	gRenderTest::recordDequeue(submitted, 3);

	gRenderTestFrame frame{};
	frame.values[gRenderTestFrame::endUs] = gRenderTest::captureTime();
	frame.values[34] = 1920 * 1080;
	frame.values[gRenderTestFrame::eventStartUs] = submitted;
	gRenderTest::recordFrame(frame);
	frame.values[gRenderTestFrame::eventStartUs] = 0;
	gRenderTest::recordFrame(frame);
	gRenderTest::recordFrame(frame);
	gRenderTest::recordGpu(submitted, 24000);
	gRenderTest::recordGpu(1, 99999);
	std::cout << gRenderTest::stopCapture() << '\n';
	assert(!gRenderTest::captureTime());
}
