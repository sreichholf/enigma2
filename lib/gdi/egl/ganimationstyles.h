#pragma once

#include <lib/gdi/erect.h>

// Window animation styles 0..23 as data: one transform per preset plus the
// capability flags the renderer needs before it can pick a fast path.

struct gWindowAnimationParams {
	float x, y, w, h;
	float alpha;
	float scale_x, scale_y;
	float anchor_x, anchor_y;
	float progress, hidden;
	const eRect* source;
	float screen_w, screen_h;
	bool small_dialog, large_window, bottom_panel, top_panel, left_panel, right_panel;
};

struct gWindowAnimationPreset {
	void (*apply)(gWindowAnimationParams&);
	bool compact_eligible;
	bool striped;
};

constexpr int gWindowAnimationPresetCount = 24; // ids 0..23

const gWindowAnimationPreset& windowAnimationPreset(int id);
bool windowAnimationIsCompact(int id);
bool windowAnimationIsStriped(int id);
