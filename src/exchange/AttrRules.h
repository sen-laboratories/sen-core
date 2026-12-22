/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Message.h>
#include <MimeType.h>
#include <TypeConstants.h>

#include <map>
#include <string>

#include <sen/SenAttrInfo.h>

namespace sen {
namespace exchange {

/** How the types declare their attributes (the attribute info of the MIME database: a list, a time, a number), read once per type. */
class AttrRules {
public:
	/** what a type says of an attribute; an attribute that it does not have is asked for at its supertype */
	struct Rule {
		bool			declared = false;
		type_code		type = B_STRING_TYPE;
		sen::ListConfig	list;
	};

	Rule Of(const std::string& type, const std::string& attribute)
	{
		Rule rule = _Of(type, attribute);
		const size_t slash = type.find('/');
		if (!rule.declared && slash != std::string::npos)
			rule = _Of(type.substr(0, slash), attribute);
		return rule;
	}

private:
	Rule _Of(const std::string& type, const std::string& attribute)
	{
		auto found = fTypes.find(type);
		if (found == fTypes.end()) {
			found = fTypes.emplace(type, BMessage()).first;
			if (!type.empty())
				BMimeType(type.c_str()).GetAttrInfo(&found->second);
		}
		const BMessage& info = found->second;
		Rule rule;
		const char* name = NULL;
		for (int32 i = 0; info.FindString("attr:name", i, &name) == B_OK; i++) {
			if (name == NULL || attribute != name)
				continue;
			rule.declared = true;
			int32 code;
			if (info.FindInt32("attr:type", i, &code) == B_OK)
				rule.type = static_cast<type_code>(code);
			rule.list = sen::ListConfigAt(info, i);
			break;
		}
		return rule;
	}

	std::map<std::string, BMessage> fTypes;
};

}	// namespace exchange
}	// namespace sen
