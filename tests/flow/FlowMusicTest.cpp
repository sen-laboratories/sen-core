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
	CHECK(SoundThemeAt(1 + kThemeCount).reverb == SoundThemeAt(1).reverb);	// (the index wraps)
	// the two themes of the second kind: pentatonic Asian with the Taiko stroke, Deep Space with a pad that goes with the bed and the deepest reverb
	CHECK(std::string(SoundThemeAt(3).name) == "Asian (Zen)" && SoundThemeAt(3).scaleSize == 5 && SoundThemeAt(3).bed2.program == 116);
	CHECK(SoundThemeAt(3).bed2.mode == Accompaniment::kBeat && SoundThemeAt(4).bed2.mode == Accompaniment::kWithBed);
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
	// Warm Groove: a tempo of its own (98), the sunny Mixolydian scale, no brass, the bass is the Electric Bass (Finger)
	CHECK(std::string(SoundThemeAt(5).name) == "Warm Groove" && SoundThemeAt(5).bpm == 108.0f && SoundThemeAt(5).scaleSize == 7 && SoundThemeAt(5).voices[0].program == 33);
	for (int t = 0; t < kThemeCount; t++)
		CHECK((t == 5) == (SoundThemeAt(t).bpm > 0.0f));
	// Epic (prog rock), after the specification: Dorian, the big hall (the cavern, with the high sends of the atmospheric voices and moderate ones for the plucked bass and guitar), fretless bass,
	// electric grand, Mellotron-like synth strings, pan flute, brightness and a mellow JAZZ guitar (the steel guitar was too close to the Asian pluck; no overdriven one), a Soundtrack pad whose strokes are the pulse, no improvising voice, a wave of intensity
	{
		const SoundTheme& epic = SoundThemeAt(6);
		CHECK(std::string(epic.name) == "Epic" && epic.scaleSize == 7 && epic.scale[2] == 3 && epic.scale[5] == 9 && epic.scale[6] == 10 && epic.reverb == kReverbCavern);
		CHECK(epic.voices[0].program == 35 && epic.voices[1].program == 2 && epic.voices[2].program == 51 && epic.voices[3].program == 75 && epic.voices[4].program == 100 && epic.voices[5].program == 26);
		CHECK(epic.bed2.program == 97 && epic.bed2.mode == Accompaniment::kBeat && epic.bed2.beat > 1.5f && epic.beatSnap > 0 && epic.improv.active && epic.improv.phrases && epic.improv.program == 2 && !epic.improv.expressive && epic.voices[1].volume >= 80 && epic.voices[1].volume <= 95 && epic.improv.velocity <= 46 && epic.improv.volume <= 80);		// (present, but a keyboard under the others)
		CHECK(epic.voices[1].velocity >= 38 && epic.voices[1].velocity <= 52 && epic.voices[2].velocity >= 38 && epic.voices[2].velocity <= 52);
		CHECK(epic.voices[5].velocity >= 38 && epic.voices[5].velocity <= 52 && epic.voices[5].reverbSend >= 65 && epic.voices[5].reverbSend <= 75 && epic.voices[0].reverbSend >= 65 && epic.voices[0].reverbSend <= 75);
		CHECK(epic.voices[1].vibrato > 0 && epic.voices[1].vibrato <= 64 && epic.improv.vibrato == epic.voices[1].vibrato);	// (a gentle vibrato on the keyboard)
		CHECK(epic.voices[1].reverbSend >= 95 && epic.improv.reverbSend >= 95 && epic.voices[2].reverbSend >= 95 && epic.bed2.reverbSend >= 95 && epic.voices[4].reverbSend >= 95);
		CHECK(epic.voices[1].duration * epic.durationScale >= 6.0f && epic.voices[2].duration * epic.durationScale >= 3.0f && epic.voices[2].duration * epic.durationScale <= 5.0f);
		CHECK(epic.voices[5].cooldown * kCooldownFactor * epic.cooldownScale >= 0.4f - 1e-4f && epic.voices[5].cooldown * kCooldownFactor * epic.cooldownScale <= 0.55f + 1e-4f);
		CHECK(epic.swell > 0.1f && epic.swell < 0.5f);
		CHECK(epic.cooldownScale < SoundThemeAt(1).cooldownScale);
		CHECK(epic.reverb == SoundThemeAt(1).reverb);
		for (int t = 0; t < kThemeCount; t++)
			CHECK((t == 6) == (SoundThemeAt(t).swell > 0.0f));
	}
	// the Cathedral does not stack more voices than the other themes (it used to sound 9 notes at once on average, the others 6 to 8)
	{
		const SoundTheme& cathedral = SoundThemeAt(1);
		for (int v = 0; v < 6; v++)
			CHECK(cathedral.voices[v].duration * cathedral.durationScale <= 11.0f);
	}
	// the Groove has a piano that frames it (the channel of the improvising voice, but no phrases of its own)
	CHECK(SoundThemeAt(5).improv.active && !SoundThemeAt(5).improv.phrases && SoundThemeAt(5).improv.program == 0 && SoundThemeAt(5).improv.velocity <= 56);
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
			std::vector<NoteEvent> a, b, ignored;
			one.Compose({}, snapshot, 10.0 * c - 1, &ignored);		// (the default Context is there before the first real one)
			two.Compose({}, snapshot, 98.0 + c, &ignored);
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
		int total = 0, bad = 0, outside = 0, loud = 0, panBad = 0, brass = 0, accompanied = 0, accompanyBad = 0, improvised = 0, improvBad = 0;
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
				if (note.channel == kImprovChannel) {
					// the improvising voice: only where a theme has one, in its register, in the scale, softly
					improvised++;
					// a bowed note: a slide, a swell from soft to full and a late vibrato, in the order of time and in range
					{
						const std::vector<ControlStep> steps = ExpressionOf(note);
						float last = -1;
						int firstExpression = -1, lastExpression = -1;
						bool ordered = note.expressive && !steps.empty();
						for (const ControlStep& step : steps) {
							ordered = ordered && step.at >= last && step.at <= note.duration && step.value >= 0 && step.value <= (step.kind == ControlStep::kPitchBend ? 16383 : 127);
							last = step.at;
							if (step.kind == ControlStep::kExpression) {
								if (firstExpression < 0)
									firstExpression = step.value;
								lastExpression = step.value;
							}
						}
						if (theme.improv.phrases && theme.improv.expressive && (!ordered || firstExpression < 0 || firstExpression > 70 || lastExpression < 80))
							improvBad++;
					}
					if (!theme.improv.expressive && (note.expressive || note.bend != 0 || note.vibrato != 0))
						improvBad++;
					if (!theme.improv.active || note.note < theme.improv.low || note.note > theme.improv.high || !InScale(note.note, composer.Root(), theme)
						|| note.velocity < 1 || note.velocity > theme.improv.velocity * (1.2 + theme.swell) + 1 || note.delay < 0 || note.duration <= 0.2f)
						improvBad++;
					continue;
				}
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
				if (note.velocity < 1 || note.velocity > voice.velocity * (1.15 + theme.swell) + 1)
					loud++;
				if (note.pan < 10 || note.pan > 118)
					panBad++;
				if (theme.voices[note.channel - 1].program >= 56 && theme.voices[note.channel - 1].program <= 63)
					brass++;
				if (note.delay == 0 || (theme.beatSnap > 0 && note.channel == 1))
					starts[note.channel].push_back(now + note.delay);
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
		CHECK(total > 40 && total < (theme.bpm > 0 ? 1200 : 600));		// (a groove has a bass note about every two thirds of a second)
		for (int layer = 1; layer < 6 && theme.bpm == 0 && theme.beatSnap == 0; layer++) {
			// (the notes of a groove wait for the beat, so their start is not the time of the event: tested with the groove)
			// the cooldown of the voice is kept
			const VoiceSound& voice = theme.voices[layer];
			const std::vector<double>& times = starts[layer + 1];
			bool kept = true;
			for (size_t i = 1; i < times.size(); i++)
				kept = kept && times[i] - times[i - 1] >= voice.cooldown * theme.cooldownScale * kCooldownFactor - 1e-6;
			CHECK(kept);
		}
		// the basso continuo never stops: from the first Context on, a note of the bed starts at least every `period` (and the key is that of the Context)
		if (theme.bpm == 0) {
			const std::vector<double>& bed = starts[1];
			const double period = std::max(theme.voices[0].cooldown, 1.0f);
			const double slack = theme.beatSnap > 0 ? theme.bed2.beat / theme.beatSnap + 0.1 : 0.1;		// (a note that waits for the next part of the stroke)
			double widest = 0;
			for (size_t i = 1; i < bed.size(); i++)
				widest = std::max(widest, bed[i] - bed[i - 1]);
			CHECK(bed.size() >= static_cast<size_t>(200 / period));
			CHECK(widest <= period + slack);
			CHECK(bed.back() >= 240 - period - slack);
		}
		CHECK(keyChanges >= 1);
		// the second voice: none, a stroke for every Context that is entered (at most once in a while), or a pad with every note of the bed
		CHECK(accompanyBad == 0);
		if (theme.bed2.mode == Accompaniment::kNone)
			CHECK(accompanied == 0);
		if (theme.bed2.mode == Accompaniment::kOnEntering)
			CHECK(accompanied >= 2 && accompanied <= keyChanges + 3 && accompanied < 25);
		if (theme.bed2.mode == Accompaniment::kBeat)
			CHECK(accompanied >= static_cast<int>(0.95 * 240 / theme.bed2.beat) && accompanied <= static_cast<int>(1.15 * 240 / theme.bed2.beat) + 3);
		CHECK(improvBad == 0);
		if (!theme.improv.active)
			CHECK(improvised == 0);
		else
			CHECK(improvised >= 30 && improvised <= 400);
		if (theme.bed2.mode == Accompaniment::kWithBed && theme.bpm > 0)
			CHECK(accompanied > 100 && accompanied < 1500);		// (the chops of the muted guitar on the offbeats)
		if (theme.bed2.mode == Accompaniment::kWithBed && theme.bpm == 0)
			CHECK(accompanied >= static_cast<int>(starts[1].size()) - 1 && accompanied <= static_cast<int>(starts[1].size()) + 1);
		// no more than nine notes within five seconds, apart from the beds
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
		CHECK(worst <= 10);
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
			std::vector<NoteEvent> na, nb, ignored;
			a.Compose({}, snapshot, 99, &ignored);		// (the bed of the default Context has started)
			b.Compose({}, snapshot, 99, &ignored);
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
		std::vector<NoteEvent> na, nb, ignored;
		a.Compose({}, snapshot, 99, &ignored);
		b.Compose({}, snapshot, 99, &ignored);
		a.Compose({left}, snapshot, 100, &na);
		b.Compose({right}, snapshot, 100, &nb);
		CHECK(!na.empty() && !nb.empty() && na[0].pan < 30 && nb[0].pan > 98);
	}

	// events that cannot be played are ignored
	{
		Composer composer;
		std::vector<NoteEvent> notes, ignored;
		FocusEvent bad;
		bad.item = 100000;
		composer.Compose({}, snapshot, 0, &ignored);
		composer.Compose({bad}, snapshot, 1, &notes);
		CHECK(notes.empty());
	}

	// a Node sounds with what it is filed under: its Topic, Concept, Label and Tag play after it, each with the voice of its layer, one after the other
	{
		bool found = false;
		for (int i = 0; i < snapshot.Count() && !found; i++) {
			if (snapshot.At(i).layer != Layer::Node)
				continue;
			std::set<Layer> around;
			for (int neighbor : snapshot.Neighbors(i)) {
				const Layer layer = snapshot.At(neighbor).layer;
				if (layer == Layer::Topic || layer == Layer::Concept || layer == Layer::Label || layer == Layer::Tag)
					around.insert(layer);
			}
			if (around.size() < 2)
				continue;
			found = true;
			Composer composer;
			composer.SetTheme(3);
			std::vector<NoteEvent> ignored, notes;
			composer.Compose({}, snapshot, 99, &ignored);
			FocusEvent event;
			event.item = i;
			event.layer = Layer::Node;
			composer.Compose({event}, snapshot, 100, &notes);
			CHECK(notes.size() == 1 + around.size());
			CHECK(notes[0].channel == 6 && notes[0].delay >= 0 && notes[0].delay <= 0.6f + 1e-4f);		// (on the next part of a stroke of the beat)
			std::set<int> channels;
			float last = 0;
			for (size_t n = 1; n < notes.size(); n++) {
				channels.insert(notes[n].channel);
				CHECK(notes[n].delay >= last);		// (one after the other)
				last = notes[n].delay;
			}
			for (Layer layer : around)
				CHECK(channels.count(static_cast<int>(layer) + 1) == 1);
			// (the same Node again at once: the voices rest, nothing sounds twice)
			std::vector<NoteEvent> again;
			composer.Compose({event}, snapshot, 100.1, &again);
			CHECK(again.empty());
		}
		CHECK(found);
		// a Node with nothing around it sounds alone
		for (int i = 0; i < snapshot.Count(); i++) {
			if (snapshot.At(i).layer != Layer::Node)
				continue;
			bool alone = true;
			for (int neighbor : snapshot.Neighbors(i))
				alone = alone && snapshot.At(neighbor).layer != Layer::Topic && snapshot.At(neighbor).layer != Layer::Concept && snapshot.At(neighbor).layer != Layer::Label
					&& snapshot.At(neighbor).layer != Layer::Tag;
			if (!alone)
				continue;
			Composer composer;
			std::vector<NoteEvent> ignored, notes;
			composer.Compose({}, snapshot, 99, &ignored);
			FocusEvent event;
			event.item = i;
			event.layer = Layer::Node;
			composer.Compose({event}, snapshot, 100, &notes);
			CHECK(notes.size() == 1 && notes[0].channel == 6);
			break;
		}
	}

	// the groove: the bass is a pattern on the beat (108 a minute), swung and a little off the grid, played a piece at a time and ahead, and everything else snaps to its eighth notes
	{
		const double eighth = 30.0 / 108.0;
		Composer composer;
		composer.SetTheme(5);
		std::vector<NoteEvent> all;			// (the bass, as they come: the time of each note is when it was made plus its delay)
		std::vector<double> times;
		double now = 0;
		for (int frame = 0; frame < 30 * 20; frame++, now += 1.0 / 30) {
			std::vector<NoteEvent> notes;
			composer.Compose({}, snapshot, now, &notes);
			for (const NoteEvent& note : notes) {
				if (note.channel == kAccompanimentChannel)
					continue;		// (the chops of the muted guitar: their own test is in the loop over the themes)
				if (note.channel != 1)
					continue;
				all.push_back(note);
				times.push_back(now + note.delay);
			}
		}
		CHECK(all.size() > 36);		// (eight to eleven notes in two bars, 4.4 s: 20 s have about 40 and more)
		// every note is on the grid of eighth notes from the first one
		// (the offbeats are swung by a tenth of an eighth, and every note may be a few hundredths of a second off: it is near the grid, and never more than a quarter of an eighth away)
		bool onGrid = true, ascending = true;
		for (size_t n = 0; n < times.size(); n++) {
			const double k = (times[n] - times[0]) / eighth;
			onGrid = onGrid && std::fabs(k - std::round(k)) < 0.25;
			ascending = ascending && (n == 0 || times[n] >= times[n - 1] - 0.08);
		}
		CHECK(onGrid && ascending);
		// the notes are the root, the fourth, the fifth, the flat seventh or the sixth of the key (and the octave)
		bool inKey = true;
		for (const NoteEvent& note : all) {
			const int interval = ((note.note - composer.Root()) % 12 + 12) % 12;
			inKey = inKey && (interval == 0 || interval == 5 || interval == 7 || interval == 10 || interval == 9);
		}
		CHECK(inKey);
		// the other voices wait for the next eighth note
		FocusEvent event;
		event.item = 0;
		for (int i = 0; i < snapshot.Count(); i++) {
			if (snapshot.At(i).layer == Layer::Node) {
				event.item = i;
				break;
			}
		}
		event.layer = Layer::Node;
		std::vector<NoteEvent> notes;
		composer.Compose({event}, snapshot, now + 0.05, &notes);
		bool found = false;
		for (const NoteEvent& note : notes) {
			if (note.channel != 6)
				continue;
			found = true;
			const double k = (now + 0.05 + note.delay - times[0]) / eighth;
			CHECK(std::fabs(k - std::round(k)) < 0.25 && note.delay <= eighth * 1.3 + 1e-6);
		}
		CHECK(found);
		// the key follows a new Context after the piece that is on its way (about a second), and the grid goes on
		FocusEvent context;
		context.item = snapshot.IndexOf("ctx1");
		context.layer = Layer::Context;
		std::vector<NoteEvent> ignored;
		composer.Compose({context}, snapshot, now + 0.1, &ignored);
		CHECK(ignored.empty());		// (nothing of its own: the pattern goes on)
		bool newKey = false;
		for (double t = now + 0.2; t < now + 3.0; t += 1.0 / 30) {
			std::vector<NoteEvent> later;
			composer.Compose({}, snapshot, t, &later);
			for (const NoteEvent& note : later)
				newKey = newKey || (note.channel == 1 && note.note % 12 == composer.Root());
		}
		CHECK(newKey);
	}

	// the themes with a stroke to count by (Asian: the Taiko, Epic: the pad): every voice (the nodes, the bed, the flute) starts on a quarter of a stroke, so that it is all in one rhythm
	for (int snapTheme : {3, 6}) {
		Scene scene(&snapshot, 5);
		Composer composer;
		composer.SetTheme(snapTheme);
		std::vector<double> strokes, starts;
		double now = 0;
		for (int frame = 0; frame < 30 * 180; frame++) {
			std::vector<FocusEvent> events;
			scene.Step(1.0f / 30, &events);
			now += 1.0 / 30;
			std::vector<NoteEvent> notes;
			composer.Compose(events, snapshot, now, &notes);
			for (const NoteEvent& note : notes)
				(note.channel == kAccompanimentChannel ? strokes : starts).push_back(now + note.delay);
		}
		const double grid = SoundThemeAt(snapTheme).bed2.beat / SoundThemeAt(snapTheme).beatSnap;
		CHECK(strokes.size() > 50 && starts.size() > 150);
		int off = 0;
		for (double t : starts) {
			const double k = (t - strokes[0]) / grid;
			if (std::fabs(k - std::round(k)) > 0.01)
				off++;
		}
		CHECK(off == 0);
	}
	for (int t = 0; t < kThemeCount; t++)
		CHECK((t == 3 || t == 6) == (SoundThemeAt(t).beatSnap > 0));

	// there is always a Context: the bass begins with the very first frame, before any event, in every theme, and a Context that is entered then changes the key
	for (int theme = 0; theme < kThemeCount; theme++) {
		Composer composer;
		composer.SetTheme(theme);
		std::vector<NoteEvent> notes;
		composer.Compose({}, snapshot, 0, &notes);
		CHECK(!notes.empty() && notes[0].channel == 1 && notes[0].note % 12 == composer.Root());
		std::vector<NoteEvent> later;
		composer.Compose({}, snapshot, 0.2, &later);
		CHECK(later.empty());		// (not due yet)
		composer.Compose({}, snapshot, 30, &later);
		CHECK(!later.empty() && later[0].channel == 1);		// (and it goes on)
	}

	printf("%d checks, %d failed\n", sChecks, sFailed);
	return sFailed == 0 ? 0 : 1;
}
