/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/** Draws frames of SEN Flow from a made-up graph into PPM files (no text), to look at the look on any machine: `flow-preview <folder> [seconds...]`. */

#include <stdio.h>
#include <stdlib.h>

#include <string>
#include <vector>

#include "FlowRaster.h"
#include "FlowScene.h"

using namespace sen::flow;

static const char* kContext = "classification/x-vnd.sen-labs.entity.context";
static const char* kTopic = "classification/x-vnd.sen-labs.entity.topic";
static const char* kLabel = "classification/x-vnd.sen-labs.entity.label";
static const char* kConcept = "classification/x-vnd.sen-labs.entity.concept";

static sen::graph::Graph
MakeGraph()
{
	sen::graph::Graph graph;
	const char* kinds[] = {"text/markdown", kTopic, kLabel, "application/pdf", kConcept, "text/plain", "image/png"};
	for (int c = 0; c < 4; c++) {
		const std::string context = "ctx" + std::to_string(c);
		graph.AddNode(context, "Context " + std::to_string(c), kContext);
		for (int i = 0; i < 40; i++) {
			const std::string id = context + "-" + std::to_string(i);
			graph.AddNode(id, "Node " + id, kinds[i % 7]);
			graph.AddEdge(context, id, "contains", "relation/contains", true);
			if (i > 0)
				graph.AddEdge(context + "-" + std::to_string(i - 1), id, "next", "relation/next");
			if (i > 3 && i % 3 == 0)
				graph.AddEdge(context + "-" + std::to_string(i - 3), id, "see", "relation/see");
		}
	}
	graph.AddEdge("ctx0-3", "ctx1-5", "see", "relation/see");
	return graph;
}

int
main(int argc, char** argv)
{
	if (argc < 2)
		return 1;
	const sen::graph::Graph graph = MakeGraph();
	const Snapshot snapshot(graph);
	const int theme = getenv("THEME") != nullptr ? atoi(getenv("THEME")) : 0;
	Scene scene(&snapshot, 4);
	scene.SetTheme(theme);

	// a picture for some of the nodes: a gradient square
	std::vector<uint8_t> picture(96 * 96 * 4);
	for (int y = 0; y < 96; y++) {
		for (int x = 0; x < 96; x++) {
			uint8_t* p = &picture[(y * 96 + x) * 4];
			p[0] = static_cast<uint8_t>(60 + x);
			p[1] = static_cast<uint8_t>(90 + y);
			p[2] = static_cast<uint8_t>(200 - x);
			p[3] = 255;
		}
	}

	const int width = 1280, height = 800;
	std::vector<uint8_t> bits(static_cast<size_t>(width) * height * 4);
	Canvas canvas;
	canvas.bits = bits.data();
	canvas.width = width;
	canvas.height = height;
	canvas.stride = width * 4;

	std::vector<float> times;
	for (int i = 2; i < argc; i++)
		times.push_back(static_cast<float>(atof(argv[i])));
	if (times.empty())
		times = {20, 40, 60};
	float now = 0;
	for (float until : times) {
		while (now < until) {
			scene.Step(1.0f / 30);
			now += 1.0f / 30;
		}
		std::vector<Projected> nodes;
		std::vector<EdgeLine> lines;
		scene.Project(width, height, &nodes, &lines);
		const Theme& look = ThemeAt(theme);
		DrawBackdrop(canvas, look);
		for (const EdgeLine& line : lines) {
			const bool lit = std::max(nodes[line.a].focus, nodes[line.b].focus) > 0.2f;
			DrawLine(canvas, nodes[line.a].x, nodes[line.a].y, nodes[line.b].x, nodes[line.b].y, lit ? look.accent : look.accentSoft, line.strength * 0.8f);
		}
		for (const Projected& node : nodes) {
			Picture shown;
			shown.pixels = picture.data();
			shown.size = 96;
			DrawNode(canvas, node, snapshot.At(node.item).layer, look, node.item % 5 == 0 ? &shown : nullptr);
		}
		char name[512];
		snprintf(name, sizeof(name), "%s/flow-%03d.ppm", argv[1], static_cast<int>(until));
		FILE* file = fopen(name, "wb");
		if (file == nullptr)
			return 2;
		fprintf(file, "P6\n%d %d\n255\n", width, height);
		for (int i = 0; i < width * height; i++)
			fwrite((const uint8_t[3]){bits[i * 4 + 2], bits[i * 4 + 1], bits[i * 4]}, 1, 3, file);
		fclose(file);
	}
	return 0;
}
