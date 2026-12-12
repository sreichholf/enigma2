#include <lib/gdi/region.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <new>

// Standalone build of the production region and rectangle code.
int debugLvl = 0;
void eDebugImpl(int, const char*, ...) { std::abort(); }

static size_t allocations = 0;
void* operator new(size_t bytes)
{
	++allocations;
	if (void* p = std::malloc(bytes ? bytes : 1))
		return p;
	throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

static void compare(const gRegion& a, const eRect& box)
{
	const gRegion b(box);
	gRegion reference;
	reference.intersect(a, b);
	const gRegion direct = a & box;
	assert(reference == direct && reference.extends == direct.extends);
	gRegion inplace = a;
	inplace &= b;
	assert(reference == inplace && reference.extends == inplace.extends);
}

int main()
{
	std::vector<eRect> boxes;
	for (int x : {-3, 0, 1, 4})
		for (int y : {-2, 0, 3})
			for (int w : {-1, 0, 1, 3, 6})
				for (int h : {-1, 0, 1, 2, 7})
					boxes.emplace_back(x, y, w, h);
	for (const auto& a : boxes) {
		const gRegion single(a);
		gRegion self = single;
		self &= self;
		assert(self == single && self.extends == single.extends);
		const auto multi = single | gRegion(eRect(8, 8, 3, 4));
		for (const auto& b : boxes) {
			compare(single, b);
			compare(multi, b);
		}
	}
	gRegion row(eRect(0, 0, 900, 60));
	const gRegion clip(eRect(1, 0, 899, 60));
	const auto before = allocations;
	for (int i = 0; i < 10000; ++i)
		row &= clip;
	std::printf("10000 in-place single rectangle clips: %zu allocations\n", allocations - before);
	assert(allocations == before);
	assert(row == clip);
}
