/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "Exchange.h"

#include <File.h>
#include <FindDirectory.h>
#include <Message.h>
#include <NodeInfo.h>
#include <Path.h>

#include <sen/SenRdf.h>

namespace sen {
namespace exchange {

namespace {

/** the settings of who shares an export: a flattened message in the settings of SEN */
status_t
SharingSettingsPath(BPath* path)
{
	status_t result = find_directory(B_USER_SETTINGS_DIRECTORY, path);
	if (result == B_OK)
		result = path->Append("sen/export.settings");
	return result;
}


/** the text of the file, all of it */
status_t
ReadAll(const entry_ref& ref, std::string* text)
{
	BFile file(&ref, B_READ_ONLY);
	status_t result = file.InitCheck();
	off_t size = 0;
	if (result == B_OK)
		result = file.GetSize(&size);
	if (result != B_OK)
		return result;
	if (size > 1024LL * 1024 * 1024)
		return B_NO_MEMORY;
	text->resize(static_cast<size_t>(size));
	if (size > 0 && file.Read(&(*text)[0], static_cast<size_t>(size)) != size)
		return B_IO_ERROR;
	return B_OK;
}

}	// namespace


void
LoadSharing(std::string* creator, std::string* license)
{
	BPath path;
	BMessage settings;
	if (SharingSettingsPath(&path) != B_OK)
		return;
	BFile file(path.Path(), B_READ_ONLY);
	if (file.InitCheck() != B_OK || settings.Unflatten(&file) != B_OK)
		return;
	*creator = settings.GetString("creator", "");
	*license = settings.GetString("license", "");
}


void
SaveSharing(const std::string& creator, const std::string& license)
{
	BPath path;
	if (SharingSettingsPath(&path) != B_OK)
		return;
	BMessage settings('EXsh');
	settings.AddString("creator", creator.c_str());
	settings.AddString("license", license.c_str());
	BFile file(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() == B_OK)
		settings.Flatten(&file);
}


status_t
WriteExport(Dataset* dataset, const std::string& path, bool jsonLd, const std::string& creator, const std::string& license, Gaps* gaps, std::string* creditsPath)
{
	creditsPath->clear();
	dataset->creator = creator;
	dataset->license = license;
	dataset->rights = DatasetRights(creator, license);
	const std::vector<rdf::Quad> quads = ToQuads(*dataset);
	const std::string text = jsonLd ? rdf::WriteJsonLd(quads) : rdf::WriteNQuads(quads);
	BFile file(path.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	status_t status = file.InitCheck();
	if (status == B_OK && file.Write(text.data(), text.size()) != static_cast<ssize_t>(text.size()))
		status = B_IO_ERROR;
	if (status != B_OK)
		return status;
	BNodeInfo(&file).SetType(jsonLd ? "application/ld+json" : "application/n-quads");

	// the credits in words, beside the export: for the recipient, and for what is shown of the data
	const std::string credits = AttributionText(*dataset, gaps);
	const std::string name = path + ".attribution.md";
	BFile creditsFile(name.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (creditsFile.InitCheck() == B_OK && creditsFile.Write(credits.data(), credits.size()) == static_cast<ssize_t>(credits.size())) {
		BNodeInfo(&creditsFile).SetType("text/markdown");
		*creditsPath = name;
	}
	return B_OK;
}


status_t
ReadExport(const entry_ref& file, Dataset* dataset, ReadResult* result)
{
	std::string text;
	status_t status = ReadAll(file, &text);
	if (status != B_OK)
		return status;
	std::vector<rdf::Quad> quads;
	if (rdf::LooksLikeJson(text)) {
		// (JSON-LD: a document that is not JSON is no file of ours; what the reader leaves out is counted)
		const int left = rdf::ParseJsonLd(text, &quads, &result->firstError);
		if (left < 0)
			status = B_BAD_DATA;
		else
			result->skipped = static_cast<size_t>(left);
	} else
		result->skipped = rdf::ParseNQuads(text, &quads, &result->firstError);
	// (what another program wrote is taken for what it means, see SenImportMap.h)
	*dataset = FromAnyQuads(quads, &result->report);
	if (quads.empty())
		status = B_BAD_DATA;
	return status;
}

}	// namespace exchange
}	// namespace sen
