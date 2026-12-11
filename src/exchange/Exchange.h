/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <SupportDefs.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include <sen/SenExchange.h>

class RelationHandler;
class SenConfigHandler;

namespace sen {
namespace exchange {

/**
 * Export and import of the objects of SEN as RDF (see sento's SenExchange.h for how they are written as statements, and SenRdf.h for N-Quads). The server reads what the
 * contexts hold from the disk (Collect) and writes what a file brings into a context (Apply); the Deskbar menu has the two windows.
 *
 * Only the entities of the Library of a context and its classifications are in an export, and only the relations between them: a relation to what is outside is left out
 * (it would point to nothing in the file that is read elsewhere). The files themselves (a PDF, a video) are not part of it yet: their entities are, with their attributes.
 */

/** called with what is being done; false cancels */
typedef std::function<bool(const std::string& what)> Progress;

/** What was read. */
struct Collected {
	Dataset								dataset;
	int32								contexts = 0;
	int32								relationsOutside = 0;	///< relations to something that is not in the export
	int32								pendingItems = 0;		///< items of lazy relations that are no files yet (they are worked out again where the file is read)
	int32								messageAttributes = 0;	///< attributes that are messages and left out (the state of programs; the annotations are exported)
};

/**
 * Reads the entities and relations of the contexts that are named (the names of contexts of the settings, see sen::contexts::List()).
 * @return B_OK, B_CANCELED, or the error that stopped it
 */
status_t Collect(RelationHandler* relations, SenConfigHandler* config, const std::vector<std::string>& contexts, Collected* collected, const Progress& progress);

/** What an import did. */
struct Applied {
	int32					created = 0;		///< entities that are new files
	int32					merged = 0;			///< entities that were here already (same SEN:ID): what they lacked was added, nothing was changed
	int32					skipped = 0;		///< entities that are no entities of SEN but files (a PDF): their metadata is not made into files
	int32					relations = 0;		///< relations that are stored
	int32					relationsKnown = 0;	///< relations that were there already
	int32					relationsLeft = 0;	///< relations of a file that was not imported
	std::vector<std::string>	notes;
};

/**
 * Makes the entities of the dataset in the Library of a context (classifications in its classifications) and stores the relations.
 * @param context the name of the context; it is made if there is none
 * @return B_OK, B_CANCELED, or the error that stopped it
 */
status_t Apply(RelationHandler* relations, SenConfigHandler* config, const Dataset& dataset, const std::string& context, Applied* applied, const Progress& progress);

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

/** A name for a context from the name of a file (`my papers.nq` -> `my papers`) or from the data, never one that exists. */
std::string SuggestContextName(const std::string& fileName, const Dataset* dataset);

}	// namespace exchange
}	// namespace sen
