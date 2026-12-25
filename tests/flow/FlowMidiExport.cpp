/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * Writes the music of a flight of SEN Flow as a Standard MIDI file, to listen to it on any machine (macOS plays a .mid file with its General MIDI synthesiser):
 * `flow-midi <out.mid> [theme 0..2] [seconds] [seed]`. The graph is a made-up one with four Contexts, so this tells the character of the music, not the one of a real graph.
 */

#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <string>
#include <vector>

#include "FlowMusic.h"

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

struct Event {
	long tick;
	int order;		// at the same tick: controllers and programs, then note offs, then note ons
	std::vector<unsigned char> bytes;
};

static void
VarLength(std::vector<unsigned char>* out, unsigned long value)
{
	unsigned char buffer[5];
	int n = 0;
	buffer[n++] = value & 0x7f;
	while ((value >>= 7) > 0)
		buffer[n++] = static_cast<unsigned char>((value & 0x7f) | 0x80);
	while (n > 0)
		out->push_back(buffer[--n]);
}

int
main(int argc, char** argv)
{
	if (argc < 2)
		return 1;
	const int theme = argc > 2 ? atoi(argv[2]) : 0;
	const int seconds = argc > 3 ? atoi(argv[3]) : 180;
	const unsigned seed = argc > 4 ? static_cast<unsigned>(atoi(argv[4])) : 5;

	const sen::graph::Graph graph = MakeGraph();
	const Snapshot snapshot(graph);
	Scene scene(&snapshot, seed);
	scene.SetTheme(theme);
	Composer composer;
	composer.SetTheme(theme);
	const SoundTheme& sound = SoundThemeAt(theme);
	const double ticksPerSecond = 960;		// 480 per quarter note at 120 beats a minute

	std::vector<Event> events;
	for (int layer = 0; layer < 6; layer++) {
		const VoiceSound& voice = sound.voices[layer];
		const unsigned char channel = static_cast<unsigned char>(layer);
		events.push_back({0, 0, {static_cast<unsigned char>(0xc0 | channel), static_cast<unsigned char>(voice.program)}});
		events.push_back({0, 0, {static_cast<unsigned char>(0xb0 | channel), 7, static_cast<unsigned char>(voice.volume)}});
		events.push_back({0, 0, {static_cast<unsigned char>(0xb0 | channel), 91, static_cast<unsigned char>(voice.reverbSend)}});
		events.push_back({0, 0, {static_cast<unsigned char>(0xb0 | channel), 1, static_cast<unsigned char>(voice.vibrato)}});
	}
	{
		const Accompaniment& other = sound.bed2;
		const unsigned char channel = static_cast<unsigned char>(kAccompanimentChannel - 1);
		events.push_back({0, 0, {static_cast<unsigned char>(0xc0 | channel), static_cast<unsigned char>(other.program)}});
		events.push_back({0, 0, {static_cast<unsigned char>(0xb0 | channel), 7, static_cast<unsigned char>(other.volume)}});
		events.push_back({0, 0, {static_cast<unsigned char>(0xb0 | channel), 91, static_cast<unsigned char>(other.reverbSend)}});
	}
	if (sound.improv.active) {
		const unsigned char channel = static_cast<unsigned char>(kImprovChannel - 1);
		events.push_back({0, 0, {static_cast<unsigned char>(0xc0 | channel), static_cast<unsigned char>(sound.improv.program)}});
		events.push_back({0, 0, {static_cast<unsigned char>(0xb0 | channel), 7, static_cast<unsigned char>(sound.improv.volume)}});
		events.push_back({0, 0, {static_cast<unsigned char>(0xb0 | channel), 91, static_cast<unsigned char>(sound.improv.reverbSend)}});
		events.push_back({0, 0, {static_cast<unsigned char>(0xb0 | channel), 1, static_cast<unsigned char>(sound.improv.vibrato)}});
	}
	double now = 0;
	int count = 0;
	for (int frame = 0; frame < 30 * seconds; frame++) {
		std::vector<FocusEvent> focus;
		scene.Step(1.0f / 30, &focus);
		now += 1.0 / 30;
		std::vector<NoteEvent> notes;
		composer.Compose(focus, snapshot, now, &notes);
		for (const NoteEvent& note : notes) {
			const long on = static_cast<long>((now + note.delay) * ticksPerSecond);
			const long off = on + static_cast<long>(note.duration * ticksPerSecond);
			const unsigned char channel = static_cast<unsigned char>(note.channel - 1);
			events.push_back({on, 1, {static_cast<unsigned char>(0xb0 | channel), 10, static_cast<unsigned char>(note.pan)}});
			events.push_back({on, 2, {static_cast<unsigned char>(0x90 | channel), static_cast<unsigned char>(note.note), static_cast<unsigned char>(note.velocity)}});
			events.push_back({off, 0, {static_cast<unsigned char>(0x80 | channel), static_cast<unsigned char>(note.note), 0}});
			count++;
		}
	}
	std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.tick != b.tick ? a.tick < b.tick : a.order < b.order; });

	std::vector<unsigned char> track;
	// tempo: 500000 microseconds a quarter note
	const unsigned char tempo[] = {0x00, 0xff, 0x51, 0x03, 0x07, 0xa1, 0x20};
	track.insert(track.end(), tempo, tempo + sizeof(tempo));
	long last = 0;
	for (const Event& event : events) {
		VarLength(&track, static_cast<unsigned long>(event.tick - last));
		last = event.tick;
		track.insert(track.end(), event.bytes.begin(), event.bytes.end());
	}
	const unsigned char end[] = {0x00, 0xff, 0x2f, 0x00};
	track.insert(track.end(), end, end + sizeof(end));

	FILE* file = fopen(argv[1], "wb");
	if (file == nullptr)
		return 2;
	const unsigned char header[] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xe0};
	fwrite(header, 1, sizeof(header), file);
	const unsigned long length = track.size();
	const unsigned char chunk[] = {'M', 'T', 'r', 'k', static_cast<unsigned char>(length >> 24), static_cast<unsigned char>(length >> 16),
		static_cast<unsigned char>(length >> 8), static_cast<unsigned char>(length)};
	fwrite(chunk, 1, sizeof(chunk), file);
	fwrite(track.data(), 1, track.size(), file);
	fclose(file);
	printf("%s: %s, %d notes in %d s\n", argv[1], sound.name, count, seconds);
	return 0;
}
