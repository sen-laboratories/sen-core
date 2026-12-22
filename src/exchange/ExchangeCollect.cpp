/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "Exchange.h"

#include "AttrRules.h"

#include "../config/SenConfigHandler.h"
#include "../relations/QueryUtil.h"
#include "../relations/RelationHandler.h"

#include <Directory.h>
#include <File.h>
#include <Entry.h>
#include <FindDirectory.h>
#include <Message.h>
#include <Node.h>
#include <NodeInfo.h>
#include <Path.h>
#include <String.h>
#include <TypeConstants.h>
#include <fs_attr.h>

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <set>
#include <vector>

#include <sen/Sen.h>
#include <sen/SenAccess.h>
#include <sen/SenId.h>
#include <sen/SenList.h>
#include <sen/SenMimeTypes.h>
#include <sen/SenRdf.h>
#include <sen/SenSha256.h>

#include <spdlog/spdlog.h>

namespace sen {
namespace exchange {

namespace {

const char* const kAnnotations = "SEN:annotations";

/** what a field of a message is as a value; false if it is of a kind that is not exported (a reference to a file, raw data) */
bool
ValueOfField(const BMessage& message, const char* name, type_code type, int32 index, Value* value, int depth);

void
PropertiesOf(const BMessage& message, std::vector<Property>* out, int depth)
{
	char* name;
	type_code type;
	int32 count;
	for (int32 i = 0; message.GetInfo(B_ANY_TYPE, i, &name, &type, &count) == B_OK; i++) {
		for (int32 index = 0; index < count; index++) {
			Property property;
			property.name = name;
			if (ValueOfField(message, name, type, index, &property.value, depth))
				out->push_back(property);
		}
	}
}

bool
ValueOfField(const BMessage& message, const char* name, type_code type, int32 index, Value* value, int depth)
{
	switch (type) {
		case B_STRING_TYPE:
		case B_MIME_STRING_TYPE:
		{
			const char* text;
			if (message.FindString(name, index, &text) != B_OK)
				return false;
			value->type = Value::kString;
			value->text = text;
			return true;
		}
		case B_INT8_TYPE:
		case B_INT16_TYPE:
		case B_INT32_TYPE:
		{
			int32 number;
			if (message.FindInt32(name, index, &number) != B_OK) {
				const void* data;
				ssize_t size;
				if (message.FindData(name, type, index, &data, &size) != B_OK)
					return false;
				number = size == 1 ? *static_cast<const int8*>(data) : *static_cast<const int16*>(data);
			}
			value->type = Value::kInteger;
			value->text = std::to_string(number);
			return true;
		}
		case B_INT64_TYPE:
		{
			int64 number;
			if (message.FindInt64(name, index, &number) != B_OK)
				return false;
			value->type = Value::kInteger;
			value->text = std::to_string(number);
			return true;
		}
		case B_BOOL_TYPE:
		{
			bool flag;
			if (message.FindBool(name, index, &flag) != B_OK)
				return false;
			value->type = Value::kBool;
			value->text = flag ? "true" : "false";
			return true;
		}
		case B_FLOAT_TYPE:
		{
			float number;
			if (message.FindFloat(name, index, &number) != B_OK)
				return false;
			value->type = Value::kReal;
			char buffer[48];
			snprintf(buffer, sizeof(buffer), "%.9g", number);
			value->text = buffer;
			return true;
		}
		case B_DOUBLE_TYPE:
		{
			double number;
			if (message.FindDouble(name, index, &number) != B_OK)
				return false;
			value->type = Value::kReal;
			char buffer[48];
			snprintf(buffer, sizeof(buffer), "%.17g", number);
			value->text = buffer;
			return true;
		}
		case B_TIME_TYPE:
		{
			const void* data;
			ssize_t size;
			if (message.FindData(name, type, index, &data, &size) != B_OK || size != static_cast<ssize_t>(sizeof(time_t)))
				return false;
			value->type = Value::kTime;
			value->text = TimeToIso(static_cast<int64_t>(*static_cast<const time_t*>(data)));
			return true;
		}
		case B_MESSAGE_TYPE:
		{
			BMessage nested;
			if (depth >= 6 || message.FindMessage(name, index, &nested) != B_OK)
				return false;
			value->type = Value::kGroup;
			PropertiesOf(nested, &value->group, depth + 1);
			return true;
		}
	}
	return false;
}


/** the attributes of a file that are not attributes of the entity: the identity and the relations (written as relations), the type (written as the type), what the file system keeps */
bool
IsLeftOut(const char* name)
{
	return strncmp(name, "BEOS:", 5) == 0 || strncmp(name, "SYS:", 4) == 0 || strncmp(name, "_trk/", 5) == 0 || strcmp(name, sen::attr::kType) == 0
		|| strcmp(name, sen::attr::kId) == 0 || strncmp(name, sen::attr::kTo, strlen(sen::attr::kTo)) == 0
		|| strncmp(name, sen::attr::kMeta, strlen(sen::attr::kMeta)) == 0 || strncmp(name, sen::attr::kRelationPrefix, strlen(sen::attr::kRelationPrefix)) == 0
		|| strncmp(name, "Media:Thumbnail", 15) == 0 || strncmp(name, "be:", 3) == 0;
}


/** a message attribute that holds data (its name is one of an ontology: the authors of a paper, the places where a copy is), not the state of a program */
bool
IsDataMessage(const char* name)
{
	return strcmp(name, kAnnotations) == 0 || strncmp(name, "SEN:", 4) == 0 || rdf::Expand(name).compare(0, strlen(rdf::ns::kAttr), rdf::ns::kAttr) != 0;
}


/** whether the thumbnail of a file of this type is a picture from elsewhere (a photo, a logo, a poster, a cover), for which there should be a credit */
bool
HasForeignPicture(const std::string& type)
{
	static const char* const kTypes[] = {"person", "organization", "institution", "place", "movie", "book", "account"};
	for (const char* name : kTypes) {
		if (type == std::string("entity/x-vnd.sen-labs.entity.") + name)
			return true;
	}
	return false;
}


/** a relation can have an access level of its own (a property of it); without one it is as open as its ends */
bool
RelationAllowed(const Relation& relation, access::Levels levels)
{
	for (const Property& property : relation.properties) {
		if (property.name == access::kAttribute)
			return access::Allowed(levels, access::Parse(property.value.text));
	}
	return true;
}


/** one entity of a file; the relations of it are read, too */
struct Reader {
	RelationHandler*	relations;
	Collected*			collected;
	std::string			contentFolder;		///< where the bytes of the files are copied to; empty: not at all
	access::Levels		levels = access::kAllLevels;	///< what goes into the export
	std::set<std::string> ids;
	std::set<std::string> withheld;	///< the entities that are left out for their access level
	std::vector<Relation> found;
	AttrRules			rules;

	void
	ReadFile(const entry_ref& ref)
	{
		BNode node(&ref);
		if (node.InitCheck() != B_OK)
			return;
		char id[sen::id::kLength];
		BString text;
		if (node.ReadAttrString(sen::attr::kId, &text) == B_OK && !text.IsEmpty())
			strlcpy(id, text.String(), sizeof(id));
		else if (relations->GetOrCreateId(&ref, id, true) != B_OK)
			return;
		if (!ids.insert(id).second)
			return;		// (a copy of a file has the id of the other for a moment: the first is the entity)

		BString rights;
		const access::Level level = node.ReadAttrString(access::kAttribute, &rights) == B_OK ? access::Parse(rights.String()) : access::kPublic;
		if (!access::Allowed(levels, level)) {
			collected->withheld[level]++;
			withheld.insert(id);
			return;		// (with its relations: they are not read)
		}

		exchange::Entity entity;
		entity.id = id;
		entity.fileName = ref.name;
		char type[B_MIME_TYPE_LENGTH];
		if (BNodeInfo(&node).GetType(type) == B_OK)
			entity.mimeType = type;
		BString semantic;
		if (node.ReadAttrString(sen::attr::kType, &semantic) == B_OK)
			entity.semanticType = semantic.String();

		char name[B_ATTR_NAME_LENGTH];
		node.RewindAttrs();
		const std::string declaredType = entity.semanticType.empty() ? entity.mimeType : entity.semanticType;
		while (node.GetNextAttrName(name) == B_OK) {
			attr_info info;
			if (node.GetAttrInfo(name, &info) != B_OK)
				continue;
			if (strncmp(name, sen::attr::kRelationPrefix, strlen(sen::attr::kRelationPrefix)) == 0) {
				if (info.type == B_MESSAGE_TYPE)
					ReadRelations(node, id, name, info);
				continue;
			}
			if (strcmp(name, "Media:Thumbnail") == 0)
				entity.picture = HasForeignPicture(declaredType);
			if (IsLeftOut(name))
				continue;
			Property property;
			property.name = name;
			if (info.type == B_MESSAGE_TYPE) {
				// the annotations of the file (W3C Web Annotation statements) and what has the name of an ontology are data; the other messages are the state of programs
				if (!IsDataMessage(name) || !ReadMessageAttribute(node, name, info, &property.value)) {
					collected->messageAttributes++;
					continue;
				}
				entity.attributes.push_back(property);
				continue;
			}
			if (!ReadAttribute(node, name, info, &property.value))
				continue;
			// a list is written as its values, one statement each (not as the one text with separators that the file holds)
			const AttrRules::Rule rule = rules.Of(declaredType, name);
			if (rule.list.isList && property.value.type == Value::kString) {
				for (const std::string& value : sen::list::Split(property.value.text, rule.list.separator)) {
					property.value.text = value;
					entity.attributes.push_back(property);
				}
				continue;
			}
			entity.attributes.push_back(property);
		}
		if (!contentFolder.empty() && node.IsFile())
			CopyContent(ref, &entity);
		collected->dataset.entities.push_back(entity);
	}

	/**
	 * Copies the bytes of a file into the content folder under the name of their SHA-256 (the same bytes are there once) and says so in the entity. A file without bytes has no
	 * content; a file that cannot be read or copied is counted, and its entity stays in the export without bytes.
	 */
	void
	CopyContent(const entry_ref& ref, exchange::Entity* entity)
	{
		BFile source(&ref, B_READ_ONLY);
		off_t size = 0;
		if (source.InitCheck() != B_OK || source.GetSize(&size) != B_OK || size <= 0)
			return;

		BDirectory folder(contentFolder.c_str());
		BFile temporary;
		const std::string temporaryName = ".incoming-" + entity->id;
		if (folder.InitCheck() != B_OK || folder.CreateFile(temporaryName.c_str(), &temporary, false) != B_OK) {
			collected->contentFailed++;
			return;
		}
		sen::hash::Sha256 hasher;
		std::vector<char> buffer(256 * 1024);
		off_t copied = 0;
		bool fine = true;
		while (copied < size) {
			const ssize_t got = source.Read(buffer.data(), buffer.size());
			if (got <= 0) {
				fine = got == 0 && copied == size;
				break;
			}
			if (temporary.Write(buffer.data(), got) != got) {
				fine = false;
				break;
			}
			hasher.Update(buffer.data(), got);
			copied += got;
		}
		temporary.Unset();
		BEntry temporaryEntry(&folder, temporaryName.c_str());
		if (!fine || copied != size) {
			temporaryEntry.Remove();
			collected->contentFailed++;
			spdlog::warn("export: could not copy the bytes of {}", ref.name);
			return;
		}
		const std::string hex = hasher.Finish();
		BEntry existing(&folder, hex.c_str());
		if (existing.Exists())
			temporaryEntry.Remove();		// (the same bytes of another file)
		else if (temporaryEntry.Rename(hex.c_str()) != B_OK) {
			temporaryEntry.Remove();
			collected->contentFailed++;
			return;
		}
		entity->content = ContentIri(hex);
		entity->contentSize = size;
		collected->contentFiles++;
		collected->contentBytes += size;
	}

	static bool
	ReadMessageAttribute(BNode& node, const char* name, const attr_info& info, Value* value)
	{
		if (info.size <= 0 || info.size > 16 * 1024 * 1024)
			return false;
		std::vector<char> buffer(info.size);
		BMessage message;
		if (node.ReadAttr(name, B_MESSAGE_TYPE, 0, buffer.data(), info.size) != info.size || message.Unflatten(buffer.data()) != B_OK)
			return false;
		value->type = Value::kGroup;
		PropertiesOf(message, &value->group, 0);
		return !value->group.empty();
	}

	static bool
	ReadAttribute(BNode& node, const char* name, const attr_info& info, Value* value)
	{
		if (info.size <= 0) {
			// an empty string is a value, an empty anything else is none
			value->type = Value::kString;
			value->text.clear();
			return info.type == B_STRING_TYPE;
		}
		if (info.size > 256 * 1024)
			return false;
		std::vector<char> buffer(info.size + 1, '\0');
		if (node.ReadAttr(name, info.type, 0, buffer.data(), info.size) != info.size)
			return false;
		switch (info.type) {
			case B_STRING_TYPE:
			case B_MIME_STRING_TYPE:
				value->type = Value::kString;
				value->text = buffer.data();
				return true;
			case B_INT32_TYPE:
				if (info.size != 4)
					return false;
				value->type = Value::kInteger;
				value->text = std::to_string(*reinterpret_cast<int32*>(buffer.data()));
				return true;
			case B_INT64_TYPE:
				if (info.size != 8)
					return false;
				value->type = Value::kInteger;
				value->text = std::to_string(*reinterpret_cast<int64*>(buffer.data()));
				return true;
			case B_BOOL_TYPE:
				value->type = Value::kBool;
				value->text = buffer[0] != 0 ? "true" : "false";
				return true;
			case B_FLOAT_TYPE:
			{
				if (info.size != 4)
					return false;
				char text[48];
				snprintf(text, sizeof(text), "%.9g", *reinterpret_cast<float*>(buffer.data()));
				value->type = Value::kReal;
				value->text = text;
				return true;
			}
			case B_DOUBLE_TYPE:
			{
				if (info.size != 8)
					return false;
				char text[48];
				snprintf(text, sizeof(text), "%.17g", *reinterpret_cast<double*>(buffer.data()));
				value->type = Value::kReal;
				value->text = text;
				return true;
			}
			case B_TIME_TYPE:
				if (info.size != static_cast<ssize_t>(sizeof(time_t)))
					return false;
				value->type = Value::kTime;
				value->text = TimeToIso(static_cast<int64_t>(*reinterpret_cast<time_t*>(buffer.data())));
				return true;
		}
		return false;		// (raw data, pictures: the thumbnail is made again, the rest is not exchanged)
	}

	/** `SEN:REL:<type>`: a field for each target (its id), each a set of properties */
	void
	ReadRelations(BNode& node, const char* from, const char* attribute, const attr_info& info)
	{
		if (info.size <= 0 || info.size > 4 * 1024 * 1024)
			return;
		std::vector<char> buffer(info.size);
		BMessage targets;
		if (node.ReadAttr(attribute, B_MESSAGE_TYPE, 0, buffer.data(), info.size) != info.size || targets.Unflatten(buffer.data()) != B_OK)
			return;
		const std::string type = std::string("relation/") + (attribute + strlen(sen::attr::kRelationPrefix));
		char* target;
		type_code code;
		int32 count;
		for (int32 i = 0; targets.GetInfo(B_MESSAGE_TYPE, i, &target, &code, &count) == B_OK; i++) {
			for (int32 index = 0; index < count; index++) {
				BMessage set;
				if (targets.FindMessage(target, index, &set) != B_OK)
					continue;
				if (set.GetBool(sen::key::kPending, false)) {
					collected->pendingItems++;
					continue;
				}
				Relation relation;
				relation.type = type;
				relation.from = from;
				relation.to = target;
				relation.index = index;
				PropertiesOf(set, &relation.properties, 0);
				found.push_back(relation);
			}
		}
	}
};


/** whether a file is data of its own: not a context and not the file of an ontology (what defines the types) */
bool
IsData(const entry_ref& ref)
{
	BNode node(&ref);
	if (node.InitCheck() != B_OK)
		return false;
	char type[B_MIME_TYPE_LENGTH];
	return BNodeInfo(&node).GetType(type) != B_OK || (strcasecmp(type, sen::mime::kContext) != 0 && strcasecmp(type, sen::mime::kOntology) != 0);
}


}	// namespace


/**
 * Whether a relation says that a thing belongs to a context (an association with a Context object). Contexts are never part of an export, and an import associates
 * anew with the context that it is read into: nothing is missing when such a relation is not there. @param known what was asked before, by the id of the target
 */
static bool
IsMembership(RelationHandler* relations, const Relation& relation, std::map<std::string, bool>& known)
{
	if (relation.type != sen::mime::kAssociationRelation)
		return false;
	const auto found = known.find(relation.to);
	if (found != known.end())
		return found->second;
	entry_ref ref;
	const bool context = relations->QueryForUniqueSenId(relation.to.c_str(), &ref) == B_OK && relations->GetMimeTypeForRef(&ref).ICompare(sen::mime::kContext) == 0;
	known[relation.to] = context;
	return context;
}


/** only the relations between what is in the export; then the dataset says what it needs */
static void
KeepRelations(const Reader& reader, access::Levels levels, Collected* collected)
{
	std::map<std::string, bool> contexts;
	for (const Relation& relation : reader.found) {
		if (reader.withheld.count(relation.to) != 0 || !RelationAllowed(relation, levels)) {
			collected->relationsWithheld++;
			continue;
		}
		if (reader.ids.count(relation.to) == 0) {
			if (!IsMembership(reader.relations, relation, contexts))
				collected->relationsOutside++;
			continue;
		}
		collected->dataset.relations.push_back(relation);
	}
	DescribeDataset(&collected->dataset);
	spdlog::info("export: {} entities, {} relations ({} outside, {} pending, {} message attributes left out), {} files with their bytes ({} bytes, {} failed), withheld for their access level: {} restricted, {} private, {} relations",
		collected->dataset.entities.size(), collected->dataset.relations.size(), collected->relationsOutside, collected->pendingItems, collected->messageAttributes,
		collected->contentFiles, (long long)collected->contentBytes, collected->contentFailed, collected->withheld[access::kRestricted], collected->withheld[access::kPrivate],
		collected->relationsWithheld);
}


status_t
Collect(RelationHandler* relations, SenConfigHandler* config, const std::vector<std::string>& contexts, const std::string& contentFolder,
	access::Levels levels, Collected* collected, const Progress& progress)
{
	status_t result = B_OK;

	Reader reader;
	reader.relations = relations;
	reader.collected = collected;
	reader.levels = levels;
	if (!contentFolder.empty()) {
		result = create_directory(contentFolder.c_str(), 0755);
		if (result != B_OK && result != B_FILE_EXISTS)
			return result;
		reader.contentFolder = contentFolder;
	}
	bool canceled = false;

	// what is in a context is what is associated with it: where the files are kept says nothing. The default context is everything that SEN knows.
	for (const std::string& context : contexts) {
		if (canceled)
			break;
		std::vector<entry_ref> members;
		status_t found;
		if (context == sen::config::kContextDefault) {
			found = sen::QueryAllVolumes((BString(sen::attr::kId) << "==*").String(), &members);
		} else {
			entry_ref contextRef;
			found = config->GetContextDir(context.c_str(), &contextRef);
			if (found == B_OK)
				found = relations->AssociatedWith(contextRef, &members);
		}
		if (found != B_OK) {
			spdlog::warn("export: could not read the context {}: {}", context, strerror(found));
			continue;
		}
		collected->contexts++;
		if (progress && !progress("Reading " + context)) {
			canceled = true;
			break;
		}
		const size_t before = reader.found.size();
		for (const entry_ref& member : members) {
			if (!IsData(member))
				continue;
			reader.ReadFile(member);
			if (progress && reader.ids.size() % 25 == 0 && !progress(std::to_string(reader.ids.size()) + " objects read")) {
				canceled = true;
				break;
			}
		}

		// the classifications (topics, labels, ...) of what was read come along: they are not associated with the context themselves
		const size_t end = reader.found.size();
		for (size_t index = before; !canceled && index < end; index++) {
			if (reader.found[index].type != sen::mime::kAssociationRelation)
				continue;
			const std::string target = reader.found[index].to;	// (a copy: reading a file adds to the list)
			entry_ref ref;
			if (reader.ids.count(target) != 0 || relations->QueryForUniqueSenId(target.c_str(), &ref) != B_OK || !IsData(ref))
				continue;
			if (relations->GetMimeTypeForRef(&ref).StartsWith(sen::mime::kClassificationPrefix))
				reader.ReadFile(ref);
		}
	}
	if (canceled)
		return B_CANCELED;

	KeepRelations(reader, levels, collected);
	return B_OK;
}


status_t
CollectFiles(RelationHandler* relations, const std::vector<entry_ref>& files, access::Levels levels, Collected* collected, const Progress& progress)
{
	Reader reader;
	reader.relations = relations;
	reader.collected = collected;
	reader.levels = levels;
	size_t count = 0;
	for (const entry_ref& ref : files) {
		if (progress && (count++ % 100) == 0 && !progress("Reading " + std::to_string(files.size()) + " objects"))
			return B_CANCELED;
		reader.ReadFile(ref);
	}
	KeepRelations(reader, levels, collected);
	return B_OK;
}


std::string
ContentFolderOf(const std::string& exportFile)
{
	return exportFile + ".files";
}


std::string
ContentIri(const std::string& hex)
{
	return "urn:sha256:" + hex;
}


std::string
HexOfContentIri(const std::string& iri)
{
	static const std::string prefix = "urn:sha256:";
	if (iri.compare(0, prefix.size(), prefix) != 0 || iri.size() != prefix.size() + 64)
		return std::string();
	const std::string hex = iri.substr(prefix.size());
	for (char c : hex) {
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
			return std::string();
	}
	return hex;
}


size_t
CountContent(const Dataset& dataset)
{
	size_t count = 0;
	for (const Entity& entity : dataset.entities) {
		if (!HexOfContentIri(entity.content).empty())
			count++;
	}
	return count;
}

}	// namespace exchange
}	// namespace sen
