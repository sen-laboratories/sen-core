/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * Reads the graph of the objects like the graph window does (graph::Collect) and checks what is there: nodes and edges, that the files of the types of
 * the MIME database are named in words ("Music album", not "x-vnd.sen-labs.entity.music.album") and that the relations have a label. Does not need the
 * server. Haiku only. With an argument the whole graph is printed.
 */
#include <stdio.h>
#include <string.h>

#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <Path.h>
#include <String.h>

#include <sen/SenAccess.h>
#include <sen/SenId.h>
#include <sen/SenLookup.h>

#include "../../src/graph/GraphData.h"

static int failed = 0;

#define CHECK(condition, message) \
	do { \
		if (condition) \
			printf("ok   %s\n", message); \
		else { \
			printf("FAIL %s\n", message); \
			failed++; \
		} \
	} while (0)

/** the file of a type in the MIME database and an ordinary file are told apart by the SEN API (SenLookup.h) */
static void
CheckTypeFunctions()
{
	BPath settings;
	find_directory(B_USER_SETTINGS_DIRECTORY, &settings);

	BPath typeFile(settings.Path(), "mime_db/entity/x-vnd.sen-labs.entity.book");
	entry_ref ref;
	if (get_ref_for_path(typeFile.Path(), &ref) == B_OK) {
		CHECK(sen::lookup::TypeOfDatabaseEntry(ref) == "entity/x-vnd.sen-labs.entity.book", "the file of a type stands for the type");
		BNode node(&ref);
		CHECK(sen::lookup::TypeOf(node) == "entity/x-vnd.sen-labs.entity.book", "the type of the file is its META:TYPE");
	} else
		printf("     (no entity/x-vnd.sen-labs.entity.book in the MIME database: not checked)\n");

	BPath ontology(settings.Path(), "sen/ontologies/core");
	if (get_ref_for_path(ontology.Path(), &ref) == B_OK) {
		CHECK(sen::lookup::TypeOfDatabaseEntry(ref).empty(), "an ontology stands for no type (it has the type of ontologies)");
		BNode node(&ref);
		CHECK(sen::lookup::TypeOf(node) == "application/x-vnd.sen-labs.ontology", "the type of an ontology");
	}

	CHECK(sen::lookup::NameOfType("entity/x-vnd.sen-labs.entity.book") == "Book", "the name of a type is its short description");
	CHECK(sen::lookup::NameOfType("application/x-vnd.no.such.type") == "application/x-vnd.no.such.type", "a type without a description is its own name");
}

/** the access level of the files is read (dcterms:accessRights) and "Private objects" leaves private things, with their relations, out */
static void
CheckAccessLevels()
{
	BPath home;
	find_directory(B_USER_DIRECTORY, &home);
	BPath folder(home.Path(), "_access_test");
	create_directory(folder.Path(), 0755);
	BDirectory directory(folder.Path());

	const char* const names[] = {"open", "friend", "secret", "restricted", "no-such-level"};
	const char* const levels[] = {NULL, "public", "private", "RESTRICTED", "unknown"};
	char ids[5][sen::id::kLength];
	for (int i = 0; i < 5; i++)
		sen::id::New(ids[i]);
	for (int i = 0; i < 5; i++) {
		BFile file;
		directory.CreateFile(names[i], &file);
		BString id(ids[i]);
		file.WriteAttrString(sen::attr::kId, &id);
		// (the first one has a relation to each of the others)
		if (i == 0) {
			BString targets;
			for (int j = 1; j < 5; j++)
				targets << (j > 1 ? "," : "") << ids[j];
			file.WriteAttrString(sen::attr::kTo, &targets);
		}
		if (levels[i] != NULL)
			{
			BString level(levels[i]);
			file.WriteAttrString(sen::access::kAttribute, &level);
		}
	}

	sen::graph::Collected collected;
	sen::graph::Collect(&collected, 5000);
	const sen::graph::Graph& graph = collected.graph;
	auto levelOf = [&](int i) { const int at = graph.IndexOf(ids[i]); return at < 0 ? -1 : graph.Nodes()[at].access; };
	CHECK(levelOf(0) == 0, "a file without the attribute is public");
	CHECK(levelOf(1) == 0, "public is read");
	CHECK(levelOf(2) == 2, "private is read");
	CHECK(levelOf(3) == 1, "the term of the EU is read: RESTRICTED is restricted");
	CHECK(levelOf(4) == 2, "a value that is none of the three is private");

	const sen::graph::Graph open = graph.Filtered(true, true, true, false);
	CHECK(open.IndexOf(ids[2]) < 0 && open.IndexOf(ids[4]) < 0, "without private objects they are gone");
	CHECK(open.IndexOf(ids[0]) >= 0 && open.IndexOf(ids[1]) >= 0 && open.IndexOf(ids[3]) >= 0, "the others stay, restricted too");
	CHECK(graph.Filtered(true, true, true, true).IndexOf(ids[2]) >= 0, "with private objects they are there");
	int edgesAtOpen = 0, edgesAtSecret = 0;
	for (const sen::graph::Edge& edge : open.Edges()) {
		const std::string& to = open.Nodes()[edge.to].id;
		edgesAtOpen += to == ids[1] || to == ids[3];
		edgesAtSecret += to == ids[2] || to == ids[4];
	}
	CHECK(edgesAtOpen == 2 && edgesAtSecret == 0, "the relations of private objects are left out with them");

	for (int i = 0; i < 5; i++) {
		BEntry entry(&directory, names[i]);
		entry.Remove();
	}
	BEntry(folder.Path()).Remove();
}

int
main(int argc, char**)
{
	CheckTypeFunctions();
	CheckAccessLevels();
	sen::graph::Collected collected;
	status_t result = sen::graph::Collect(&collected, 5000);
	CHECK(result == B_OK, "the objects can be read");
	const sen::graph::Graph& graph = collected.graph;
	printf("     %d objects, %d nodes, %d relations\n", (int)collected.objects, (int)graph.Nodes().size(), (int)graph.Edges().size());
	CHECK(!graph.Nodes().empty(), "there are nodes");
	CHECK(!graph.Edges().empty(), "there are relations");

	// the ontologies (files of the ontology type) are marked, and only those; the filter leaves them and their relations out
	int ontologies = 0, wrongMark = 0, ontologyEdges = 0;
	for (const sen::graph::Node& node : graph.Nodes()) {
		const bool hasType = node.group == "application/x-vnd.sen-labs.ontology";
		if (node.ontology)
			ontologies++;
		if (node.ontology != hasType)
			wrongMark++;
	}
	for (const sen::graph::Edge& edge : graph.Edges()) {
		if (graph.Nodes()[edge.from].ontology || graph.Nodes()[edge.to].ontology)
			ontologyEdges++;
	}
	printf("     %d ontologies, %d relations at them\n", ontologies, ontologyEdges);
	CHECK(wrongMark == 0, "a node is an ontology exactly when its file has the type of the ontologies");
	const sen::graph::Graph without = graph.Filtered(true, true, false);
	CHECK(without.Nodes().size() == graph.Nodes().size() - ontologies, "without the ontologies only they are gone");
	CHECK(without.Edges().size() == graph.Edges().size() - ontologyEdges, "without the ontologies their relations are gone");
	bool left = false;
	for (const sen::graph::Node& node : without.Nodes())
		left = left || node.ontology;
	CHECK(!left, "no ontology is left");
	CHECK(graph.Filtered(true, true).Nodes().size() == graph.Nodes().size(), "with the ontologies (the default) all nodes are there");

	int typeNodes = 0, technical = 0;
	for (const sen::graph::Node& node : graph.Nodes()) {
		if (node.group.compare(0, 6, "type: ") != 0)
			continue;
		typeNodes++;
		if (node.label.compare(0, 6, "x-vnd.") == 0)
			technical++;
		if (argc > 1)
			printf("     type  %-28s %s\n", node.label.c_str(), node.group.c_str());
	}
	printf("     %d nodes stand for types, %d of them are named by their file names\n", typeNodes, technical);
	CHECK(typeNodes == 0 || technical == 0, "the types are named in words");

	int unlabelled = 0;
	for (const sen::graph::Edge& edge : graph.Edges()) {
		if (edge.label.empty())
			unlabelled++;
		if (argc > 1)
			printf("     edge  %s %s %s  [%s]  %s\n", graph.Nodes()[edge.from].label.c_str(), edge.reciprocal ? "<->" : "->", graph.Nodes()[edge.to].label.c_str(),
				edge.label.c_str(), edge.inverseLabel.c_str());
	}
	printf("     %d relations without a label\n", unlabelled);
	CHECK(unlabelled == 0, "all relations have a label");

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
