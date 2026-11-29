/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#include "SenDuplicates.h"

#include <Node.h>
#include <Path.h>
#include <String.h>

#include <sys/stat.h>

#include <Autolock.h>
#include <Locker.h>

#include <algorithm>
#include <map>
#include <tuple>
#include <utility>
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
Resolve(const char* id, const entry_ref* written)
{
	if (id == NULL || id[0] == '\0')
		return 0;

	BString predicate(BString(sen::attr::kId) << "==" << id);
	std::vector<entry_ref> holders;
	if (sen::QueryAllVolumes(predicate.String(), &holders, NULL, true) != B_OK || holders.size() < 2)
		return 0;

	// (the key: whole seconds of the creation time; the file that was just written is later than the others of its second; one that has fractions of a second is earlier; the inode)
	typedef std::tuple<int64, int, int, int64> Key;
	std::vector<std::pair<Key, entry_ref> > byAge;
	for (const entry_ref& holder : holders) {
		struct stat st;
		BNode holderNode(&holder);
		if (holderNode.GetStat(&st) != B_OK)
			continue;
		const bool isWritten = written != NULL && holder == *written;
		spdlog::debug("SEN:ID {}: candidate {} created {}.{:09}{}", id, BPath(&holder).Path(), (long) st.st_crtim.tv_sec, (long) st.st_crtim.tv_nsec, isWritten ? " (just written)" : "");
		byAge.push_back({Key((int64) st.st_crtim.tv_sec, isWritten ? 1 : 0, st.st_crtim.tv_nsec != 0 ? 0 : 1, (int64) st.st_ino), holder});
	}
	if (byAge.size() < 2)
		return 0;
	std::sort(byAge.begin(), byAge.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

	int32 copies = 0;
	for (size_t i = 1; i < byAge.size(); i++) {
		BNode copyNode(&byAge[i].second);
		BPath copyPath(&byAge[i].second);
		spdlog::info("SEN:ID {} is shared with {}: {} is a copy, removing its identity.", id, BPath(&byAge[0].second).Path(), copyPath.Path());
		const int32 attrCount = RemoveIdentity(&copyNode);
		if (attrCount >= 0) {
			spdlog::info("removed {} attribute(s) from file {}", attrCount, copyPath.Path());
			copies++;
		} else {
			spdlog::error("failed to remove attributes from node {}: {}", copyPath.Path(), strerror(attrCount));
		}
	}
	return copies;
}

}	// namespace duplicates
}	// namespace sen
