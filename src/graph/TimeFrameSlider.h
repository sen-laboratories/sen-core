/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Slider.h>

#include "TimeFrame.h"

namespace sen {
namespace graph {

/** A slider over the time frames that tells which one it is at in words ("Last month") above the thumb. It has no labels at its ends: the one on the right would say the same as that. */
class TimeFrameSlider : public BSlider {
public:
	TimeFrameSlider(const char* name, const char* label, BMessage* message)
		:
		BSlider(name, label, message, 0, kTimeFrameCount - 1, B_HORIZONTAL, B_BLOCK_THUMB)
	{
		SetHashMarks(B_HASH_MARKS_BOTH);
		SetHashMarkCount(kTimeFrameCount);
		SetKeyIncrementValue(1);
		SetValue(kTimeFrameEverything);
	}

	virtual const char* UpdateText() const
	{
		const int value = Value();
		return kTimeFrames[value >= 0 && value < kTimeFrameCount ? value : kTimeFrameEverything].label;
	}

	/** the time from which things count now, 0 for no limit */
	time_t Since() const { return SinceOf(Value(), time(NULL)); }
};

}	// namespace graph
}	// namespace sen
