/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "AccessApply.h"

#include <Directory.h>
#include <Node.h>
#include <String.h>

#include <string.h>

namespace sen {
namespace access {

namespace {

const int kMaxDepth = 64;
const int kReportEvery = 50;

struct Job {
	Level			level;
	Outcome*		outcome;
	Progress		progress;
	bool			stopped = false;
	int				sinceReport = 0;

	void
	Count(status_t result, bool changed)
	{
		if (result != B_OK)
			outcome->failed++;
		else if (changed)
			outcome->changed++;
		else
			outcome->unchanged++;
		if (progress && ++sinceReport >= kReportEvery) {
			sinceReport = 0;
			if (!progress(*outcome))
				stopped = true;
		}
	}
};


void
Walk(const entry_ref& ref, bool recursive, int depth, Job* job)
{
	if (job->stopped)
		return;
	bool changed = false;
	const status_t result = SetLevel(ref, job->level, &changed);
	job->Count(result, changed);

	if (!recursive || depth >= kMaxDepth)
		return;
	BEntry entry(&ref, false);
	if (entry.InitCheck() != B_OK || entry.IsSymLink() || !entry.IsDirectory())
		return;
	BDirectory directory(&ref);
	entry_ref child;
	while (!job->stopped && directory.GetNextRef(&child) == B_OK) {
		BEntry childEntry(&child, false);
		if (childEntry.InitCheck() != B_OK || childEntry.IsSymLink())
			continue;
		Walk(child, true, depth + 1, job);
	}
}

}	// namespace


Level
LevelOf(const entry_ref& ref)
{
	BNode node(&ref);
	BString text;
	if (node.InitCheck() != B_OK || node.ReadAttrString(kAttribute, &text) != B_OK)
		return kPublic;
	return Parse(text.String());
}


status_t
SetLevel(const entry_ref& ref, Level level, bool* changed)
{
	if (changed != NULL)
		*changed = false;
	BNode node(&ref);
	status_t result = node.InitCheck();
	if (result != B_OK)
		return result;

	BString text;
	const bool has = node.ReadAttrString(kAttribute, &text) == B_OK;
	if (level == kPublic) {
		// (public is what a thing without the attribute is)
		if (!has)
			return B_OK;
		result = node.RemoveAttr(kAttribute);
	} else {
		if (has && Parse(text.String()) == level && text == Key(level))
			return B_OK;
		BString key(Key(level));
		const ssize_t written = node.WriteAttrString(kAttribute, &key);
		result = written < 0 ? static_cast<status_t>(written) : B_OK;
	}
	if (result == B_OK && changed != NULL)
		*changed = true;
	return result;
}


status_t
SetLevels(const std::vector<entry_ref>& refs, Level level, bool recursive, Outcome* outcome, const Progress& progress)
{
	Job job;
	job.level = level;
	job.outcome = outcome;
	job.progress = progress;
	for (const entry_ref& given : refs) {
		// (a link among the refs is what it leads to)
		entry_ref ref = given;
		BEntry entry(&given, true);
		if (entry.InitCheck() == B_OK)
			entry.GetRef(&ref);
		Walk(ref, recursive, 0, &job);
		if (job.stopped)
			return B_CANCELED;
	}
	if (progress)
		progress(*outcome);
	return B_OK;
}

}	// namespace access
}	// namespace sen
