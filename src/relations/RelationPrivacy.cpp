/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * Private things in the answers of the server: while the current context is not private they are left out (see sen::contexts::ShowsPrivate()). The level is read from the
 * target itself, no index is used, so that nothing that was marked at any time is missed. A context is always listed, also a private one.
 */

#include "RelationHandler.h"

#include <sen/Sen.h>
#include <sen/SenAccess.h>
#include <sen/SenContexts.h>

#include "../config/SenConfigHandler.h"
#include "RelationSets.h"


bool
RelationHandler::ShowsPrivate(const BMessage* request)
{
	BMessage settings;
	fConfig->GetConfig(&settings);
	return sen::contexts::ShowsPrivate(*request, settings.GetString(sen::key::kCurrentContext, sen::config::kContextDefault));
}


/** Takes out of @p relations what is private: the targets that are, and the relations that have that level of their own. Their refs go from @p refs too. */
void
RelationHandler::DropPrivate(BMessage* relations, BMessage* refs)
{
	for (const std::string& id : sen::relation::TargetIds(*relations)) {
		entry_ref target;
		const bool known = (refs != NULL && refs->FindRef(id.c_str(), &target) == B_OK) || QueryForUniqueSenId(id.c_str(), &target, true) == B_OK;
		bool hidden = known && sen::contexts::IsPrivate(target) && GetMimeTypeForRef(&target).ICompare(sen::mime::kContext) != 0;

		type_code type;
		int32 count = 0;
		if (!hidden && relations->GetInfo(id.c_str(), &type, &count) == B_OK) {
			for (int32 index = count - 1; index >= 0; index--) {
				BMessage set;
				BString rights;
				if (relations->FindMessage(id.c_str(), index, &set) == B_OK && set.FindString(sen::access::kAttribute, &rights) == B_OK
						&& sen::access::Parse(rights.String()) == sen::access::kPrivate)
					relations->RemoveData(id.c_str(), index);
			}
			hidden = !relations->HasMessage(id.c_str());
		}
		if (hidden) {
			relations->RemoveName(id.c_str());
			if (refs != NULL)
				refs->RemoveName(id.c_str());
		}
	}
}


/** Whether @p relations has a target that is not private; one is enough, the others are not looked at. */
bool
RelationHandler::HasPublicTarget(const BMessage& relations)
{
	for (const std::string& id : sen::relation::TargetIds(relations)) {
		BMessage one, set;
		for (int32 index = 0; relations.FindMessage(id.c_str(), index, &set) == B_OK; index++)
			one.AddMessage(id.c_str(), &set);
		DropPrivate(&one, NULL);
		if (one.HasMessage(id.c_str()))
			return true;
	}
	return false;
}


/** Whether a relation type of a file has targets and all of them are private: it is not offered then. */
bool
RelationHandler::HasOnlyPrivateTargets(const entry_ref& source, const char* relationType, const BMessage& relationConfig)
{
	BMessage stored, pending;
	if (ReadRelationsOfType(&source, relationType, &stored, NULL, NULL, &pending) == B_OK) {
		// (what has no file yet has no level: it is offered)
		if (sen::relation::CountPending(pending) > 0)
			return false;
		DropHiddenDirection(relationConfig, &stored);
		if (HasPublicTarget(stored))
			return false;
	}
	BMessage reverse;
	if (!relationConfig.GetBool(sen::conf::kBidirectional, true)) {
		ResolveReverseRelations(&source, relationType, relationConfig, &reverse, NULL);
		if (HasPublicTarget(reverse))
			return false;
	}
	return !sen::relation::TargetIds(stored).empty() || !sen::relation::TargetIds(reverse).empty();
}
