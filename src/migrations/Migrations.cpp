/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "Migrations.h"

#include <File.h>
#include <FindDirectory.h>
#include <Node.h>
#include <Path.h>
#include <String.h>
#include <fs_attr.h>

#include <string.h>

#include <map>
#include <string>

#include <spdlog/spdlog.h>

#include <sen/Sen.h>
#include <sen/SenList.h>
#include <sen/SenOntoCore.h>
#include <sen/SenOntoPeople.h>
#include <sen/SenProvenance.h>

#include "../relations/QueryUtil.h"

namespace sen {
namespace migration {

namespace {

/** the attribute that holds the relations of a type: SEN:REL:<the type without relation/> */
BString
RelationAttribute(const char* type)
{
	BString attribute(sen::attr::kRelationPrefix);
	attribute << (strncmp(type, sen::mime::kRelationPrefix, strlen(sen::mime::kRelationPrefix)) == 0 ? type + strlen(sen::mime::kRelationPrefix) : type);
	return attribute;
}

/** reads a message attribute; false if there is none, or it is no message */
bool
ReadMessage(BNode& node, const char* name, BMessage* message)
{
	attr_info info;
	if (node.GetAttrInfo(name, &info) != B_OK || info.type != B_MESSAGE_TYPE || info.size <= 0)
		return false;
	std::vector<char> buffer(info.size);
	return node.ReadAttr(name, B_MESSAGE_TYPE, 0, buffer.data(), info.size) == info.size && message->Unflatten(buffer.data()) == B_OK;
}

bool
WriteMessage(BNode& node, const char* name, const BMessage& message)
{
	ssize_t size = message.FlattenedSize();
	std::vector<char> buffer(size);
	return message.Flatten(buffer.data(), size) == B_OK && node.WriteAttr(name, B_MESSAGE_TYPE, 0, buffer.data(), size) == size;
}

/** the targets of the relations of the old type are added to those of the new one: a target that is there already stays as it is */
void
Merge(const BMessage& moving, BMessage* into)
{
	char* target;
	type_code type;
	int32 count;
	for (int32 index = 0; moving.GetInfo(B_MESSAGE_TYPE, index, &target, &type, &count) == B_OK; index++) {
		if (into->HasMessage(target))
			continue;
		// (there can be several relations to the same target, with different properties)
		for (int32 each = 0; each < count; each++) {
			BMessage properties;
			if (moving.FindMessage(target, each, &properties) == B_OK)
				into->AddMessage(target, &properties);
		}
	}
	// (the pending items of a lazy relation are fields like the targets; when it was worked out goes with it)
	const void* data;
	ssize_t size;
	if (!into->HasData(sen::key::kResolvedAt, B_TIME_TYPE) && moving.FindData(sen::key::kResolvedAt, B_TIME_TYPE, &data, &size) == B_OK)
		into->AddData(sen::key::kResolvedAt, B_TIME_TYPE, data, size);
}

}	// namespace


Counts
RenameRelationTypes(const std::vector<Rename>& renames, bool dryRun)
{
	Counts counts;

	std::vector<entry_ref> objects;
	status_t result = sen::QueryAllVolumes((BString(sen::attr::kId) << "==*").String(), &objects);
	if (result != B_OK) {
		// (a volume that has no index for SEN:ID has no SEN objects that this could find: a query that cannot run anywhere is a failure)
		spdlog::error("migration: the SEN objects could not be looked up: {}", strerror(result));
		counts.failed++;
		return counts;
	}

	for (const entry_ref& object : objects) {
		BNode node(&object);
		if (node.InitCheck() != B_OK)
			continue;

		for (const Rename& rename : renames) {
			BString from = RelationAttribute(rename.from), to = RelationAttribute(rename.to);
			BMessage moving;
			if (!ReadMessage(node, from.String(), &moving))
				continue;
			if (dryRun) {
				counts.changed++;
				continue;
			}

			BMessage moved;
			if (!ReadMessage(node, to.String(), &moved))
				moved.MakeEmpty();
			Merge(moving, &moved);

			if (!WriteMessage(node, to.String(), moved)) {
				spdlog::error("migration: could not write {} of {}", to.String(), object.name);
				counts.failed++;
				continue;
			}
			// (the old one goes only after the new one is there: a step that stops now is run again)
			if (node.RemoveAttr(from.String()) != B_OK) {
				spdlog::error("migration: could not remove {} of {}", from.String(), object.name);
				counts.failed++;
				continue;
			}
			spdlog::info("migration: the relations of {} are of type {} now ({})", object.name, rename.to, from.String());
			counts.changed++;
		}
	}
	return counts;
}


namespace {

/** 1: the base of the personal relations was called Knows (relation.person.knows), it is PersonalRelation (relation.person) */
Counts
PersonalRelation(bool dryRun)
{
	return RenameRelationTypes({
		{"relation/x-vnd.sen-labs.relation.person.knows", "relation/x-vnd.sen-labs.relation.person"},
	}, dryRun);
}

}	// namespace


namespace {

/** the value of a string attribute, empty if it has none */
BString
StringAttr(BNode& node, const char* name)
{
	BString value;
	node.ReadAttrString(name, &value);
	value.Trim();
	return value;
}

bool
HasAttr(BNode& node, const char* name)
{
	attr_info info;
	return node.GetAttrInfo(name, &info) == B_OK;
}

}	// namespace


std::vector<entry_ref>
FindContacts()
{
	std::vector<entry_ref> contacts;
	BString predicate("BEOS:TYPE==\"");
	predicate << sen::onto::people::mime::kPeoplePerson << "\"";
	sen::QueryAllVolumes(predicate.String(), &contacts);
	return contacts;
}


Counts
UpsertPeopleAttributes(const std::vector<entry_ref>& contacts, bool dryRun)
{
	namespace people = sen::onto::people::attr;
	struct Mapping {
		const char*	from;
		const char*	to;
	};
	// (the phone: the first that the contact has of these)
	static const Mapping kSimple[] = {
		{people::kBeName, people::kName},
		{people::kBeEmail, people::kMbox},
		{people::kBeUrl, people::kHomepage},
	};
	static const char* const kPhones[] = {people::kBeMphone, people::kBeHphone, people::kBeWphone};

	Counts counts;
	for (const entry_ref& contact : contacts) {
		BNode node(&contact);
		if (node.InitCheck() != B_OK)
			continue;

		// what is to be added: attribute name and value
		std::vector<std::pair<const char*, BString>> additions;
		for (const Mapping& mapping : kSimple) {
			BString value = StringAttr(node, mapping.from);
			if (!value.IsEmpty() && !HasAttr(node, mapping.to))
				additions.push_back({mapping.to, value});
		}
		if (!HasAttr(node, people::kPhone)) {
			for (const char* phone : kPhones) {
				BString value = StringAttr(node, phone);
				if (!value.IsEmpty()) {
					additions.push_back({people::kPhone, value});
					break;
				}
			}
		}
		// the groups of People are "Family, Friends": a list
		BString groups = StringAttr(node, people::kBeGroup);
		if (!groups.IsEmpty() && !HasAttr(node, people::kGroups)) {
			std::vector<std::string> values;
			for (const std::string& group : sen::list::Split(groups.String(), ',')) {
				BString trimmed(group.c_str());
				trimmed.Trim();
				if (!trimmed.IsEmpty())
					values.push_back(trimmed.String());
			}
			if (!values.empty())
				additions.push_back({people::kGroups, BString(sen::list::Join(values, ',').c_str())});
		}

		if (additions.empty())
			continue;
		if (dryRun) {
			counts.changed++;
			continue;
		}

		bool failed = false;
		for (const auto& addition : additions) {
			ssize_t size = addition.second.Length() + 1;
			if (node.WriteAttr(addition.first, B_STRING_TYPE, 0, addition.second.String(), size) != size) {
				spdlog::error("migration: could not write {} of {}", addition.first, contact.name);
				failed = true;
			}
		}
		if (failed)
			counts.failed++;
		else {
			spdlog::info("migration: {} got {} standard attributes", contact.name, (int) additions.size());
			counts.changed++;
		}
	}
	return counts;
}


namespace {

Counts
PeopleAttributes(bool dryRun)
{
	return UpsertPeopleAttributes(FindContacts(), dryRun);
}

}	// namespace


const std::vector<OptionalStep>&
OptionalSteps()
{
	static const std::vector<OptionalStep> steps = {
		{"people-attributes", sen::onto::people::mime::kPeoplePerson, "person",
			"the contacts of People get the standard attributes (name, e-mail, phone, homepage, groups), People's own stay as they are", PeopleAttributes},
	};
	return steps;
}


bool
NamesOptionalStep(const OptionalStep& step, const char* word)
{
	if (word == NULL || word[0] == '\0')
		return false;
	if (strcmp(word, step.name) == 0 || strcmp(word, step.type) == 0 || strcmp(word, step.shortName) == 0)
		return true;
	const char* subtype = strchr(step.type, '/');
	return subtype != NULL && strcmp(word, subtype + 1) == 0;
}


/**
 * 2: the relations of the ontologies (an ontology provides a type, a type refers to another: the Dependency and the Reference) were made by the installer with no
 * provenance when the program that made them had gone before the server looked at who it was. The server keeps the ontologies up to date: it signs them.
 */
Counts
OntologyProvenance(bool dryRun)
{
	Counts counts;
	std::vector<entry_ref> objects;
	status_t result = sen::QueryAllVolumes((BString(sen::attr::kId) << "==*").String(), &objects);
	if (result != B_OK) {
		spdlog::error("migration: the SEN objects could not be looked up: {}", strerror(result));
		counts.failed++;
		return counts;
	}

	for (const entry_ref& object : objects) {
		BNode node(&object);
		if (node.InitCheck() != B_OK)
			continue;
		for (const char* type : {sen::onto::core::mime::kDependency, sen::onto::core::mime::kReference}) {
			const BString attribute = RelationAttribute(type);
			BMessage sets;
			if (!ReadMessage(node, attribute.String(), &sets))
				continue;

			bool changed = false;
			char* target;
			type_code code;
			int32 count;
			for (int32 index = 0; sets.GetInfo(B_MESSAGE_TYPE, index, &target, &code, &count) == B_OK; index++) {
				for (int32 each = 0; each < count; each++) {
					BMessage set;
					if (sets.FindMessage(target, each, &set) != B_OK || set.HasString(sen::onto::core::attr::kRelProvenance))
						continue;
					set.AddString(sen::onto::core::attr::kRelProvenance, sen::kServerSignature);
					sets.ReplaceMessage(target, each, &set);
					changed = true;
				}
			}
			if (!changed)
				continue;
			if (!dryRun && !WriteMessage(node, attribute.String(), sets)) {
				spdlog::error("migration: could not write {} of {}", attribute.String(), object.name);
				counts.failed++;
				continue;
			}
			counts.changed++;
		}
	}
	return counts;
}


/**
 * 3: the relations of the ontologies to their types show what the type is: the description of the type in the MIME database (the long one, else the short one) is the Description of the
 * relation (SEN:REL:Desc), as the installer makes it now.
 */
Counts
OntologyDescriptions(bool dryRun)
{
	Counts counts;
	std::vector<entry_ref> objects;
	status_t result = sen::QueryAllVolumes((BString(sen::attr::kId) << "==*").String(), &objects);
	if (result != B_OK) {
		spdlog::error("migration: the SEN objects could not be looked up: {}", strerror(result));
		counts.failed++;
		return counts;
	}

	// the files by their SEN:ID (the targets of the relations are kept by it)
	std::map<std::string, entry_ref> byId;
	for (const entry_ref& object : objects) {
		BNode node(&object);
		BString id;
		if (node.InitCheck() == B_OK && node.ReadAttrString(sen::attr::kId, &id) == B_OK && !id.IsEmpty())
			byId[id.String()] = object;
	}

	for (const entry_ref& object : objects) {
		BNode node(&object);
		if (node.InitCheck() != B_OK)
			continue;
		for (const char* type : {sen::onto::core::mime::kDependency, sen::onto::core::mime::kReference}) {
			const BString attribute = RelationAttribute(type);
			BMessage sets;
			if (!ReadMessage(node, attribute.String(), &sets))
				continue;

			bool changed = false;
			char* target;
			type_code code;
			int32 count;
			for (int32 index = 0; sets.GetInfo(B_MESSAGE_TYPE, index, &target, &code, &count) == B_OK; index++) {
				auto found = byId.find(target);
				if (found == byId.end())
					continue;
				BNode typeNode(&found->second);
				BString description;
				if (typeNode.InitCheck() != B_OK)
					continue;
				if (typeNode.ReadAttrString("META:L:DESC", &description) != B_OK || description.IsEmpty())
					typeNode.ReadAttrString("META:S:DESC", &description);
				if (description.IsEmpty())
					continue;
				for (int32 each = 0; each < count; each++) {
					BMessage set;
					if (sets.FindMessage(target, each, &set) != B_OK || set.HasString(sen::onto::core::attr::kRelDesc))
						continue;
					set.AddString(sen::onto::core::attr::kRelDesc, description.String());
					sets.ReplaceMessage(target, each, &set);
					changed = true;
				}
			}
			if (!changed)
				continue;
			if (!dryRun && !WriteMessage(node, attribute.String(), sets)) {
				spdlog::error("migration: could not write {} of {}", attribute.String(), object.name);
				counts.failed++;
				continue;
			}
			counts.changed++;
		}
	}
	return counts;
}


/**
 * 4: the provenance of relations is pav:importedBy (the program), or pav:importedFrom (a web source), not prov:wasAttributedTo any more (which stays what it says: who
 * something is credited to). On a file itself only the signature of a program moves; who a thing is attributed to stays.
 */
Counts
ProvenanceNames(bool dryRun)
{
	Counts counts;
	std::vector<entry_ref> objects;
	status_t result = sen::QueryAllVolumes((BString(sen::attr::kId) << "==*").String(), &objects);
	if (result != B_OK) {
		spdlog::error("migration: the SEN objects could not be looked up: {}", strerror(result));
		counts.failed++;
		return counts;
	}

	for (const entry_ref& object : objects) {
		BNode node(&object);
		if (node.InitCheck() != B_OK)
			continue;
		bool changed = false, failed = false;

		// (the names first: the attributes are written while they are gone through)
		std::vector<BString> attributes;
		char name[B_ATTR_NAME_LENGTH];
		node.RewindAttrs();
		while (node.GetNextAttrName(name) == B_OK) {
			if (strncmp(name, sen::attr::kRelationPrefix, strlen(sen::attr::kRelationPrefix)) == 0)
				attributes.push_back(name);
		}
		for (const BString& attribute : attributes) {
			BMessage sets;
			if (!ReadMessage(node, attribute.String(), &sets))
				continue;
			bool converted = false;
			char* field;
			type_code code;
			int32 count;
			for (int32 index = 0; sets.GetInfo(B_MESSAGE_TYPE, index, &field, &code, &count) == B_OK; index++) {
				for (int32 each = 0; each < count; each++) {
					BMessage set;
					if (sets.FindMessage(field, each, &set) == B_OK && sen::provenance::ConvertRelation(&set)) {
						sets.ReplaceMessage(field, each, &set);
						converted = true;
					}
				}
			}
			if (!converted)
				continue;
			changed = true;
			if (!dryRun && !WriteMessage(node, attribute.String(), sets)) {
				spdlog::error("migration: could not write {} of {}", attribute.String(), object.name);
				failed = true;
			}
		}

		BString attributedTo;
		if (node.ReadAttrString(sen::provenance::kAttributedTo, &attributedTo) == B_OK && attributedTo.StartsWith("application/")) {
			changed = true;
			if (!dryRun) {
				BString importedBy;
				if ((node.ReadAttrString(sen::provenance::kImportedBy, &importedBy) == B_OK
						|| node.WriteAttrString(sen::provenance::kImportedBy, &attributedTo) == B_OK)
						&& node.RemoveAttr(sen::provenance::kAttributedTo) == B_OK) {
					// (moved)
				} else {
					spdlog::error("migration: could not move the provenance of {}", object.name);
					failed = true;
				}
			}
		}

		if (failed)
			counts.failed++;
		else if (changed)
			counts.changed++;
	}
	return counts;
}


const std::vector<Step>&
Steps()
{
	static const std::vector<Step> steps = {
		{1, "personal-relation", "the relation type person.knows is person (PersonalRelation) now", PersonalRelation},
		{2, "ontology-provenance", "the relations of the ontologies that have no provenance are signed by the server", OntologyProvenance},
		{3, "ontology-descriptions", "the relations of the ontologies show the description of their type", OntologyDescriptions},
		{4, "provenance", "relations and files keep their provenance in pav:importedBy and pav:importedFrom", ProvenanceNames},
	};
	return steps;
}


VersionStore
SettingsFileStore()
{
	auto path = []() {
		BPath settings;
		if (find_directory(B_USER_SETTINGS_DIRECTORY, &settings) != B_OK || settings.Append("sen") != B_OK || settings.Append(sen::config::kSettingsFile) != B_OK)
			settings.Unset();
		return settings;
	};

	VersionStore store;
	store.read = [path]() -> int32 {
		BPath settings = path();
		BFile file(settings.Path(), B_READ_ONLY);
		BMessage message;
		return settings.InitCheck() == B_OK && file.InitCheck() == B_OK && message.Unflatten(&file) == B_OK ? message.GetInt32(kDataVersionKey, 0) : 0;
	};
	store.write = [path](int32 version) -> status_t {
		BPath settings = path();
		if (settings.InitCheck() != B_OK)
			return B_ERROR;
		BMessage message;
		{
			BFile file(settings.Path(), B_READ_ONLY);
			if (file.InitCheck() == B_OK)
				message.Unflatten(&file);
		}
		message.RemoveName(kDataVersionKey);
		message.AddInt32(kDataVersionKey, version);
		BFile file(settings.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
		status_t result = file.InitCheck();
		return result == B_OK ? message.Flatten(&file) : result;
	};
	return store;
}


std::vector<Report>
Run(const VersionStore& store, bool dryRun)
{
	std::vector<Report> reports;
	int32 stored = store.read ? store.read() : 0;
	bool stopped = false;

	for (const Step& step : Steps()) {
		Report report = {&step, Counts(), step.version <= stored, false, false};
		if (!report.wasDone && !stopped) {
			spdlog::info("migration {} ({}){}", step.version, step.name, dryRun ? ", counting only" : "");
			report.counts = step.run(dryRun);
			report.ran = true;
			if (report.counts.failed > 0) {
				spdlog::error("migration {} ({}): {} could not be changed, it is run again at the next start", step.version, step.name,
					(int) report.counts.failed);
				stopped = true;
			} else if (!dryRun) {
				report.recorded = store.write && store.write(step.version) == B_OK;
				if (!report.recorded) {
					spdlog::error("migration {} ({}) is done, but could not be recorded", step.version, step.name);
					stopped = true;
				}
				stored = step.version;
			}
		}
		reports.push_back(report);
	}
	return reports;
}

}	// namespace migration
}	// namespace sen
