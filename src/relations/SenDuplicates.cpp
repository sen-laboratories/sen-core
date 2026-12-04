/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#include "SenDuplicates.h"

#include <Node.h>
#include <Path.h>
#include <String.h>

#include <Autolock.h>
#include <Locker.h>

#include <algorithm>
#include <map>
#include <vector>

#include <sen/Sen.h>
#include <spdlog/spdlog.h>

#include "QueryUtil.h"

namespace sen {
namespace duplicates {

namespace {

BLocker sOwnLock("sen own id writes");
std::map<std::pair<dev_t, ino_t>, bigtime_t> sOwnWrites;

}	// namespace


void
NoteOwnIdWrite(dev_t device, ino_t node)
{
	BAutolock lock(sOwnLock);
	const bigtime_t now = system_time();
	// (an event that never comes, e.g. on a volume that is not watched, must not stay for good)
	for (auto it = sOwnWrites.begin(); it != sOwnWrites.end();) {
		if (now - it->second > 60000000)
			it = sOwnWrites.erase(it);
		else
			++it;
	}
	sOwnWrites[std::make_pair(device, node)] = now;
}


bool
TakeOwnIdWrite(dev_t device, ino_t node)
{
	BAutolock lock(sOwnLock);
	return sOwnWrites.erase(std::make_pair(device, node)) > 0;
}


int32
RemoveIdentity(BNode* node)
{
	// collect first: removing while iterating would skip attributes
	std::vector<BString> names;
	char attrName[B_ATTR_NAME_LENGTH];
	node->RewindAttrs();
	while (node->GetNextAttrName(attrName) == B_OK) {
		BString name(attrName);
		if (name == sen::attr::kId
				|| name.StartsWith(sen::attr::kTo)
				|| name.StartsWith(sen::attr::kMeta)
				|| name.StartsWith(sen::attr::kRelationPrefix)) {
			names.push_back(name);
		}
	}

	int32 removed = 0;
	for (const BString& name : names) {
		status_t result = node->RemoveAttr(name.String());
		if (result != B_OK) {
			spdlog::error("failed to remove SEN attribute {}: {}", name.String(), strerror(result));
			return result;
		}
		spdlog::info("removed SEN attribute {}", name.String());
		removed++;
	}
	return removed;
}


int32
MakeCopyNew(const entry_ref& copy)
{
	BNode node(&copy);
	BString id;
	if (node.InitCheck() != B_OK || node.ReadAttrString(sen::attr::kId, &id) != B_OK || id.IsEmpty())
		return 0;

	BString predicate(BString(sen::attr::kId) << "==" << id);
	std::vector<entry_ref> holders;
	if (sen::QueryAllVolumes(predicate.String(), &holders, NULL, true) != B_OK)
		return 0;

	for (const entry_ref& holder : holders) {
		if (holder == copy)
			continue;
		BPath copyPath(&copy);
		spdlog::info("SEN:ID {} of {} is also the id of {}: {} was made after it, with the attributes of the other: a copy, removing its identity.", id.String(),
			copyPath.Path(), BPath(&holder).Path(), copy.name);
		const int32 attrCount = RemoveIdentity(&node);
		if (attrCount >= 0) {
			spdlog::info("removed {} attribute(s) from file {}", attrCount, copyPath.Path());
			return 1;
		}
		spdlog::error("failed to remove attributes from node {}: {}", copyPath.Path(), strerror(attrCount));
		return 0;
	}
	return 0;
}

}	// namespace duplicates
}	// namespace sen
