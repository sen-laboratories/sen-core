/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/** Tests of the model of SEN Flow (src/flow/FlowScene.h). Plain C++, no Haiku API. */

#include <stdio.h>

#include <algorithm>
#include <cmath>
#include <set>

#include "FlowScene.h"
#include "FlowScope.h"

static int sChecks = 0, sFailed = 0;

#define CHECK(cond) \
	do { \
		sChecks++; \
		if (!(cond)) { \
			sFailed++; \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		} \
	} while (0)

using namespace sen::flow;

static const char* kContext = "classification/x-vnd.sen-labs.entity.context";
static const char* kTopic = "classification/x-vnd.sen-labs.entity.topic";
static const char* kLabel = "classification/x-vnd.sen-labs.entity.label";

/** three contexts with 24 members each (topics and files), a few shared members as bridges, an ontology file and a node without relations */
static sen::graph::Graph
MakeGraph()
{
	sen::graph::Graph graph;
	for (int c = 0; c < 3; c++) {
		const std::string context = "ctx" + std::to_string(c);
		graph.AddNode(context, "Context " + std::to_string(c), kContext);
		for (int i = 0; i < 24; i++) {
			const std::string id = context + "-" + std::to_string(i);
			graph.AddNode(id, "Node " + id, i % 6 == 0 ? kTopic : (i % 6 == 1 ? kLabel : "text/markdown"));
			graph.AddEdge(context, id, "contains", "relation/contains", true);
			if (i > 0)
				graph.AddEdge(context + "-" + std::to_string(i - 1), id, "next", "relation/next");
		}
	}
	graph.AddEdge("ctx0-3", "ctx1-5", "see", "relation/see");		// a bridge
	graph.AddEdge("ctx1-7", "ctx2-2", "see", "relation/see");
	graph.AddNode("onto", "An ontology", "ontology", true);
	graph.AddEdge("onto", "ctx0", "defines", "relation/defines");
	graph.AddNode("alone", "No relations", "text/plain");
	return graph;
}

/** how many relations (those of a Context aside) never had both ends within @p together steps of the walk */
static int
Apart(const Snapshot& snapshot, const std::vector<int>& walk, size_t together)
{
	int apart = 0;
	for (int each = 0; each < snapshot.Count(); each++) {
		for (int neighbor : snapshot.Neighbors(each)) {
			if (neighbor < each || snapshot.At(each).layer == Layer::Context || snapshot.At(neighbor).layer == Layer::Context)
				continue;
			bool met = false;
			for (size_t i = 0; i < walk.size() && !met; i++) {
				for (size_t back = 1; back <= together && back <= i && !met; back++)
					met = (walk[i] == each && walk[i - back] == neighbor) || (walk[i] == neighbor && walk[i - back] == each);
			}
			apart += !met;
		}
	}
	return apart;
}


int
main()
{
	const sen::graph::Graph graph = MakeGraph();
	const Snapshot snapshot(graph);

	// the snapshot: no ontologies, nobody without a relation, layers from the types
	CHECK(snapshot.Count() == 3 * 25);
	CHECK(snapshot.IndexOf("onto") < 0 && snapshot.IndexOf("alone") < 0);
	CHECK(snapshot.Contexts().size() == 3);
	CHECK(snapshot.At(snapshot.IndexOf("ctx1")).layer == Layer::Context);
	CHECK(snapshot.At(snapshot.IndexOf("ctx1-0")).layer == Layer::Topic);
	CHECK(snapshot.At(snapshot.IndexOf("ctx1-1")).layer == Layer::Label);
	CHECK(snapshot.At(snapshot.IndexOf("ctx1-2")).layer == Layer::Node);
	CHECK(snapshot.At(snapshot.IndexOf("ctx0")).degree == 24);
	CHECK(LayerOfType("classification/x-vnd.sen-labs.entity.concept") == Layer::Concept);
	CHECK(LayerOfType("classification/x-vnd.sen-labs.entity.collection") == Layer::Tag);
	CHECK(LayerOfType("text/plain") == Layer::Node);
	// (a graph with almost no relations still gives a journey)
	sen::graph::Graph sparse;
	for (int i = 0; i < 5; i++)
		sparse.AddNode("n" + std::to_string(i), "n", "text/plain");
	CHECK(Snapshot(sparse).Count() == 5);

	// what is private is not in the flight, nor its relations; restricted things are
	{
		sen::graph::Graph marked = MakeGraph();
		const std::string hidden = "ctx1-2", kept = "ctx1-3";
		marked.Nodes()[marked.IndexOf(hidden)].access = 2;
		marked.Nodes()[marked.IndexOf(kept)].access = 1;
		const Snapshot open(marked);
		CHECK(open.IndexOf(hidden) < 0);
		CHECK(open.IndexOf(kept) >= 0);
		CHECK(open.Count() == snapshot.Count() - 1);
		CHECK(open.At(open.IndexOf("ctx1")).degree == snapshot.At(snapshot.IndexOf("ctx1")).degree - 1);
	}

	// the walk: the same for the same seed, neighbours first, chapters that begin with their Context
	Walker one(&snapshot, 7), same(&snapshot, 7), other(&snapshot, 8);
	std::vector<int> walk, again, different;
	for (int i = 0; i < 300; i++) {
		walk.push_back(one.Next());
		again.push_back(same.Next());
		different.push_back(other.Next());
	}
	CHECK(walk == again);
	CHECK(walk != different);
	CHECK(one.Chapters() >= 5);
	int linked = 0, steps = 0, repeats = 0, announced = 0;
	for (size_t i = 1; i < walk.size(); i++) {
		const auto& neighbors = snapshot.Neighbors(walk[i - 1]);
		steps++;
		linked += std::find(neighbors.begin(), neighbors.end(), walk[i]) != neighbors.end();
		for (size_t back = 1; back <= 12 && back <= i; back++)
			repeats += walk[i - back] == walk[i];
		announced += snapshot.At(walk[i]).layer == Layer::Context;
	}
	CHECK(linked * 10 >= steps * 7);	// mostly from one node to a neighbour of it
	CHECK(repeats == 0);				// nothing twice within a short time
	CHECK(announced >= 5);
	CHECK(snapshot.At(walk[0]).layer == Layer::Context);
	Walker empty(new Snapshot(), 1);
	CHECK(empty.Next() == -1);

	// a tour shows every node, then comes back only for the relations that were not on the screen yet, and is done
	for (uint32_t seed = 1; seed <= 20; seed++) {
		Walker tour(&snapshot, seed, true);
		CHECK(tour.TourSize() == snapshot.Count());
		std::vector<int> shown;
		for (int each = tour.Next(); each >= 0 && shown.size() < 5000; each = tour.Next())
			shown.push_back(each);
		CHECK(tour.Done() && tour.Next() == -1 && tour.Shown() == tour.TourSize() && tour.UnseenRelations() == 0);
		CHECK(tour.LeftByFirstPass() > 0);		// (else the second pass would not be tested)
		std::vector<int> times(snapshot.Count(), 0);
		for (int each : shown)
			times[each]++;
		CHECK(std::count(times.begin(), times.end(), 0) == 0);
		// (the second pass is no longer than it has to be: at the most a new start and one node for each relation that was left)
		CHECK(static_cast<int>(shown.size()) <= snapshot.Count() + 2 * std::max(0, tour.LeftByFirstPass()));
		// (checked from the walk itself: the two ends of every relation came within ten nodes of each other)
		CHECK(Apart(snapshot, shown, 10) == 0);
	}
	{
		// what is near no Context is not part of the tour; without Contexts the tour is all nodes
		sen::graph::Graph apart = MakeGraph();
		apart.AddNode("far1", "far1", "text/plain");
		apart.AddNode("far2", "far2", "text/plain");
		apart.AddEdge("far1", "far2", "x", "t");
		const Snapshot with(apart);
		Walker tour(&with, 7, true);
		int steps = 0;
		for (int each = tour.Next(); each >= 0 && steps < 1000; each = tour.Next(), steps++)
			CHECK(with.At(each).id.compare(0, 3, "far") != 0);
		CHECK(steps >= tour.TourSize() && tour.TourSize() == with.Count() - 2 && tour.Done());

		const Snapshot plain(sparse);
		Walker all(&plain, 7, true);
		steps = 0;
		while (all.Next() >= 0 && steps < 100)
			steps++;
		CHECK(steps == 5 && all.Done());

		// the flight of a tour comes to its end: nothing new comes, and the last node passes
		SceneParams params;
		params.tour = true;
		Scene flight(&snapshot, 5, params);
		int frames = 0;
		while (!flight.Finished() && frames < 100000) {
			flight.Step(0.05f);
			frames++;
		}
		CHECK(flight.Finished() && flight.Shown() == flight.TourSize() && frames > 100 && frames < 100000);

		// after the tour the walk goes on, so that the picture stays full until the last new node has passed
		{
			Walker walker(&plain, 7, true);
			while (walker.Next() >= 0) {
			}
			walker.GoOn();
			CHECK(walker.Next() >= 0 && walker.Done() && walker.Shown() == walker.TourSize());
		}
		// every relation of a tour is on the screen at some time: a line between two nodes that are clear and in the picture
		for (uint32_t seed = 1; seed <= 5; seed++) {
			Scene seen(&snapshot, seed, params);
			std::set<std::pair<int, int>> drawn;
			std::vector<Projected> nodes;
			std::vector<EdgeLine> lines;
			size_t fewest = 1000;
			int steps = 0;
			while (!seen.Finished() && steps < 100000) {
				seen.Step(0.05f);
				seen.Project(1280, 720, &nodes, &lines);
				for (const EdgeLine& line : lines) {
					const Projected &a = nodes[line.a], &b = nodes[line.b];
					const auto inPicture = [](const Projected& node) { return node.alpha > 0.5f && node.x > 0 && node.x < 1280 && node.y > 0 && node.y < 720; };
					if (inPicture(a) && inPicture(b))
						drawn.insert(std::make_pair(std::min(a.item, b.item), std::max(a.item, b.item)));
				}
				fewest = std::min(fewest, seen.Slots().size());
				steps++;
			}
			int relations = 0, missed = 0;
			for (int each = 0; each < snapshot.Count(); each++) {
				for (int neighbor : snapshot.Neighbors(each)) {
					if (neighbor < each || snapshot.At(each).layer == Layer::Context || snapshot.At(neighbor).layer == Layer::Context)
						continue;
					relations++;
					missed += drawn.count(std::make_pair(each, neighbor)) == 0;
				}
			}
			printf("tour %u: %d relations, %d never on the screen\n", seed, relations, missed);
			CHECK(seen.Finished() && relations > 0 && missed * 20 <= relations && fewest >= 15);
		}
		// a copy flies as the original does: that is how the length of a movie of a tour is counted ahead
		Scene original(&snapshot, 9, params);
		for (int i = 0; i < 20; i++)
			original.Step(0.05f);
		Scene ahead = original;
		int counted = 0, flown = 0;
		while (!ahead.Finished() && counted < 100000) {
			ahead.Step(0.05f);
			counted++;
		}
		while (!original.Finished() && flown < 100000) {
			original.Step(0.05f);
			flown++;
		}
		CHECK(counted == flown && flown < 100000 && ahead.Shown() == original.Shown());
		// (and there is still something to fly through when it ends)
		CHECK(original.Slots().size() >= 15);

		// a movie turns by itself: the tour still shows everything, and a copy flies the same way
		SceneParams turning = params;
		turning.turnEvery = 8;
		Scene turned(&snapshot, 9, turning);
		for (int i = 0; i < 40; i++)
			turned.Step(0.05f);
		CHECK(turned.TurnTarget() == 0);
		Scene copied = turned;
		int steps1 = 0, steps2 = 0;
		while (!copied.Finished() && steps1 < 100000) {
			copied.Step(0.05f);
			steps1++;
		}
		while (!turned.Finished() && steps2 < 100000) {
			turned.Step(0.05f);
			steps2++;
		}
		CHECK(steps1 == steps2 && steps2 < 100000 && turned.Shown() == turned.TourSize());
		CHECK(turned.TurnTarget() != 0 && turned.TurnTarget() == copied.TurnTarget());

		Scene endless(&snapshot, 5);
		for (int i = 0; i < 4000; i++)
			endless.Step(0.05f);
		CHECK(!endless.Finished() && !endless.Slots().empty());
	}

	// a movie of chosen contexts: what is associated with them and the classifications of that, nothing else
	{
		sen::graph::Graph whole;
		whole.AddNode("mine", "Mine", kContext);
		whole.AddNode("other", "Another", kContext);
		whole.AddNode("topic", "A topic", kTopic);
		whole.AddNode("foreign", "A topic of the other", kTopic);
		for (int i = 0; i < 600; i++) {	// (more than a chapter of a timed flight holds)
			const std::string id = "m" + std::to_string(i);
			whole.AddNode(id, id, "text/markdown");
			whole.AddEdge(id, "mine", "associated with", "relation/association", true);
		}
		whole.AddEdge("m0", "topic", "has topic", "relation/topic", true);
		whole.AddNode("theirs", "Theirs", "text/markdown");
		whole.AddEdge("theirs", "other", "associated with", "relation/association", true);
		whole.AddEdge("theirs", "foreign", "has topic", "relation/topic", true);
		whole.AddNode("loose", "Related, but in no context", "text/markdown");
		whole.AddEdge("m1", "loose", "see", "relation/see");

		const sen::graph::Graph part = ScopeToContexts(whole, {"mine"});
		for (const char* left : {"other", "theirs", "foreign", "loose"})
			CHECK(part.IndexOf(left) < 0);
		CHECK(part.IndexOf("mine") >= 0 && part.IndexOf("topic") >= 0 && part.Nodes().size() == 602);
		const Snapshot scoped(part);
		Walker tour(&scoped, 3, true);
		int steps = 0;
		while (tour.Next() >= 0 && steps < 2000)
			steps++;
		CHECK(steps == 602 && tour.Done());
		CHECK(ScopeToContexts(whole, {"mine", "other"}).Nodes().size() == 605);
		// a thing can be in several contexts: it is in the movie of each, without the Context objects that were not chosen
		whole.AddEdge("m2", "other", "associated with", "relation/association", true);
		const sen::graph::Graph another = ScopeToContexts(whole, {"other"});
		CHECK(another.IndexOf("m2") >= 0 && another.IndexOf("theirs") >= 0 && another.IndexOf("mine") < 0 && another.Nodes().size() == 4);
		CHECK(ScopeToContexts(whole, {"mine"}).Nodes().size() == 602);
		CHECK(ScopeToContexts(whole, {}).Nodes().empty());
	}

	// a chapter keeps to its Context: inside one, most nodes belong to the same context (their id says which)
	Walker chapters(&snapshot, 3);
	chapters.SetChapterLength(30);
	std::string context;
	int inside = 0, total = 0;
	for (int i = 0; i < 400; i++) {
		const std::string id = snapshot.At(chapters.Next()).id;
		if (id.size() == 4)
			context = id;	// "ctxN": a chapter begins
		else if (!context.empty()) {
			total++;
			inside += id.compare(0, 4, context) == 0;
		}
	}
	CHECK(total > 200 && inside * 10 >= total * 8);

	// the flight: 2 minutes at 30 frames, always a world to see, recycled, the events once each
	Scene scene(&snapshot, 11);
	CHECK(!scene.Slots().empty());
	std::vector<FocusEvent> events;
	std::set<int> shown;
	int counted = 0;
	float maxRoll = 0;
	bool bounded = true, ahead = true;
	for (int frame = 0; frame < 30 * 120; frame++) {
		scene.Step(1.0f / 30, &events);
		maxRoll = std::max(maxRoll, std::fabs(scene.Roll()));
		bounded = bounded && !scene.Slots().empty() && static_cast<int>(scene.Slots().size()) <= scene.Params().slots;
		for (const Slot& slot : scene.Slots())
			ahead = ahead && slot.z - scene.Travelled() >= scene.Params().nearClip - 1e-3f;
	}
	CHECK(bounded && ahead);
	CHECK(maxRoll > 0.02f && maxRoll <= 0.18f);	// it rolls, and not by more than about 10 degrees
	CHECK(scene.Travelled() > 50);
	counted = static_cast<int>(events.size());
	CHECK(counted > 40 && counted < 30 * 120 / 4);	// the focal band is entered now and then, not all the time
	bool panOk = true;
	for (const FocusEvent& event : events) {
		panOk = panOk && event.pan >= -1.0f && event.pan <= 1.0f && event.item >= 0 && event.degree == snapshot.At(event.item).degree;
		shown.insert(event.item);
	}
	CHECK(panOk);
	CHECK(shown.size() > 25);						// the journey goes through the graph
	CHECK(scene.GetWalker().Chapters() >= 2);		// ... and from one context to the next

	// the picture: far first, haze between 0 and 1, bigger when nearer, what is in the band is in focus
	std::vector<Projected> nodes;
	std::vector<EdgeLine> lines;
	scene.Project(1280, 800, &nodes, &lines);
	CHECK(nodes.size() > 10);
	bool sorted = true, alphas = true;
	float focused = 0;
	for (size_t i = 0; i < nodes.size(); i++) {
		alphas = alphas && nodes[i].alpha >= 0 && nodes[i].alpha <= 1 && nodes[i].focus >= 0 && nodes[i].focus <= 1;
		sorted = sorted && (i == 0 || nodes[i - 1].depth >= nodes[i].depth);
		focused = std::max(focused, nodes[i].focus);
	}
	CHECK(sorted && alphas);
	CHECK(!lines.empty());
	for (const EdgeLine& line : lines)
		CHECK(line.a >= 0 && line.b >= 0 && line.a < static_cast<int>(nodes.size()) && line.b < static_cast<int>(nodes.size()) && line.strength > 0 && line.strength <= 1);
	const Projected& far = nodes.front();
	const Projected& near = nodes.back();
	CHECK(far.depth > near.depth);
	CHECK(far.alpha <= 1 && near.depth > scene.Params().nearClip - 0.01f);
	CHECK(focused > 0);

	// paused: it stands still (after it was eased down), and goes on when asked
	scene.SetPaused(true);
	for (int frame = 0; frame < 30 * 10; frame++)
		scene.Step(1.0f / 30, nullptr);
	const float stopped = scene.Travelled();
	for (int frame = 0; frame < 30 * 5; frame++)
		scene.Step(1.0f / 30, nullptr);
	CHECK(std::fabs(scene.Travelled() - stopped) < 0.01f);
	scene.SetPaused(false);
	for (int frame = 0; frame < 30 * 5; frame++)
		scene.Step(1.0f / 30, nullptr);
	CHECK(scene.Travelled() > stopped + 1.0f);

	// the themes set the pace
	Scene classical(&snapshot, 5), cathedral(&snapshot, 5), modern(&snapshot, 5);
	cathedral.SetTheme(1);
	modern.SetTheme(2);
	for (int frame = 0; frame < 30 * 60; frame++) {
		classical.Step(1.0f / 30);
		cathedral.Step(1.0f / 30);
		modern.Step(1.0f / 30);
	}
	CHECK(cathedral.Travelled() < classical.Travelled() && classical.Travelled() < modern.Travelled());
	CHECK(std::string(ThemeAt(0).name) == "Classical" && std::string(ThemeAt(2).name) == "Modern" && std::string(ThemeAt(1 + kThemeCount).name) == "Cathedral");
	CHECK(std::string(ThemeAt(3).name) == "Asian (Zen)" && std::string(ThemeAt(4).name) == "Deep Space" && kThemeCount == 7);
	CHECK(std::string(ThemeAt(5).name) == "Warm Groove" && ThemeAt(5).speed > ThemeAt(2).speed);		// (the upbeat one drives forward fastest)
	// Afterglow: a majestic glide a little slower than the classical one, with a slow, cinematic roll; the indigo horizon is a little brighter than the Cathedral's
	CHECK(std::string(ThemeAt(6).name) == "Afterglow" && ThemeAt(6).speed < ThemeAt(0).speed && ThemeAt(6).speed > ThemeAt(3).speed && ThemeAt(6).sway < ThemeAt(0).sway);
	// the new themes keep to the pace of the specification (0.85 and 0.8) and have the widest sway in Deep Space
	// the roll, the sway and the turn go at the pace of the music: a stroke every two seconds is 1, the pad of Afterglow every four is the slowest, the groove the fastest
	CHECK(ThemeAt(0).pace == 1.0f && ThemeAt(6).pace < ThemeAt(1).pace && ThemeAt(6).pace < ThemeAt(3).pace && ThemeAt(5).pace > ThemeAt(2).pace);
	for (int t = 0; t < kThemeCount; t++)
		CHECK(ThemeAt(t).pace >= 0.5f && ThemeAt(t).pace <= 1.3f);
	CHECK(ThemeAt(3).speed < 1.0f && ThemeAt(4).speed < ThemeAt(3).speed && ThemeAt(4).sway > ThemeAt(2).sway);
	// the look between two themes: the ends are the themes, the middle is between
	{
		const Theme middle = BlendThemes(ThemeAt(0), ThemeAt(4), 0.5f);
		const Theme start = BlendThemes(ThemeAt(0), ThemeAt(4), 0.0f), end = BlendThemes(ThemeAt(0), ThemeAt(4), 1.0f);
		CHECK(start.backdropTop.g == ThemeAt(0).backdropTop.g && end.backdropTop.g == ThemeAt(4).backdropTop.g && std::string(end.name) == "Deep Space");
		CHECK(middle.backdropTop.g <= ThemeAt(0).backdropTop.g && middle.backdropTop.g >= ThemeAt(4).backdropTop.g);
		CHECK(middle.speed > ThemeAt(4).speed && middle.speed < ThemeAt(0).speed);
		CHECK(BlendThemes(ThemeAt(0), ThemeAt(4), 7.0f).accent.r == ThemeAt(4).accent.r);	// (clamped)
	}

	// nothing to show: nothing happens
	const Snapshot nothing;
	Scene blank(&nothing, 1);
	blank.Step(0.5f);
	blank.Project(100, 100, &nodes, &lines);
	CHECK(blank.Slots().empty() && nodes.empty());

	// a soft turn (key R): the roll comes to rest at the turn, never jumps, the walk goes to another chapter, and the nodes made after it stand in the turned picture
	{
		Scene scene(&snapshot, 11);
		for (int i = 0; i < 300; i++)
			scene.Step(1.0f / 30);
		const int chapter = scene.GetWalker().Chapter();
		const float before = scene.Roll();
		scene.Turn();
		const float target = scene.TurnTarget();
		CHECK(std::fabs(target) >= 0.89f && std::fabs(target) <= 1.41f);
		float previous = scene.Roll(), biggestStep = 0, mostSpeed = 0;
		for (int i = 0; i < 30 * 40; i++) {
			scene.Step(1.0f / 30);
			biggestStep = std::max(biggestStep, std::fabs(scene.Roll() - previous));
			previous = scene.Roll();
			mostSpeed = std::max(mostSpeed, std::fabs(scene.TurnAngle() - target));
		}
		CHECK(std::fabs(scene.TurnAngle() - target) < 0.01f);			// (at rest after 40 s)
		CHECK(biggestStep < 0.02f);									// (a frame turns by a degree at the most: soft)
		CHECK(std::fabs(scene.Roll() - before) > 0.5f || std::fabs(before) > 0.5f);
		CHECK(scene.GetWalker().Chapters() >= 2 && scene.GetWalker().Chapter() != chapter);
		// (and never past the target: no swing)
		Scene second(&snapshot, 12);
		second.Turn();
		const float aim = second.TurnTarget();
		bool over = false;
		for (int i = 0; i < 30 * 40; i++) {
			second.Step(1.0f / 30);
			over = over || (aim > 0 ? second.TurnAngle() > aim + 0.01f : second.TurnAngle() < aim - 0.01f);
		}
		CHECK(!over);
		// a steered walk prefers the denser Context: a graph where one Context has three times as much around it
		sen::graph::Graph lopsided;
		for (int c = 0; c < 3; c++) {
			const std::string context = "c" + std::to_string(c);
			lopsided.AddNode(context, context, kContext);
			const int members = c == 2 ? 60 : 8;
			for (int i = 0; i < members; i++) {
				const std::string id = context + "-" + std::to_string(i);
				lopsided.AddNode(id, id, "text/markdown");
				lopsided.AddEdge(context, id, "contains", "relation/contains", true);
			}
		}
		const Snapshot dense(lopsided);
		int toDense = 0, total = 0;
		for (uint32_t seed = 1; seed <= 40; seed++) {
			Walker walker(&dense, seed);
			walker.SetChapterLength(12);
			for (int i = 0; i < 4; i++)
				walker.Next();
			const int old = walker.Chapter();
			walker.Steer();
			walker.Next();
			if (old == dense.IndexOf("c2"))
				continue;
			total++;
			if (walker.Chapter() == dense.IndexOf("c2"))
				toDense++;
		}
		CHECK(total > 10 && toDense * 10 > total * 6);			// (the dense one most of the time: unsteered it would be one in two)
	}

	printf("%d checks, %d failed\n", sChecks, sFailed);
	return sFailed == 0 ? 0 : 1;
}
