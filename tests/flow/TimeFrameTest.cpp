/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/** Tests of the time frames of a review (src/graph/TimeFrame.h). Plain C++, no Haiku API. */

#include <stdio.h>

#include "../../src/graph/TimeFrame.h"

static int sChecks = 0, sFailed = 0;

#define CHECK(cond) \
	do { \
		sChecks++; \
		if (!(cond)) { \
			sFailed++; \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		} \
	} while (0)

using namespace sen::graph;

int
main()
{
	const time_t now = 1800000000;
	CHECK(SinceOf(0, now) == now - 7 * 86400);
	CHECK(SinceOf(1, now) == now - 30 * 86400);
	CHECK(SinceOf(2, now) == now - 91 * 86400);
	CHECK(SinceOf(3, now) == now - 182 * 86400);
	CHECK(SinceOf(4, now) == now - 365 * 86400);
	CHECK(SinceOf(kTimeFrameEverything, now) == 0);
	CHECK(SinceOf(-1, now) == 0 && SinceOf(99, now) == 0);

	// a context (old) with two documents, one changed lately; a person (old) related to the changed one; an old lonely note and a changed lonely note
	Graph graph;
	graph.AddNode("ctx", "Context", "context");
	graph.AddNode("old", "Old document", "document");
	graph.AddNode("new", "New document", "document");
	graph.AddNode("person", "Person", "person");
	graph.AddNode("note", "Old note", "note");
	graph.AddNode("fresh", "Fresh note", "note");
	graph.AddEdge("ctx", "old", "contains", "contains");
	graph.AddEdge("ctx", "new", "contains", "contains");
	graph.AddEdge("new", "person", "by", "by");
	std::map<std::string, time_t> modified;
	modified["ctx"] = now - 400 * 86400;
	modified["old"] = now - 200 * 86400;
	modified["new"] = now - 3 * 86400;
	modified["person"] = now - 500 * 86400;
	modified["note"] = now - 300 * 86400;
	modified["fresh"] = now - 1 * 86400;

	CHECK(InTimeFrame(graph, modified, 0).Nodes().size() == 6);
	const Graph week = InTimeFrame(graph, modified, SinceOf(0, now));
	// (the changed ones and what they are related to: not the old document, not the old note)
	CHECK(week.Nodes().size() == 4);
	CHECK(week.IndexOf("new") >= 0 && week.IndexOf("ctx") >= 0 && week.IndexOf("person") >= 0 && week.IndexOf("fresh") >= 0);
	CHECK(week.IndexOf("old") < 0 && week.IndexOf("note") < 0);
	CHECK(week.Edges().size() == 2);
	const Graph year = InTimeFrame(graph, modified, SinceOf(4, now));
	CHECK(year.IndexOf("old") >= 0 && year.IndexOf("note") >= 0 && year.Nodes().size() == 6 && year.Edges().size() == 3);
	CHECK(InTimeFrame(graph, modified, now + 1).Nodes().empty());

	printf("%d checks, %d failed\n", sChecks, sFailed);
	return sFailed == 0 ? 0 : 1;
}
