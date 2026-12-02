// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>

namespace Platform
{
	struct FullscreenLayout
	{
		float x, y, w, h;
	};

	inline FullscreenLayout GetFullscreenLayout(int gameW, int gameH, int windowW, int windowH)
	{
		if (gameW <= 0 || gameH <= 0 || windowW <= 0 || windowH <= 0)
			return { 0, 0, float(windowW), float(windowH) };
		const float scale = (std::min)(float(windowW) / gameW, float(windowH) / gameH);
		const float w = gameW * scale, h = gameH * scale;
		return { (windowW - w) * 0.5f, (windowH - h) * 0.5f, w, h };
	}
}
