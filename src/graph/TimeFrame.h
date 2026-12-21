/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <time.h>

#include <map>
#include <string>
#include <vector>

#include <sen/SenGraph.h>

namespace sen {
namespace graph {

/** The time frames of a review (the graph, the films of SEN Flow): what changed lately, from the last week to everything. */
struct TimeFrame {
	const char*	label;
	int			days;		///< 0: no limit
};

inline constexpr TimeFrame kTimeFrames[] = {
	{"Last week", 7}, {"Last month", 30}, {"Last quarter", 91}, {"Last 6 months", 182}, {"Last year", 365}, {"Everything", 0}};
inline constexpr int kTimeFrameCount = 6;
inline constexpr int kTimeFrameEverything = kTimeFrameCount - 1;

/** The time from which things count (seconds since 1970), 0 for no limit */
inline time_t
SinceOf(int frame, time_t now)
{
	if (frame < 0 || frame >= kTimeFrameCount || kTimeFrames[frame].days <= 0)
		return 0;
	return now - static_cast<time_t>(kTimeFrames[frame].days) * 86400;
}

/**
 * The part of a graph that changed since @p since (the files that were modified then, by their id in @p modified) with the nodes that they are related to (what a
 * change belongs to: its contexts, the people), and the relations of the changed ones. The positions are not taken over: Layout() it. @p since 0 gives the graph as it is.
 */
inline Graph
InTimeFrame(const Graph& graph, const std::map<std::string, time_t>& modified, time_t since)
{
	if (since <= 0)
		return graph;
	const std::vector<Node>& nodes = graph.Nodes();
	std::vector<bool> recent(nodes.size(), false), taken(nodes.size(), false);
	for (size_t i = 0; i < nodes.size(); i++) {
		const auto found = modified.find(nodes[i].id);
		recent[i] = found != modified.end() && found->second >= since;
		taken[i] = recent[i];
	}
	std::vector<int> takenNodes, takenEdges;
	const std::vector<Edge>& edges = graph.Edges();
	for (size_t i = 0; i < edges.size(); i++) {
		if (!recent[edges[i].from] && !recent[edges[i].to])
			continue;
		takenEdges.push_back(static_cast<int>(i));
		taken[edges[i].from] = taken[edges[i].to] = true;
	}
	// (a changed object that has no relation is in the part as well, alone)
	for (size_t i = 0; i < nodes.size(); i++) {
		if (recent[i])
			takenNodes.push_back(static_cast<int>(i));
	}
	return graph.Subgraph(takenNodes, takenEdges);
}

}	// namespace graph
}	// namespace sen
