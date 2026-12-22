/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Entry.h>
#include <SupportDefs.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include <sen/SenAccess.h>
#include <sen/SenAttribution.h>
#include <sen/SenExchange.h>
#include <sen/SenImportMap.h>

class RelationHandler;
class SenConfigHandler;

namespace sen {
namespace exchange {

/**
 * Export and import of the objects of SEN as RDF (see sento's SenExchange.h for how they are written as statements, and SenRdf.h for N-Quads). The server reads what the
 * contexts hold from the disk (Collect) and writes what a file brings into a context (Apply); the Deskbar menu has the two windows.
 *
 * Only the entities of the Library of a context and its classifications are in an export, and only the relations between them: a relation to what is outside is left out
 * (it would point to nothing in the file that is read elsewhere). The bytes of the files (a PDF, a video) are part of an export only when the user wants them: they are
 * copied into a folder beside the file (ContentFolderOf()), each named by its SHA-256, and the entity says where its bytes are (`sen:content` `urn:sha256:<hex>`). Without
 * them an export holds the entities of the files with their attributes.
 *
 * What goes into an export depends on the access level of a thing (`dcterms:accessRights`, see sento's SenAccess.h): the caller says which levels it wants (public things only,
 * unless the user chose more). An entity of another level is left out with its relations, and so is a relation of another level.
 */

/** The folder beside an export file that holds the bytes of the files (`demo.sen.nq` -> `demo.sen.nq.files`). */
std::string ContentFolderOf(const std::string& exportFile);

/** `urn:sha256:<hex>` for the hex digits of the digest. */
std::string ContentIri(const std::string& hex);

/** The hex digits of a `urn:sha256:` IRI; empty for any other. */
std::string HexOfContentIri(const std::string& iri);

/** How many entities of the dataset bring the bytes of a file. */
size_t CountContent(const Dataset& dataset);

/** called with what is being done; false cancels */
typedef std::function<bool(const std::string& what)> Progress;

/** What was read. */
struct Collected {
	Dataset								dataset;
	int32								contexts = 0;
	int32								relationsOutside = 0;	///< relations to something that is not in the export (that a thing belongs to a context is not counted: contexts are never exported)
	int32								withheld[3] = {0, 0, 0};	///< entities that were left out for their access level (public, restricted, private: the first stays 0)
	int32								relationsWithheld = 0;	///< relations that were left out for their access level or because an end of them was
	int32								pendingItems = 0;		///< items of lazy relations that are no files yet (they are worked out again where the file is read)
	int32								messageAttributes = 0;	///< attributes that are messages and left out (the state of programs; the annotations are exported)
	int32								contentFiles = 0;		///< files whose bytes were copied into the content folder (one per file, not per different content)
	int64								contentBytes = 0;		///< their size together
	int32								contentFailed = 0;		///< files whose bytes could not be copied (their entities are in the export without them)
};

/**
 * Reads the entities and relations of the contexts that are named (the names of contexts of the settings, see sen::contexts::List()): what is associated with each
 * of them, wherever it is kept, and the classifications of that. The default context is everything that SEN knows.
 * @param contentFolder where the bytes of the files are copied to (made if it is missing); empty: the bytes are not part of the export
 * @param levels the access levels that go into the export (sen::access::kOnlyPublic, sen::access::kAllLevels, ...)
 * @return B_OK, B_CANCELED, or the error that stopped it
 */
status_t Collect(RelationHandler* relations, SenConfigHandler* config, const std::vector<std::string>& contexts, const std::string& contentFolder,
	access::Levels levels, Collected* collected, const Progress& progress);

/**
 * Reads the objects of these files and the relations between them, as Collect() reads those of contexts. The caller names what it wants, so nothing is left out for its place;
 * `levels` still applies.
 */
status_t CollectFiles(RelationHandler* relations, const std::vector<entry_ref>& files, access::Levels levels, Collected* collected, const Progress& progress);

/** Who shares an export and under which licence (the IRI): what the user chose last in the Export window. Untouched if nothing was chosen. */
void LoadSharing(std::string* creator, std::string* license);
void SaveSharing(const std::string& creator, const std::string& license);

/**
 * Writes a collected dataset as an export: the file (N-Quads, or JSON-LD) with who shares it and under which licence, and the credits in words beside it
 * (`<file>.attribution.md`, see sento's SenAttribution.h).
 * @param gaps what has no recorded licence
 * @param creditsPath where the credits are, empty if they could not be written
 * @return the error of the export file
 */
status_t WriteExport(Dataset* dataset, const std::string& path, bool jsonLd, const std::string& creator, const std::string& license, Gaps* gaps, std::string* creditsPath);

/** What was noticed while an export was read. */
struct ReadResult {
	std::string		firstError;		///< of the first statement that was left out
	size_t			skipped = 0;	///< statements that were left out
	ImportReport	report;			///< what another program wrote and was taken for what it means
};

/** Reads an export (N-Quads or JSON-LD, of SEN or of another program). B_BAD_DATA if it holds no statements. */
status_t ReadExport(const entry_ref& file, Dataset* dataset, ReadResult* result);

/** What an import did. */
struct Applied {
	int32					created = 0;		///< entities that are new files
	int32					merged = 0;			///< entities that were here already (same SEN:ID): what they lacked was added, nothing was changed
	int32					skipped = 0;		///< entities that are no entities of SEN but files (a PDF): their metadata is not made into files
	int32					relations = 0;		///< relations that are stored
	int32					relationsKnown = 0;	///< relations that were there already
	int32					associated = 0;		///< files that the import associated with the context
	int32					relationsLeft = 0;	///< relations of a file that was not imported
	int32					contentRestored = 0;	///< files that were made with their bytes (a PDF; an entity that had content)
	int32					contentMissing = 0;		///< files whose bytes the export names but the content folder does not have
	std::vector<std::string>	notes;
};

/**
 * Makes the entities of the dataset in the Library of a context (classifications in its classifications) and stores the relations. A file whose bytes the export brings (the content
 * folder has them) is made with them: a document that is no entity type of SEN goes to the Library itself. What is here already (the same SEN:ID) is never changed, its bytes either.
 * @param context the name of the context; it is made if there is none
 * @param contentFolder the folder with the bytes of the files; empty: the bytes are not restored (a file that is no entity type is skipped)
 * @return B_OK, B_CANCELED, or the error that stopped it
 */
status_t Apply(RelationHandler* relations, SenConfigHandler* config, const Dataset& dataset, const std::string& context, const std::string& contentFolder, Applied* applied,
	const Progress& progress);

/** Describes where the data comes from and what it needs (when and by what it was made, the ontologies and types it uses): fills the dataset for ToQuads(). */
void DescribeDataset(Dataset* dataset);

/** An ontology that a file names, and what the user has of it. */
struct OntologyNeed {
	enum State { kFine, kMissing, kOlder };
	std::string	name;		///< `people`
	std::string	package;	///< `sen_ontology_people`
	std::string	wanted;		///< the version the file was made with
	std::string	installed;	///< the version that is here (empty if none)
	State		state = kFine;
};

/** The ontologies that the dataset names, with whether they are installed. */
std::vector<OntologyNeed> CheckOntologies(const Dataset& dataset);

/** Opens Terminal with `pkgman install` for the packages: pkgman shows what it would do and asks; nothing is installed without the answer of the user. */
status_t InstallPackages(const std::vector<std::string>& packages);

/** A name for a context from the name of a file (`my papers.sen.nq` -> `my papers`) or from the data, never one that exists. */
std::string SuggestContextName(const std::string& fileName, const Dataset* dataset);

}	// namespace exchange
}	// namespace sen
