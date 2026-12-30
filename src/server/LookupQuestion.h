/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file LookupQuestion.h
 * @brief The question before restricted or private files are looked up online (header only). One question for all the files of a request; the answer counts for that request alone.
 */

#include <Alert.h>
#include <Entry.h>
#include <String.h>

#include <vector>

#include <sen/SenPrivacy.h>

namespace sen {
namespace consent {

/** The question about @p files, which are restricted or private. */
inline BString
Question(const std::vector<entry_ref>& files)
{
	BString text;
	if (files.size() == 1) {
		text << "\"" << files.front().name << "\" is " << (sen::privacy::LookupLevel(files.front()) == sen::access::kPrivate ? "private" : "restricted")
			<< ". Look it up online anyway?";
	} else {
		text << static_cast<int32>(files.size()) << " of these files are private or restricted. Look them up online anyway?";
	}
	return text;
}

/** Asks and waits for the answer: not to be called in the thread that the server answers requests in. */
inline bool
Ask(const BString& question)
{
	BAlert* alert = new BAlert("lookup", question.String(), "Look up", "Cancel", NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
	alert->SetShortcut(1, B_ESCAPE);
	alert->SetDefaultButton(alert->ButtonAt(1));
	return alert->Go() == 0;
}

}	// namespace consent
}	// namespace sen
