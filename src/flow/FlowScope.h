/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file FlowScope.h
 * @brief The part of the graph that a movie of chosen contexts shows (plain C++, no Haiku API).
 *
 * What is in a context is what has an association with its Context object (a meta relation to it, which the graph knows like any other). Where a file is kept says
 * nothing about it. The classifications of these things (their topics, labels and so on) come along.
 */

#include <sen/SenGraph.h>

#include <set>
#include <string>
#include <vector>

namespace sen {
namespace flow {

/** The part of @p graph that the chosen contexts are made of. @param contexts the ids of their Context objects */
inline graph::Graph
ScopeToContexts(const graph::Graph& graph, const std::set<std::string>& contexts)
{
	const std::vector<graph::Node>& nodes = graph.Nodes();
	const auto isClassification = [&nodes](int node) { return nodes[node].group.compare(0, 15, "classification/") == 0; };
	const auto isContext = [&nodes, &isClassification](int node) { return isClassification(node) && nodes[node].group.find(".entity.context") != std::string::npos; };

	std::vector<char> member(nodes.size(), 0), kept(nodes.size(), 0);
	for (const graph::Edge& edge : graph.Edges()) {
		if (!edge.meta)
			continue;
		if (contexts.count(nodes[edge.to].id) != 0 && !isContext(edge.from))
			member[edge.from] = 1;
		if (contexts.count(nodes[edge.from].id) != 0 && !isContext(edge.to))
			member[edge.to] = 1;
	}
	for (const graph::Edge& edge : graph.Edges()) {
		if (!edge.meta)
			continue;
		if (member[edge.from] && isClassification(edge.to) && !isContext(edge.to))
			kept[edge.to] = 1;
		if (member[edge.to] && isClassification(edge.from) && !isContext(edge.from))
			kept[edge.from] = 1;
	}

	std::vector<int> take, edges;
	for (size_t i = 0; i < nodes.size(); i++) {
		kept[i] = !nodes[i].ontology && (kept[i] || member[i] || contexts.count(nodes[i].id) != 0);
		if (kept[i])
			take.push_back(static_cast<int>(i));
	}
	for (size_t i = 0; i < graph.Edges().size(); i++) {
		if (kept[graph.Edges()[i].from] && kept[graph.Edges()[i].to])
			edges.push_back(static_cast<int>(i));
	}
	return graph.Subgraph(take, edges);
}

}	// namespace flow
}	// namespace sen
