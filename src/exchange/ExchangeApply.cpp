/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "Exchange.h"

#include "AttrRules.h"

#include "../config/Library.h"
#include "../config/SenConfigHandler.h"
#include "../relations/RelationHandler.h"

#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <Message.h>
#include <Node.h>
#include <NodeInfo.h>
#include <Path.h>
#include <String.h>
#include <TypeConstants.h>
#include <fs_attr.h>

#include <ctype.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <vector>
#include <map>

#include <sen/SenPrivacy.h>
#include <sen/Sen.h>
#include <sen/SenAttrValues.h>
#include <sen/SenAttribution.h>
#include <sen/SenList.h>
#include <sen/SenSha256.h>
#include <sen/SenProvenance.h>

#include <spdlog/spdlog.h>

namespace sen {
namespace exchange {

namespace {

bool
StartsWith(const std::string& text, const char* start)
{
	return text.compare(0, strlen(start), start) == 0;
}

/** writes a value as the attribute of a node; a message is no attribute */
void AddToMessage(BMessage* message, const Property& property);

status_t
WriteValue(BNode& node, const std::string& name, const Value& value)
{
	switch (value.type) {
		case Value::kInteger:
		{
			const long long number = atoll(value.text.c_str());
			if (number >= INT_MIN && number <= INT_MAX) {
				const int32 small = static_cast<int32>(number);
				return node.WriteAttr(name.c_str(), B_INT32_TYPE, 0, &small, sizeof(small)) == sizeof(small) ? B_OK : B_ERROR;
			}
			const int64 big = number;
			return node.WriteAttr(name.c_str(), B_INT64_TYPE, 0, &big, sizeof(big)) == sizeof(big) ? B_OK : B_ERROR;
		}
		case Value::kReal:
		{
			const double number = atof(value.text.c_str());
			return node.WriteAttr(name.c_str(), B_DOUBLE_TYPE, 0, &number, sizeof(number)) == sizeof(number) ? B_OK : B_ERROR;
		}
		case Value::kBool:
		{
			const bool flag = value.text == "true" || value.text == "1";
			return node.WriteAttr(name.c_str(), B_BOOL_TYPE, 0, &flag, sizeof(flag)) == sizeof(flag) ? B_OK : B_ERROR;
		}
		case Value::kTime:
		{
			int64_t seconds;
			if (!IsoToTime(value.text, &seconds))
				return B_BAD_VALUE;
			const time_t when = static_cast<time_t>(seconds);
			return node.WriteAttr(name.c_str(), B_TIME_TYPE, 0, &when, sizeof(when)) == sizeof(when) ? B_OK : B_ERROR;
		}
		case Value::kString:
			return node.WriteAttr(name.c_str(), B_STRING_TYPE, 0, value.text.c_str(), value.text.size() + 1) == static_cast<ssize_t>(value.text.size() + 1) ? B_OK : B_ERROR;
		case Value::kGroup:
		{
			// a message attribute (the annotations of the file)
			BMessage message;
			for (const Property& child : value.group)
				AddToMessage(&message, child);
			const ssize_t size = message.FlattenedSize();
			std::vector<char> buffer(size);
			if (size <= 0 || message.Flatten(buffer.data(), size) != B_OK)
				return B_ERROR;
			return node.WriteAttr(name.c_str(), B_MESSAGE_TYPE, 0, buffer.data(), size) == size ? B_OK : B_ERROR;
		}
		default:
			return B_BAD_VALUE;
	}
}

void
AddToMessage(BMessage* message, const Property& property)
{
	const Value& value = property.value;
	const char* name = property.name.c_str();
	switch (value.type) {
		case Value::kInteger:
		{
			const long long number = atoll(value.text.c_str());
			if (number >= INT_MIN && number <= INT_MAX)
				message->AddInt32(name, static_cast<int32>(number));
			else
				message->AddInt64(name, static_cast<int64>(number));
			break;
		}
		case Value::kReal:
			message->AddDouble(name, atof(value.text.c_str()));
			break;
		case Value::kBool:
			message->AddBool(name, value.text == "true" || value.text == "1");
			break;
		case Value::kTime:
		{
			int64_t seconds;
			if (IsoToTime(value.text, &seconds)) {
				const time_t when = static_cast<time_t>(seconds);
				message->AddData(name, B_TIME_TYPE, &when, sizeof(when));
			}
			break;
		}
		case Value::kGroup:
		{
			BMessage nested;
			for (const Property& child : value.group)
				AddToMessage(&nested, child);
			message->AddMessage(name, &nested);
			break;
		}
		default:
			message->AddString(name, value.text.c_str());
	}
}

/**
 * Copies the bytes of a file of the content folder into a new file and checks their SHA-256 on the way: bytes that are not the ones the export names are damaged.
 * @return B_OK, B_BAD_DATA (not the bytes of the hash), or the error of reading or writing
 */
status_t
CopyContent(const std::string& blobPath, const std::string& hex, BFile* target)
{
	BFile source(blobPath.c_str(), B_READ_ONLY);
	if (source.InitCheck() != B_OK)
		return source.InitCheck();
	sen::hash::Sha256 hasher;
	std::vector<char> buffer(256 * 1024);
	for (;;) {
		const ssize_t got = source.Read(buffer.data(), buffer.size());
		if (got < 0)
			return static_cast<status_t>(got);
		if (got == 0)
			break;
		if (target->Write(buffer.data(), got) != got)
			return B_IO_ERROR;
		hasher.Update(buffer.data(), got);
	}
	return hasher.Finish() == hex ? B_OK : B_BAD_DATA;
}

/** a name for a file: no slash, not empty, not longer than a name can be */
std::string
FileNameOf(const exchange::Entity& entity)
{
	std::string name = entity.fileName;
	for (char& c : name) {
		if (c == '/' || c == '\0')
			c = '-';
	}
	if (name.empty() || name == "." || name == "..")
		name = entity.id;
	if (name.size() > B_FILE_NAME_LENGTH - 8)
		name.resize(B_FILE_NAME_LENGTH - 8);
	return name;
}

/** letters and digits only, in small letters: `Non-profit` and `nonprofit` are the same */
std::string
Plain(const std::string& text)
{
	std::string plain;
	for (char c : text) {
		if (static_cast<unsigned char>(c) >= 0x80 || isalnum(static_cast<unsigned char>(c)))
			plain += static_cast<char>(tolower(static_cast<unsigned char>(c)));
	}
	return plain;
}

/** the value as the type declares the attribute: a text that names a time or a number is one; one of the common values of the type is written as the type writes it */
Value
AsDeclared(const Value& given, const AttrRules::Rule& rule, const sen::attrvalues::Values& common)
{
	Value value = given;
	if (value.type == Value::kString) {
		for (size_t i = 0; i < common.texts.size(); i++) {
			const std::string stored = i < common.stored.size() ? common.stored[i] : common.texts[i];
			if (Plain(value.text) == Plain(common.texts[i]) || value.text == stored) {
				value.text = stored;
				break;
			}
		}
	}
	if (!rule.declared)
		return value;
	char* end = NULL;
	int64_t seconds;
	switch (rule.type) {
		case B_TIME_TYPE:
			if (value.type == Value::kString && IsoToTime(value.text, &seconds))
				value.type = Value::kTime;
			break;
		case B_INT32_TYPE:
		case B_INT64_TYPE:
			if (value.type == Value::kString && !value.text.empty()) {
				strtoll(value.text.c_str(), &end, 10);
				if (*end == '\0')
					value.type = Value::kInteger;
			}
			break;
		case B_FLOAT_TYPE:
		case B_DOUBLE_TYPE:
			if ((value.type == Value::kString || value.type == Value::kInteger) && !value.text.empty()) {
				strtod(value.text.c_str(), &end);
				if (*end == '\0')
					value.type = Value::kReal;
			}
			break;
		case B_STRING_TYPE:
			// (a day is a text where the type keeps it as one)
			if (value.type == Value::kTime && value.text.size() == 20 && value.text.compare(10, 10, "T00:00:00Z") == 0)
				value.text.resize(10);
			if (value.type != Value::kGroup)
				value.type = Value::kString;
			break;
	}
	return value;
}

/**
 * The attributes of an entity as a file holds them: one value each. Several statements of one attribute are the values of a list; where the type says that the attribute
 * has one value only, the first is taken and that is noted.
 */
std::vector<Property>
AsAttributes(const exchange::Entity& entity, AttrRules& rules, std::vector<std::string>* notes)
{
	const std::string type = entity.semanticType.empty() ? entity.mimeType : entity.semanticType;
	std::vector<std::string> names;
	std::map<std::string, std::vector<Value>> values;
	for (const Property& attribute : entity.attributes) {
		if (values.find(attribute.name) == values.end())
			names.push_back(attribute.name);
		values[attribute.name].push_back(attribute.value);
	}

	std::vector<Property> out;
	for (const std::string& name : names) {
		const AttrRules::Rule rule = rules.Of(type, name);
		sen::attrvalues::Values common;
		sen::attrvalues::Load(type.c_str(), name.c_str(), &common);

		const std::vector<Value>& given = values[name];
		Property property;
		property.name = name;
		property.value = AsDeclared(given[0], rule, common);
		if (given.size() > 1) {
			bool texts = true;
			std::vector<std::string> list;
			for (const Value& value : given) {
				const Value declared = AsDeclared(value, rule, common);
				texts = texts && declared.type != Value::kGroup;
				if (std::find(list.begin(), list.end(), declared.text) == list.end())
					list.push_back(declared.text);
			}
			// (an attribute that no type declares keeps all values, nothing says that it has one only)
			if (texts && (rule.list.isList || !rule.declared)) {
				property.value = Value();
				property.value.type = Value::kString;
				property.value.text = sen::list::Join(list, rule.list.isList ? rule.list.separator : ';');
			} else if (list.size() > 1 && notes->size() < 5) {
				notes->push_back(entity.fileName + ": " + name + " only accepts a single value; keeping the first");
			}
		}
		out.push_back(property);
	}
	return out;
}

/** adds what a file lacks (never changes what it has) */
void
AddMissing(BNode& node, const exchange::Entity& entity, AttrRules& rules, std::vector<std::string>* notes)
{
	for (const Property& attribute : AsAttributes(entity, rules, notes)) {
		attr_info info;
		if (node.GetAttrInfo(attribute.name.c_str(), &info) != B_OK)
			WriteValue(node, attribute.name, attribute.value);
	}
	if (!entity.semanticType.empty()) {
		attr_info info;
		if (node.GetAttrInfo(sen::attr::kType, &info) != B_OK)
			node.WriteAttr(sen::attr::kType, B_MIME_STRING_TYPE, 0, entity.semanticType.c_str(), entity.semanticType.size() + 1);
	}
}

}	// namespace


status_t
Apply(RelationHandler* relations, SenConfigHandler* config, const Dataset& dataset, const std::string& context, const std::string& contentFolder, Applied* applied,
	const Progress& progress)
{
	BMessage settings;
	status_t result = config->GetConfig(&settings);
	if (result != B_OK)
		return result;

	// the context is made if there is none
	{
		BPath path;
		if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) != B_OK || path.Append("sen") != B_OK || path.Append(sen::config::kContextsDir) != B_OK
				|| path.Append(context.c_str()) != B_OK)
			return B_ERROR;
		if (!BEntry(path.Path()).Exists()) {
			result = config->CreateContext(context.c_str());
			if (result != B_OK)
				return result;
			// (the settings know the new context now)
			config->GetConfig(&settings);
		}
	}

	std::map<std::string, entry_ref> files;		// by SEN:ID: what is here now
	std::vector<entry_ref> inContext;			// what belongs to the context: the things, not their classifications
	std::map<std::string, std::string> renamed;	// the id that the file brings -> the id of the classification that is here with the same name (a topic is its name)
	AttrRules rules;
	int32 done = 0;
	for (const exchange::Entity& entity : dataset.entities) {
		if (progress && done++ % 20 == 0 && !progress("Importing " + std::to_string(done) + " of " + std::to_string(dataset.entities.size())))
			return B_CANCELED;

		const bool entityType = StartsWith(entity.mimeType, "entity/") || StartsWith(entity.mimeType, "classification/");
		entry_ref existing;
		if (relations->QueryForUniqueSenId(entity.id.c_str(), &existing, true) == B_OK) {
			BNode node(&existing);
			if (node.InitCheck() == B_OK)
				AddMissing(node, entity, rules, &applied->notes);
			files[entity.id] = existing;
			applied->merged++;
			if (!StartsWith(entity.mimeType, "classification/"))
				inContext.push_back(existing);
			continue;
		}
		// the bytes of the file, if the export brings them and the folder has them
		std::string blobPath;
		std::string hex;
		if (!contentFolder.empty()) {
			hex = HexOfContentIri(entity.content);
			if (!hex.empty()) {
				blobPath = contentFolder + "/" + hex;
				if (!BEntry(blobPath.c_str()).Exists()) {
					applied->contentMissing++;
					blobPath.clear();
				}
			}
		}
		if (!entityType && blobPath.empty()) {
			applied->skipped++;
			continue;
		}

		// where it goes: an entity into the folder of its type in the Library of the context, a classification into the classifications of the context
		entry_ref folderRef;
		BPath folder;
		if (StartsWith(entity.mimeType, "entity/")) {
			std::string used;
			if (library::Resolve(settings, context.c_str(), entity.mimeType.c_str(), true, &folder, &used) != B_OK) {
				applied->skipped++;
				if (applied->notes.size() < 5)
					applied->notes.push_back("no Library folder for " + entity.mimeType);
				continue;
			}
		} else if (StartsWith(entity.mimeType, "classification/")) {
			if (config->GetClassificationDir(context.c_str(), entity.mimeType.c_str(), &folderRef, true) != B_OK || folder.SetTo(&folderRef) != B_OK) {
				applied->skipped++;
				continue;
			}
		} else {
			// a document (a PDF): the Library of the context itself, the folders it was in are not part of the export
			std::string used;
			if (library::Resolve(settings, context.c_str(), NULL, true, &folder, &used) != B_OK) {
				applied->skipped++;
				continue;
			}
		}
		BDirectory directory(folder.Path());
		if (directory.InitCheck() != B_OK) {
			applied->skipped++;
			continue;
		}

		const std::string base = FileNameOf(entity);
		if (StartsWith(entity.mimeType, "classification/")) {
			// a label or topic is its name: one that is here is the same, and what the file says about it goes to that one
			BEntry same(&directory, base.c_str());
			entry_ref sameRef;
			char sameId[sen::id::kLength];
			if (same.Exists() && same.GetRef(&sameRef) == B_OK && relations->GetOrCreateId(&sameRef, sameId, true) == B_OK) {
				BNode node(&sameRef);
				if (node.InitCheck() == B_OK)
					AddMissing(node, entity, rules, &applied->notes);
				files[entity.id] = sameRef;
				renamed[entity.id] = sameId;
				applied->merged++;
				continue;
			}
		}
		BFile file;
		std::string name = base;
		status_t made = B_FILE_EXISTS;
		for (int number = 2; made == B_FILE_EXISTS && number < 1000; number++) {
			made = directory.CreateFile(name.c_str(), &file, true);
			if (made == B_FILE_EXISTS)
				name = base + " (" + std::to_string(number) + ")";
		}
		if (made != B_OK) {
			applied->skipped++;
			if (applied->notes.size() < 5)
				applied->notes.push_back("couldn't create " + base + ": " + strerror(made));
			continue;
		}
		if (!blobPath.empty()) {
			const status_t copied = CopyContent(blobPath, hex, &file);
			if (copied != B_OK) {
				file.Unset();
				BEntry(&directory, name.c_str()).Remove();
				applied->skipped++;
				if (applied->notes.size() < 5)
					applied->notes.push_back(std::string("the contents of ") + base + (copied == B_BAD_DATA ? " are corrupted" : " couldn't be copied") + " — skipped");
				continue;
			}
			applied->contentRestored++;
		}
		BNodeInfo(&file).SetType(entity.mimeType.c_str());
		Value id;
		id.text = entity.id;
		WriteValue(file, sen::attr::kId, id);
		AddMissing(file, entity, rules, &applied->notes);
		// (the server may have given the new file a level already, which keeps what the dataset says from being added: the stricter one counts)
		for (const Property& property : entity.attributes) {
			if (property.name == sen::access::kAttribute)
				sen::privacy::Raise(file, sen::access::Parse(property.value.text.c_str()));
		}
		// who shared it and on what terms stays with what is new here (W3C PROV, Dublin Core)
		const std::string rights = RightsOf(dataset, entity);
		if (!rights.empty()) {
			Entity shared;
			shared.attributes.push_back(Text("dcterms:rights", rights));
			if (!dataset.creator.empty())
				shared.attributes.push_back(Text("prov:wasAttributedTo", dataset.creator));
			AddMissing(file, shared, rules, &applied->notes);
		}
		file.Unset();

		BEntry entry(&directory, name.c_str());
		entry_ref created;
		if (entry.GetRef(&created) == B_OK) {
			// (what comes in keeps its level; in a private context it is private)
			if (entity.mimeType != sen::mime::kContext)
				sen::privacy::Stamp(created);
			files[entity.id] = created;
			applied->created++;
			if (!StartsWith(entity.mimeType, "classification/"))
				inContext.push_back(created);
		}
	}

	// the relations, with the file that is their source
	done = 0;
	for (const exchange::Relation& relation : dataset.relations) {
		if (progress && done++ % 50 == 0 && !progress("Relations " + std::to_string(done) + " of " + std::to_string(dataset.relations.size())))
			return B_CANCELED;
		auto source = files.find(relation.from);
		if (source == files.end()) {
			applied->relationsLeft++;
			continue;
		}
		const auto target = renamed.find(relation.to);
		const std::string targetId = target == renamed.end() ? relation.to : target->second;
		BMessage properties;
		for (const Property& property : relation.properties)
			AddToMessage(&properties, property);
		// (an export of before 1.0 has the provenance under its old name)
		sen::provenance::ConvertRelation(&properties);
		bool created = false;
		const status_t stored = relations->StoreImportedRelation(source->second, targetId.c_str(), relation.type.c_str(), properties, &created);
		if (stored != B_OK) {
			applied->relationsLeft++;
			if (applied->notes.size() < 5)
				applied->notes.push_back("relation " + relation.type + " couldn't be saved: " + strerror(stored));
		} else if (created) {
			applied->relations++;
		} else {
			applied->relationsKnown++;
		}
	}
	// what is in a context is what is associated with it (where the file is kept says nothing); the default context is everything, so there is nothing to say
	if (context != sen::config::kContextDefault) {
		entry_ref contextRef;
		status_t found = config->GetContextDir(context.c_str(), &contextRef);
		if (found != B_OK)
			applied->notes.push_back("couldn't associate items with context: " + std::string(strerror(found)));
		for (size_t i = 0; found == B_OK && i < inContext.size(); i++) {
			bool made = false;
			const status_t status = relations->Associate(inContext[i], contextRef, &made);
			if (made)
				applied->associated++;
			else if (status != B_OK && applied->notes.size() < 5)
				applied->notes.push_back(std::string("couldn't associate ") + inContext[i].name + " with the context: " + strerror(status));
		}
	}
	spdlog::info("import into {}: {} associated with the context", context, applied->associated);
	spdlog::info("import into {}: {} created, {} merged, {} skipped, {} relations ({} known, {} left)", context, applied->created, applied->merged, applied->skipped,
		applied->relations, applied->relationsKnown, applied->relationsLeft);
	spdlog::info("import: {} files with their content, {} without it in the folder", applied->contentRestored, applied->contentMissing);
	for (const std::string& note : applied->notes)
		spdlog::info("import: {}", note);
	return B_OK;
}


std::string
SuggestContextName(const std::string& fileName, const Dataset* dataset)
{
	std::string name = dataset != nullptr ? dataset->title : std::string();
	if (name.empty()) {
		name = fileName;
		const size_t dot = name.rfind('.');
		if (dot != std::string::npos && dot > 0)
			name.resize(dot);
		// (`my papers.sen.nq`: the `.sen` goes too)
		if (name.size() > 4 && name.compare(name.size() - 4, 4, ".sen") == 0)
			name.resize(name.size() - 4);
	}
	for (char& c : name) {
		if (c == '/' || c == ':' || c == '\0')
			c = '-';
	}
	if (name.empty())
		name = "Imported";

	BPath settings;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &settings) != B_OK || settings.Append("sen") != B_OK || settings.Append(sen::config::kContextsDir) != B_OK)
		return name;
	std::string candidate = name;
	for (int number = 2; number < 1000; number++) {
		BPath path(settings);
		if (path.Append(candidate.c_str()) != B_OK || !BEntry(path.Path()).Exists())
			break;
		candidate = name + " " + std::to_string(number);
	}
	return candidate;
}

}	// namespace exchange
}	// namespace sen
