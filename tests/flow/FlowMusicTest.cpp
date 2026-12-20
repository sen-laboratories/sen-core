/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/** Tests of the music of SEN Flow (src/flow/FlowMusic.h). Plain C++, no Haiku API. */

#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "FlowMusic.h"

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
static const char* kConcept = "classification/x-vnd.sen-labs.entity.concept";
static const char* kLabel = "classification/x-vnd.sen-labs.entity.label";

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

static bool
InScale(int note, int root, const SoundTheme& theme)
{
	const int step = (((note - root) % 12) + 12) % 12;
	for (int i = 0; i < theme.scaleSize; i++) {
		if (theme.scale[i] == step)
			return true;
	}
	return false;
}

int
main()
{
	const sen::graph::Graph graph = MakeGraph();
	const Snapshot snapshot(graph);

	// the themes: six voices each, no brass (General MIDI 56 to 63), distinct programs inside a theme, registers that do not turn around
	for (int t = 0; t < kThemeCount; t++) {
		const SoundTheme& theme = SoundThemeAt(t);
		std::set<int> programs;
		for (int v = 0; v < 6; v++) {
			const VoiceSound& voice = theme.voices[v];
			CHECK(voice.program >= 0 && voice.program <= 127);
			CHECK(voice.program < 56 || voice.program > 63);
			CHECK(voice.low < voice.high && voice.low >= 24 && voice.high <= 108);
			CHECK(voice.velocity > 0 && voice.velocity <= 100);
			CHECK(voice.duration > 0 && voice.cooldown >= 0);
			programs.insert(voice.program);
		}
		CHECK(programs.size() == 6);
		// the bass is the lowest voice and the harp or the pluck the highest
		CHECK(theme.voices[0].high <= theme.voices[1].high);
		CHECK(theme.voices[4].low >= theme.voices[2].low);
		CHECK(theme.reverb >= kReverbNone && theme.reverb <= kReverbDungeon);
	}
	CHECK(SoundThemeAt(0).voices[5].program == 0);		// Classical: the piano
	CHECK(SoundThemeAt(1).reverb == kReverbCavern);
	CHECK(SoundThemeAt(6).reverb == SoundThemeAt(1).reverb);	// (the index wraps)
	// the two themes of the second kind: pentatonic Asian with the Taiko stroke, Deep Space with a pad that goes with the bed and the deepest reverb
	CHECK(std::string(SoundThemeAt(3).name) == "Asian (Zen)" && SoundThemeAt(3).scaleSize == 5 && SoundThemeAt(3).bed2.program == 116);
	CHECK(SoundThemeAt(3).bed2.mode == Accompaniment::kOnEntering && SoundThemeAt(4).bed2.mode == Accompaniment::kWithBed);
	CHECK(SoundThemeAt(4).reverb == kReverbDungeon && SoundThemeAt(3).reverb == kReverbBallroom);
	CHECK(SoundThemeAt(0).bed2.mode == Accompaniment::kNone && SoundThemeAt(1).bed2.mode == Accompaniment::kNone && SoundThemeAt(2).bed2.mode == Accompaniment::kNone);
	for (int t = 0; t < kThemeCount; t++) {
		const Accompaniment& other = SoundThemeAt(t).bed2;
		if (other.mode != Accompaniment::kNone) {
			CHECK(other.program >= 0 && other.program <= 127 && (other.program < 56 || other.program > 63));
			CHECK(other.low < other.high && other.high - other.low >= 11 && other.velocity > 0 && other.velocity <= 100);
		}
	}
	// (the plucked strings and percussion of the Asian theme are soft, 70 at the most)
	for (int v = 0; v < 6; v++)
		CHECK(SoundThemeAt(3).voices[v].velocity <= 70);
	// Deep Space: the piano is hushed
	CHECK(SoundThemeAt(4).voices[5].program == 0 && SoundThemeAt(4).voices[5].velocity <= 55);

	// the scale and the hash
	const SoundTheme& lydian = SoundThemeAt(0);
	const std::vector<int> c = ScaleNotes(0, lydian.scale, lydian.scaleSize, 60, 72);
	CHECK((c == std::vector<int>{60, 62, 64, 66, 67, 69, 71, 72}));
	CHECK(HashOf("a") != HashOf("b") && HashOf("same") == HashOf("same"));

	// a context sets the key (from the chain of fifths), by its id alone
	{
		Composer one, two;
		std::set<int> roots;
		for (int c = 0; c < 4; c++) {
			FocusEvent event;
			event.item = snapshot.IndexOf("ctx" + std::to_string(c));
			event.layer = Layer::Context;
			std::vector<NoteEvent> a, b;
			one.Compose({event}, snapshot, 10.0 * c, &a);
			two.Compose({event}, snapshot, 99.0 + c, &b);
			CHECK(one.Root() == two.Root());
			CHECK(one.Root() == 10 || one.Root() == 5 || one.Root() == 0 || one.Root() == 7 || one.Root() == 2);
			roots.insert(one.Root());
			CHECK(a.size() == 2 && a[0].channel == 1 && a[1].delay > 0);
			CHECK(InScale(a[0].note, one.Root(), SoundThemeAt(0)) && a[0].note == b[0].note);
			CHECK(a[1].note == a[0].note + 7 && a[0].note >= 36 && a[0].note <= 47);
		}
		CHECK(roots.size() >= 2);
	}

	// a flight of four minutes in each theme: every note is of the scale of its time, in its register, within the cap
	for (int t = 0; t < kThemeCount; t++) {
		const SoundTheme& theme = SoundThemeAt(t);
		Scene scene(&snapshot, 5);
		Composer composer;
		composer.SetTheme(t);
		std::map<int, std::vector<double>> starts;
		std::vector<std::pair<double, int>> contexts;		// the time of a Context, its key
		int total = 0, bad = 0, outside = 0, loud = 0, panBad = 0, brass = 0, accompanied = 0, accompanyBad = 0;
		std::vector<double> entered;
		double now = 0;
		int lastRoot = -1, keyChanges = 0;
		std::vector<int> perLayer(6, 0);
		for (int frame = 0; frame < 30 * 240; frame++) {
			std::vector<FocusEvent> events;
			scene.Step(1.0f / 30, &events);
			now += 1.0 / 30;
			std::vector<NoteEvent> notes;
			composer.Compose(events, snapshot, now, &notes);
			for (const NoteEvent& note : notes) {
				if (note.channel == kAccompanimentChannel) {
					// the second voice of the bed: only in the themes that have one, in its register, in the scale, at the time of the bed
					accompanied++;
					if (theme.bed2.mode == Accompaniment::kNone || note.note < theme.bed2.low || note.note > theme.bed2.high || !InScale(note.note, composer.Root(), theme))
						accompanyBad++;
					if (theme.bed2.mode == Accompaniment::kOnEntering)
						entered.push_back(now);
					continue;
				}
				total++;
				const VoiceSound& voice = theme.voices[note.channel - 1];
				perLayer[note.channel - 1]++;
				// (the fifth of the bed is the root + 7, which is in both scales)
				if (!InScale(note.note, composer.Root(), theme))
					bad++;
				if (note.channel > 1 && (note.note < voice.low || note.note > voice.high))
					outside++;
				if (note.velocity < 1 || note.velocity > voice.velocity * 1.15 + 1)
					loud++;
				if (note.pan < 10 || note.pan > 118)
					panBad++;
				if (theme.voices[note.channel - 1].program >= 56 && theme.voices[note.channel - 1].program <= 63)
					brass++;
				if (note.delay == 0)
					starts[note.channel].push_back(now);
			}
			if (composer.Root() != lastRoot) {
				if (lastRoot >= 0)
					keyChanges++;
				lastRoot = composer.Root();
			}
		}
		CHECK(bad == 0);
		CHECK(outside == 0);
		CHECK(loud == 0);
		CHECK(panBad == 0);
		CHECK(brass == 0);
		// the density: calm, not silent, not a wall (the flight is four minutes)
		CHECK(total > 40 && total < 600);
		for (int layer = 1; layer < 6; layer++) {
			// the cooldown of the voice is kept
			const VoiceSound& voice = theme.voices[layer];
			const std::vector<double>& times = starts[layer + 1];
			bool kept = true;
			for (size_t i = 1; i < times.size(); i++)
				kept = kept && times[i] - times[i - 1] >= voice.cooldown * theme.cooldownScale - 1e-6;
			CHECK(kept);
		}
		// the basso continuo never stops: from the first Context on, a note of the bed starts at least every `period` (and the key is that of the Context)
		{
			const std::vector<double>& bed = starts[1];
			const double period = std::max(theme.voices[0].cooldown, 1.0f);
			double widest = 0;
			for (size_t i = 1; i < bed.size(); i++)
				widest = std::max(widest, bed[i] - bed[i - 1]);
			CHECK(bed.size() >= static_cast<size_t>(200 / period));
			CHECK(widest <= period + 0.1);
			CHECK(bed.back() >= 240 - period - 0.1);
		}
		CHECK(keyChanges >= 1);
		// the second voice: none, a stroke for every Context that is entered (at most once in a while), or a pad with every note of the bed
		CHECK(accompanyBad == 0);
		if (theme.bed2.mode == Accompaniment::kNone)
			CHECK(accompanied == 0);
		if (theme.bed2.mode == Accompaniment::kOnEntering)
			CHECK(accompanied >= 2 && accompanied <= keyChanges + 3 && accompanied < 25);
		if (theme.bed2.mode == Accompaniment::kWithBed)
			CHECK(accompanied >= static_cast<int>(starts[1].size()) - 1 && accompanied <= static_cast<int>(starts[1].size()) + 1);
		// no more than seven notes within five seconds, apart from the beds
		int worst = 0;
		std::vector<double> all;
		for (int layer = 2; layer <= 6; layer++)
			all.insert(all.end(), starts[layer].begin(), starts[layer].end());
		std::sort(all.begin(), all.end());
		for (size_t i = 0; i < all.size(); i++) {
			int n = 0;
			for (size_t j = i; j < all.size() && all[j] - all[i] <= 5.0; j++)
				n++;
			worst = std::max(worst, n);
		}
		CHECK(worst <= 8);
		if (getenv("FLOW_MUSIC_VERBOSE"))
			printf("%s: %d notes in four minutes, key changes %d, per layer %d %d %d %d %d %d, most in five seconds %d\n", theme.name, total, keyChanges, perLayer[0],
				perLayer[1], perLayer[2], perLayer[3], perLayer[4], perLayer[5], worst);
	}

	// paused: no events, the bed goes on all the same
	{
		Composer composer;
		FocusEvent context;
		context.item = snapshot.IndexOf("ctx2");
		context.layer = Layer::Context;
		std::vector<NoteEvent> notes;
		composer.Compose({context}, snapshot, 0.0, &notes);
		int beds = 0;
		for (double now = 0.033; now < 60; now += 1.0 / 30) {
			notes.clear();
			composer.Compose({}, snapshot, now, &notes);
			for (const NoteEvent& note : notes)
				beds += note.channel == 1 && note.delay == 0;
		}
		CHECK(beds >= 5);
		composer.Restart();
		notes.clear();
		composer.Compose({}, snapshot, 61, &notes);
		CHECK(!notes.empty() && notes[0].channel == 1);
	}

	// the same flight gives the same music
	{
		Scene a(&snapshot, 9), b(&snapshot, 9);
		Composer ca, cb;
		double now = 0;
		bool same = true;
		for (int frame = 0; frame < 30 * 60; frame++) {
			std::vector<FocusEvent> ea, eb;
			a.Step(1.0f / 30, &ea);
			b.Step(1.0f / 30, &eb);
			now += 1.0 / 30;
			std::vector<NoteEvent> na, nb;
			ca.Compose(ea, snapshot, now, &na);
			cb.Compose(eb, snapshot, now, &nb);
			same = same && na.size() == nb.size();
			for (size_t i = 0; same && i < na.size(); i++)
				same = na[i].note == nb[i].note && na[i].velocity == nb[i].velocity && na[i].pan == nb[i].pan;
		}
		CHECK(same);
	}

	// a hub sounds lower than a leaf of the same layer, the pan follows the screen
	{
		Composer composer;
		composer.SetTheme(0);
		int hubNotes = 0, leafNotes = 0, n = 0;
		for (int i = 0; i < snapshot.Count(); i++) {
			if (snapshot.At(i).layer != Layer::Node)
				continue;
			FocusEvent hub, leaf;
			hub.item = leaf.item = i;
			hub.layer = leaf.layer = Layer::Node;
			hub.degree = 60;
			leaf.degree = 1;
			Composer a, b;
			std::vector<NoteEvent> na, nb;
			a.Compose({hub}, snapshot, 100, &na);
			b.Compose({leaf}, snapshot, 100, &nb);
			if (!na.empty() && !nb.empty()) {
				hubNotes += na[0].note;
				leafNotes += nb[0].note;
				n++;
			}
		}
		CHECK(n > 20 && hubNotes < leafNotes);
		FocusEvent left, right;
		left.item = right.item = snapshot.IndexOf("ctx0-2");
		left.layer = right.layer = Layer::Node;
		left.pan = -1;
		right.pan = 1;
		Composer a, b;
		std::vector<NoteEvent> na, nb;
		a.Compose({left}, snapshot, 100, &na);
		b.Compose({right}, snapshot, 100, &nb);
		CHECK(!na.empty() && !nb.empty() && na[0].pan < 30 && nb[0].pan > 98);
	}

	// events that cannot be played are ignored
	{
		Composer composer;
		std::vector<NoteEvent> notes;
		FocusEvent bad;
		bad.item = 100000;
		composer.Compose({bad}, snapshot, 1, &notes);
		CHECK(notes.empty());
	}

	printf("%d checks, %d failed\n", sChecks, sFailed);
	return sFailed == 0 ? 0 : 1;
}
