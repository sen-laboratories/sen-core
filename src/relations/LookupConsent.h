/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file LookupConsent.h
 * @brief What the request that is being worked on allows to be looked up online (header only).
 *
 * A plugin that may send things somewhere is asked about a restricted or private file only with a yes of the user: one that came with the request, or one that is asked for here. A
 * request is worked on in one thread (the channel of its plugin), so what it says is kept for that thread. In the thread that the server answers in nothing is asked: it must not wait.
 */

#include <Application.h>
#include <Message.h>
#include <Roster.h>

#include <algorithm>
#include <vector>

#include <sen/SenMessages.h>
#include <sen/SenPrivacy.h>

#include "../server/LookupQuestion.h"

namespace sen {
namespace consent {

class Scope {
public:
	Scope(const BMessage& request)
		:
		fAllowed(request.GetBool(sen::key::kLookupAllowed, false)),
		fNoQuestion(request.GetBool(sen::key::kNoQuestion, false)),
		fBefore(Current())
	{
		Current() = this;
	}

	~Scope() { Current() = fBefore; }

	static Scope*& Current()
	{
		static thread_local Scope* current = NULL;
		return current;
	}

	/** whether something was held back while the request was worked on */
	bool HeldBack() const { return fHeldBack; }

	/**
	 * Whether the plugin of @p signature may be asked about @p file. @p allowed gets whether the user has said yes for it, which the request to the plugin says, too.
	 */
	static bool MayAsk(const char* signature, const entry_ref& file, bool* allowed)
	{
		*allowed = false;
		entry_ref plugin;
		if (be_roster->FindApp(signature, &plugin) == B_OK && sen::privacy::IsLocalOnly(plugin))
			return true;
		if (sen::privacy::LookupLevel(file) == sen::access::kPublic)
			return true;
		Scope* scope = Current();
		if (scope == NULL) {
			return false;
		}
		if (scope->fAllowed || std::find(scope->fAllowedFiles.begin(), scope->fAllowedFiles.end(), file) != scope->fAllowedFiles.end()) {
			*allowed = true;
			return true;
		}
		const bool canAsk = !scope->fNoQuestion && !scope->fRefused && (be_app == NULL || be_app->Thread() != find_thread(NULL));
		if (canAsk && sen::consent::Ask(sen::consent::Question(std::vector<entry_ref>(1, file)))) {
			scope->fAllowedFiles.push_back(file);
			*allowed = true;
			return true;
		}
		// (a no counts for the whole request: it is not asked a second time)
		scope->fRefused = scope->fRefused || canAsk;
		scope->fHeldBack = true;
		return false;
	}

private:
	bool					fAllowed;
	bool					fNoQuestion;
	bool					fRefused = false;
	bool					fHeldBack = false;
	std::vector<entry_ref>	fAllowedFiles;
	Scope*					fBefore;
};

}	// namespace consent
}	// namespace sen
