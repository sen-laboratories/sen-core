/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "Exchange.h"

#include "../stats/SenStats.h"

#include <Directory.h>
#include <Entry.h>
#include <FindDirectory.h>
#include <Message.h>
#include <MimeType.h>
#include <Node.h>
#include <Path.h>
#include <Roster.h>
#include <String.h>
#include <fs_attr.h>

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <map>
#include <set>
#include <vector>

#include <sen/Sen.h>

#include <spdlog/spdlog.h>

namespace sen {
namespace exchange {

namespace {

/** an ontology as the file of the user says: `~/config/settings/sen/ontologies/people` */
struct Installed {
	Ontology	ontology;
	std::string	id;
};

BPath
SettingsFolder(const char* below)
{
	BPath path;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) != B_OK || path.Append(below) != B_OK)
		return BPath();
	return path;
}

std::string
TextAttribute(BNode& node, const char* name)
{
	BString text;
	if (node.ReadAttrString(name, &text) != B_OK)
		return std::string();
	return text.String();
}

/** the ontologies that are installed, with the SEN:ID of their file */
std::vector<Installed>
InstalledOntologies()
{
	std::vector<Installed> found;
	BPath folder = SettingsFolder("sen/ontologies");
	if (folder.InitCheck() != B_OK)
		return found;
	BDirectory directory(folder.Path());
	entry_ref ref;
	while (directory.GetNextRef(&ref) == B_OK) {
		BNode node(&ref);
		if (node.InitCheck() != B_OK)
			continue;
		Installed installed;
		installed.ontology.name = ref.name;
		installed.ontology.version = TextAttribute(node, sen::attr::kOntologyVersion);
		installed.ontology.description = TextAttribute(node, sen::attr::kOntologyDescription);
		installed.ontology.source = TextAttribute(node, sen::attr::kOntologySchemaUrl);
		installed.ontology.package = std::string("sen_ontology_") + ref.name;
		installed.id = TextAttribute(node, sen::attr::kId);
		found.push_back(installed);
	}
	return found;
}

/** the ontology that defines a type: the target of its relation "defined by" (the MIME database of the user has it as an attribute of the type) */
std::string
DefiningOntology(const std::string& type, const std::vector<Installed>& ontologies)
{
	BPath path = SettingsFolder("mime_db");
	if (path.InitCheck() != B_OK || path.Append(type.c_str()) != B_OK)
		return std::string();
	BNode node(path.Path());
	if (node.InitCheck() != B_OK)
		return std::string();
	const std::string attribute = std::string(sen::attr::kRelationPrefix) + "x-vnd.sen-labs.relation.dependency";
	attr_info info;
	if (node.GetAttrInfo(attribute.c_str(), &info) != B_OK || info.size <= 0 || info.size > 64 * 1024)
		return std::string();
	std::vector<char> buffer(info.size);
	BMessage targets;
	if (node.ReadAttr(attribute.c_str(), B_MESSAGE_TYPE, 0, buffer.data(), info.size) != info.size || targets.Unflatten(buffer.data()) != B_OK)
		return std::string();
	char* id;
	type_code code;
	for (int32 i = 0; targets.GetInfo(B_MESSAGE_TYPE, i, &id, &code) == B_OK; i++) {
		for (const Installed& installed : ontologies) {
			if (installed.id == id)
				return installed.ontology.name;
		}
	}
	return std::string();
}

/** the numbers of a version (`0.1.10`) compared one by one; -1, 0, 1 */
int
CompareVersions(const std::string& a, const std::string& b)
{
	const char* x = a.c_str();
	const char* y = b.c_str();
	while (*x != '\0' || *y != '\0') {
		const long left = strtol(x, const_cast<char**>(&x), 10);
		const long right = strtol(y, const_cast<char**>(&y), 10);
		if (left != right)
			return left < right ? -1 : 1;
		if (*x == '.')
			x++;
		else if (*x != '\0')
			break;
		if (*y == '.')
			y++;
		else if (*y != '\0')
			break;
	}
	return 0;
}

bool
StartsWith(const std::string& text, const char* start)
{
	return text.compare(0, strlen(start), start) == 0;
}

}	// namespace


void
DescribeDataset(Dataset* dataset)
{
	dataset->generatedAt = TimeToIso(static_cast<int64_t>(time(NULL)));
	dataset->software = std::string("SEN Server ") + sen::stats::VersionOnly().String();

	// the types that the data uses
	std::set<std::string> used;
	for (const Entity& entity : dataset->entities) {
		const std::string& type = entity.semanticType.empty() ? entity.mimeType : entity.semanticType;
		if (StartsWith(type, "entity/") || StartsWith(type, "classification/"))
			used.insert(type);
	}
	for (const Relation& relation : dataset->relations) {
		if (StartsWith(relation.type, "relation/"))
			used.insert(relation.type);
	}

	const std::vector<Installed> installed = InstalledOntologies();
	std::set<std::string> needed;
	for (const std::string& type : used) {
		TypeInfo info;
		info.mimeType = type;
		info.relation = StartsWith(type, "relation/");
		char label[B_MIME_TYPE_LENGTH];
		if (BMimeType(type.c_str()).GetShortDescription(label) == B_OK)
			info.label = label;
		info.ontology = DefiningOntology(type, installed);
		if (!info.ontology.empty())
			needed.insert(info.ontology);
		dataset->types.push_back(info);
	}

	// every ontology builds on the core ontology (its package requires the package of core)
	bool other = false;
	for (const std::string& name : needed)
		other = other || name != "core";
	if (other)
		needed.insert("core");
	for (const std::string& name : needed) {
		for (const Installed& candidate : installed) {
			if (candidate.ontology.name != name)
				continue;
			Ontology ontology = candidate.ontology;
			if (name != "core")
				ontology.dependencies.push_back("core");
			dataset->ontologies.push_back(ontology);
		}
	}
}


std::vector<OntologyNeed>
CheckOntologies(const Dataset& dataset)
{
	std::vector<OntologyNeed> needs;
	const std::vector<Installed> installed = InstalledOntologies();
	BPath data;
	for (const Ontology& wanted : dataset.ontologies) {
		OntologyNeed need;
		need.name = wanted.name;
		need.package = wanted.package.empty() ? std::string("sen_ontology_") + wanted.name : wanted.package;
		need.wanted = wanted.version;
		need.state = OntologyNeed::kMissing;
		for (const Installed& have : installed) {
			if (have.ontology.name != wanted.name)
				continue;
			need.installed = have.ontology.version;
			need.state = !wanted.version.empty() && !have.ontology.version.empty() && CompareVersions(have.ontology.version, wanted.version) < 0
				? OntologyNeed::kOlder : OntologyNeed::kFine;
		}
		if (need.state == OntologyNeed::kMissing) {
			// (a package that is installed but not yet taken over by the server has its data folder)
			static const directory_which places[] = {B_SYSTEM_DATA_DIRECTORY, B_USER_DATA_DIRECTORY, B_SYSTEM_NONPACKAGED_DATA_DIRECTORY, B_USER_NONPACKAGED_DATA_DIRECTORY};
			for (directory_which place : places) {
				BPath path;
				if (find_directory(place, &path) == B_OK && path.Append("sen/ontologies") == B_OK && path.Append(wanted.name.c_str()) == B_OK && BEntry(path.Path()).Exists())
					need.state = OntologyNeed::kFine;
			}
		}
		needs.push_back(need);
	}
	// the types of an ontology that the file does not list: nothing to check
	return needs;
}


status_t
InstallPackages(const std::vector<std::string>& packages)
{
	if (packages.empty())
		return B_BAD_VALUE;
	// pkgman asks for the confirmation itself, in a Terminal that the user sees
	std::string command = "pkgman install";
	for (const std::string& package : packages) {
		for (char c : package) {
			if (!(isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || c == '~'))
				return B_BAD_VALUE;		// (a package name that is none: nothing is handed to a shell)
		}
		command += " " + package;
	}
	command += "; echo; echo 'Done. Press Return to close.'; read answer";
	const char* arguments[] = {"-t", "Install SEN ontologies", "/bin/sh", "-c", command.c_str()};
	const status_t result = be_roster->Launch("application/x-vnd.Haiku-Terminal", 5, arguments);
	if (result != B_OK)
		spdlog::error("could not open Terminal for pkgman: {}", strerror(result));
	return result;
}

}	// namespace exchange
}	// namespace sen
