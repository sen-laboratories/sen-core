/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Slider.h>

#include "TimeFrame.h"

namespace sen {
namespace graph {

/** A slider over the time frames that tells which one it is at in words ("Last month") above the thumb, as the sliders of the settings do with their ends */
class TimeFrameSlider : public BSlider {
public:
	TimeFrameSlider(const char* name, const char* label, BMessage* message)
		:
		BSlider(name, label, message, 0, kTimeFrameCount - 1, B_HORIZONTAL, B_BLOCK_THUMB)
	{
		SetHashMarks(B_HASH_MARKS_BOTH);
		SetHashMarkCount(kTimeFrameCount);
		SetKeyIncrementValue(1);
		SetLimitLabels(kTimeFrames[0].label, kTimeFrames[kTimeFrameCount - 1].label);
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
