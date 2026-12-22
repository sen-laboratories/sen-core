/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "Scripting.h"

#include "../config/SenConfigHandler.h"
#include "../exchange/Exchange.h"
#include "../relations/RelationHandler.h"

#include <Application.h>
#include <Entry.h>
#include <Path.h>
#include <PropertyInfo.h>
#include <String.h>

#include <algorithm>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <sen/SenContexts.h>

#include <spdlog/spdlog.h>

namespace sen {
namespace scripting {

namespace {

property_info sProperties[] = {
	{kAttributions, {B_GET_PROPERTY, 0}, {B_DIRECT_SPECIFIER, B_NAME_SPECIFIER, 0},
		"The attributions (Markdown) of the objects (ref), of an export (file) or of contexts (context); the name is a context or an export.", 0,
		{B_STRING_TYPE}},
	{kExport, {B_EXECUTE_PROPERTY, 0}, {B_DIRECT_SPECIFIER, B_NAME_SPECIFIER, 0},
		"Exports contexts into a file: path (or the name), context, format, creator, license, restricted, private, content, overwrite.", 0, {B_STRING_TYPE}},
	{0}
};


/** a text of the request; hey makes an entry_ref of what looks like a file, so that is taken too (as its path, or its name) */
bool
TextAt(const BMessage& request, const char* field, int32 index, std::string* text, bool asPath)
{
	const char* string = NULL;
	if (request.FindString(field, index, &string) == B_OK && string != NULL) {
		*text = string;
		return true;
	}
	entry_ref ref;
	if (request.FindRef(field, index, &ref) != B_OK)
		return false;
	if (!asPath) {
		*text = ref.name;
		return true;
	}
	BPath path(&ref);
	if (path.InitCheck() != B_OK)
		return false;
	*text = path.Path();
	return true;
}


bool
RefAt(const BMessage& request, const char* field, int32 index, entry_ref* ref)
{
	if (request.FindRef(field, index, ref) == B_OK)
		return true;
	const char* path = NULL;
	return request.FindString(field, index, &path) == B_OK && path != NULL && get_ref_for_path(path, ref) == B_OK;
}


bool
Flag(const BMessage& request, const char* field)
{
	bool value = false;
	if (request.FindBool(field, &value) == B_OK)
		return value;
	const char* text = NULL;
	if (request.FindString(field, &text) == B_OK && text != NULL)
		return strcmp(text, "true") == 0 || strcmp(text, "yes") == 0 || strcmp(text, "1") == 0;
	return request.GetInt32(field, 0) != 0;
}


access::Levels
LevelsOf(const BMessage& request)
{
	access::Levels levels = access::kOnlyPublic;
	if (Flag(request, "restricted"))
		levels |= access::Bit(access::kRestricted);
	if (Flag(request, "private"))
		levels |= access::Bit(access::kPrivate);
	return levels;
}


/** who shares it: what the request says, else what was chosen last in the Export window */
void
SharingOf(const BMessage& request, std::string* creator, std::string* license)
{
	exchange::LoadSharing(creator, license);
	std::string text;
	if (TextAt(request, "creator", 0, &text, false))
		*creator = text;
	const char* iri = NULL;
	if (request.FindString("license", &iri) == B_OK && iri != NULL)
		*license = iri;
}


/** the contexts that the request names, else the current one */
std::vector<std::string>
ContextsOf(const BMessage& request)
{
	std::vector<std::string> contexts;
	std::string name;
	for (int32 i = 0; TextAt(request, "context", i, &name, false); i++)
		contexts.push_back(name);
	if (contexts.empty()) {
		std::vector<std::string> all;
		std::string current;
		sen::contexts::List(&all, &current);
		contexts.push_back(current);
	}
	return contexts;
}


status_t
CollectContexts(const BMessage& request, RelationHandler* relations, SenConfigHandler* config, const std::string& contentFolder, exchange::Collected* collected,
	std::string* message)
{
	const std::vector<std::string> contexts = ContextsOf(request);
	std::vector<std::string> all;
	std::string current;
	sen::contexts::List(&all, &current);
	for (const std::string& context : contexts) {
		if (std::find(all.begin(), all.end(), context) == all.end()) {
			*message = "there is no context \"" + context + "\"";
			return B_NAME_NOT_FOUND;
		}
		collected->dataset.title += (collected->dataset.title.empty() ? "" : ", ") + context;
	}
	return exchange::Collect(relations, config, contexts, contentFolder, LevelsOf(request), collected, exchange::Progress());
}


/** pictures are credited only for the objects that show theirs */
void
KeepPictured(const BMessage& request, exchange::Dataset* dataset)
{
	std::set<std::string> pictured;
	const char* id = NULL;
	for (int32 i = 0; request.FindString("pictured", i, &id) == B_OK; i++)
		pictured.insert(id);
	for (exchange::Entity& entity : dataset->entities) {
		if (pictured.count(entity.id) != 0)
			continue;
		entity.picture = false;
		entity.attributes.erase(std::remove_if(entity.attributes.begin(), entity.attributes.end(), [](const exchange::Property& property) {
			return property.name == "schema:image" || property.name == "schema:logo" || property.name == "schema:creditText" || property.name == "schema:license";
		}), entity.attributes.end());
	}
}


status_t
Attributions(const BMessage& request, RelationHandler* relations, SenConfigHandler* config, BMessage* answer, std::string* message)
{
	exchange::Collected collected;
	entry_ref ref;
	status_t status = B_OK;
	if (request.HasRef("file") || request.HasString("file")) {
		exchange::ReadResult read;
		if (!RefAt(request, "file", 0, &ref))
			return B_ENTRY_NOT_FOUND;
		status = exchange::ReadExport(ref, &collected.dataset, &read);
		if (status == B_BAD_DATA)
			*message = "the file holds no statements (it is no export)";
	} else {
		if (request.HasRef("ref") || request.HasString("ref")) {
			std::vector<entry_ref> files;
			for (int32 i = 0; RefAt(request, "ref", i, &ref); i++)
				files.push_back(ref);
			status = exchange::CollectFiles(relations, files, access::kAllLevels, &collected, exchange::Progress());
		} else
			status = CollectContexts(request, relations, config, std::string(), &collected, message);
		SharingOf(request, &collected.dataset.creator, &collected.dataset.license);
	}
	if (status != B_OK)
		return status;
	if (Flag(request, "onlyPictured"))
		KeepPictured(request, &collected.dataset);
	answer->AddString("result", exchange::AttributionText(collected.dataset).c_str());
	return B_OK;
}


status_t
Export(const BMessage& request, RelationHandler* relations, SenConfigHandler* config, BMessage* answer, std::string* message)
{
	std::string path;
	if (!TextAt(request, "path", 0, &path, true) || path.empty() || path[0] != '/') {
		*message = "path (an absolute path of the file to write) is missing";
		return B_BAD_VALUE;
	}
	std::string format;
	if (!TextAt(request, "format", 0, &format, false))
		format = path.size() > 7 && path.compare(path.size() - 7, 7, ".jsonld") == 0 ? "jsonld" : "nq";
	if (format != "nq" && format != "jsonld") {
		*message = "format is nq or jsonld";
		return B_BAD_VALUE;
	}
	if (!Flag(request, "overwrite") && BEntry(path.c_str()).Exists())
		return B_FILE_EXISTS;

	exchange::Collected collected;
	const std::string contentFolder = Flag(request, "content") ? exchange::ContentFolderOf(path) : std::string();
	status_t status = CollectContexts(request, relations, config, contentFolder, &collected, message);
	if (status != B_OK)
		return status;
	std::string creator, license, creditsPath;
	SharingOf(request, &creator, &license);
	exchange::Gaps gaps;
	status = exchange::WriteExport(&collected.dataset, path, format == "jsonld", creator, license, &gaps, &creditsPath);
	if (status != B_OK)
		return status;
	answer->AddString("result", path.c_str());
	answer->AddString("attributions", creditsPath.c_str());
	answer->AddInt32("entities", static_cast<int32>(collected.dataset.entities.size()));
	answer->AddInt32("relations", static_cast<int32>(collected.dataset.relations.size()));
	answer->AddInt32("uncredited", static_cast<int32>(gaps.pictures));
	answer->AddInt32("unlicensed", static_cast<int32>(gaps.files));
	return B_OK;
}

}	// namespace


status_t
AddSuite(BMessage* data)
{
	BPropertyInfo info(sProperties);
	status_t status = data->AddString("suites", kSuiteName);
	if (status == B_OK)
		status = data->AddFlat("messages", &info);
	return status;
}


bool
Owns(BMessage* message, int32 index, BMessage* specifier, int32 form, const char* property)
{
	BPropertyInfo info(sProperties);
	return info.FindMatch(message, index, specifier, form, property) >= 0;
}


bool
Handle(BMessage* message, RelationHandler* relations, SenConfigHandler* config)
{
	if (message->what != B_GET_PROPERTY && message->what != B_EXECUTE_PROPERTY)
		return false;
	int32 index = 0, form = 0;
	BMessage specifier;
	const char* property = NULL;
	if (message->GetCurrentSpecifier(&index, &specifier, &form, &property) != B_OK || property == NULL
			|| !Owns(message, index, &specifier, form, property))
		return false;
	const bool attributions = strcmp(property, kAttributions) == 0;
	// by name (what `hey` can write: `GET Attributions Demo`, `DO Export /path/file.sen.nq with ...`): a context or an export for the attributions, the file of an export
	const BString name(form == B_NAME_SPECIFIER ? specifier.GetString("name", "") : "");
	BMessage* request = be_app->DetachCurrentMessage();
	if (request == NULL)
		return false;
	if (!name.IsEmpty())
		request->AddString(!attributions ? "path" : name[0] == '/' ? "file" : "context", name);
	std::thread([request, relations, config, attributions]() {
		BMessage answer(B_REPLY);
		std::string text;
		const status_t status = attributions ? Attributions(*request, relations, config, &answer, &text) : Export(*request, relations, config, &answer, &text);
		answer.AddInt32("error", status);
		if (status != B_OK) {
			answer.AddString("message", text.empty() ? strerror(status) : text.c_str());
			spdlog::warn("scripting: {} failed: {}", attributions ? kAttributions : kExport, text.empty() ? strerror(status) : text.c_str());
		}
		request->SendReply(&answer);
		delete request;
	}).detach();
	return true;
}

}	// namespace scripting
}	// namespace sen
