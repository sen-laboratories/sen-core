/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Entry.h>

#include <atomic>
#include <functional>
#include <vector>

#include <sen/SenAccess.h>

namespace sen {
namespace access {

/** What setting a level did. */
struct Outcome {
	int32	changed = 0;		///< files and folders that got the level (or lost the attribute, for public)
	int32	unchanged = 0;		///< those that had it already
	int32	failed = 0;			///< those that could not be written (a volume that is read-only or has no attributes)
};

/** called now and then with what has been done so far; false stops */
typedef std::function<bool(const Outcome&)> Progress;

/**
 * The level that a file has now: what its attribute says, public if it has none.
 */
Level LevelOf(const entry_ref& ref);

/** The level of a file or folder only, not of what is inside. @return B_OK, or the error of writing the attribute */
status_t SetLevel(const entry_ref& ref, Level level, bool* changed);

/**
 * Sets the level of each of the refs and, if @p recursive, of everything inside the folders among them (folders and files; links are left alone, and so is what they lead to).
 * A link among the refs themselves stands for what it leads to. Public is stored as no attribute at all: that is what a thing without a level is.
 * @param progress optional; called about every 50 items
 * @return B_OK, or B_CANCELED if progress said stop
 */
status_t SetLevels(const std::vector<entry_ref>& refs, Level level, bool recursive, Outcome* outcome, const Progress& progress = Progress());

}	// namespace access
}	// namespace sen
