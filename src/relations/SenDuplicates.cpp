/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#include "SenDuplicates.h"

#include <Node.h>
#include <Path.h>
#include <String.h>

#include <sys/stat.h>

#include <algorithm>
#include <utility>
#include <vector>

#include <sen/Sen.h>
#include <spdlog/spdlog.h>

#include "QueryUtil.h"

namespace sen {
namespace duplicates {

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
Resolve(const char* id)
{
	if (id == NULL || id[0] == '\0')
		return 0;

	BString predicate(BString(sen::attr::kId) << "==" << id);
	std::vector<entry_ref> holders;
	if (sen::QueryAllVolumes(predicate.String(), &holders, NULL, true) != B_OK || holders.size() < 2)
		return 0;

	std::vector<std::pair<std::pair<int64, int64>, entry_ref> > byAge;
	for (const entry_ref& holder : holders) {
		struct stat st;
		BNode holderNode(&holder);
		if (holderNode.GetStat(&st) != B_OK)
			continue;
		const int64 created = (int64) st.st_crtim.tv_sec * 1000000000LL + st.st_crtim.tv_nsec;
		byAge.push_back({{created, (int64) st.st_ino}, holder});
	}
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
