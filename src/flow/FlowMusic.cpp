/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowMusic.h"

#include <algorithm>
#include <cmath>

namespace sen {
namespace flow {

namespace {

const int kLydian[] = {0, 2, 4, 6, 7, 9, 11};
const int kDorian[] = {0, 2, 3, 5, 7, 9, 10};

/** the keys that a Context may have: a chain of fifths (B flat, F, C, G, D), so that the change from one to the next shares nearly all notes */
const int kRoots[] = {10, 5, 0, 7, 2};
const int kRootCount = 5;

// General MIDI programs (0 based). No brass (56 to 63) anywhere.
const SoundTheme kThemes[3] = {
	// Classical: concert hall
	{"Classical", kLydian, 7, kReverbBallroom, 1.0f, 1.0f, {
		/* Context  Acoustic Bass     */ {32, 36, 47, 62, 9.0f, 0.0f, 100, 70},
		/* Topic    Cello             */ {42, 48, 65, 56, 5.0f, 3.0f, 96, 80},
		/* Concept  Violin            */ {40, 60, 77, 50, 4.0f, 2.4f, 88, 85},
		/* Label    Flute             */ {73, 72, 88, 46, 2.2f, 1.6f, 84, 90},
		/* Tag      Orchestral Harp   */ {46, 79, 96, 44, 1.4f, 1.2f, 80, 90},
		/* Node     Acoustic Piano    */ {0, 55, 84, 60, 3.0f, 0.9f, 100, 80}}},
	// Cathedral: stone, slow voices, longer notes that blend into chords
	{"Cathedral", kDorian, 7, kReverbCavern, 1.6f, 1.25f, {
		/* Context  Church Organ      */ {19, 36, 47, 56, 9.0f, 0.0f, 90, 100},
		/* Topic    String Ensemble 2 */ {49, 48, 65, 50, 5.0f, 3.0f, 90, 105},
		/* Concept  Reed Organ        */ {20, 60, 77, 42, 4.0f, 2.4f, 80, 105},
		/* Label    Recorder          */ {74, 72, 88, 44, 2.2f, 1.6f, 80, 110},
		/* Tag      Celesta           */ {8, 79, 96, 42, 1.4f, 1.2f, 80, 110},
		/* Node     Choir Aahs        */ {52, 55, 79, 52, 3.0f, 0.9f, 92, 105}}},
	// Modern: pads, open space
	{"Modern", kLydian, 7, kReverbGarage, 1.3f, 1.0f, {
		/* Context  Warm Pad          */ {89, 36, 53, 58, 9.0f, 0.0f, 96, 95},
		/* Topic    Bowed Pad         */ {92, 48, 65, 50, 5.0f, 3.0f, 90, 100},
		/* Concept  Halo Pad          */ {94, 60, 77, 46, 4.0f, 2.4f, 84, 105},
		/* Label    Crystal           */ {98, 72, 88, 44, 2.2f, 1.6f, 80, 105},
		/* Tag      Kalimba           */ {108, 79, 96, 44, 1.4f, 1.2f, 82, 100},
		/* Node     Electric Piano 1  */ {4, 55, 84, 58, 3.0f, 0.9f, 98, 95}}},
};

float
Fraction(uint32_t hash, int shift)
{
	return static_cast<float>((hash >> shift) & 0xffff) / 65535.0f;
}

}	// namespace


const SoundTheme&
SoundThemeAt(int index)
{
	return kThemes[((index % 3) + 3) % 3];
}


uint32_t
HashOf(const std::string& text)
{
	uint32_t hash = 2166136261u;
	for (unsigned char c : text) {
		hash ^= c;
		hash *= 16777619u;
	}
	// (the last bits of FNV are the weakest: mix once more)
	hash ^= hash >> 15;
	hash *= 2246822519u;
	hash ^= hash >> 13;
	return hash;
}


std::vector<int>
ScaleNotes(int root, const int* scale, int size, int low, int high)
{
	std::vector<int> notes;
	for (int note = low; note <= high; note++) {
		const int step = (((note - root) % 12) + 12) % 12;
		for (int i = 0; i < size; i++) {
			if (scale[i] == step) {
				notes.push_back(note);
				break;
			}
		}
	}
	return notes;
}


Composer::Composer()
	:
	fTheme(0),
	fRoot(0),
	fContext(0)
{
	for (int i = 0; i < 6; i++) {
		fLast[i] = -1000;
		fLastNote[i] = -1;
	}
}


void
Composer::_Context(const Item& item, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const uint32_t hash = HashOf(item.id);
	// the bed belongs to the Context that is flown through: it comes again only when the Context changes, or after a long time
	if (hash == fContext && now - fLast[0] < 30.0)
		return;
	fContext = hash;
	fRoot = kRoots[hash % kRootCount];
	const VoiceSound& voice = sound.voices[static_cast<int>(Layer::Context)];
	// the bed: the root (the lowest note of its pitch class in the register), and a little later its fifth
	int bottom = -1;
	for (int note = voice.low; note <= voice.high && bottom < 0; note++) {
		if (note % 12 == fRoot)
			bottom = note;
	}
	if (bottom < 0)
		return;
	NoteEvent root;
	root.channel = static_cast<int>(Layer::Context) + 1;
	root.note = bottom;
	root.velocity = voice.velocity;
	root.duration = voice.duration * sound.durationScale;
	root.pan = 64;
	notes->push_back(root);
	NoteEvent fifth = root;
	fifth.note = root.note + 7;
	fifth.velocity = std::max(1, voice.velocity * 3 / 4);
	fifth.delay = 0.7f;
	notes->push_back(fifth);
	fLast[0] = now;
	fLastNote[0] = root.note;
	fStarts.push_back(now);
}


void
Composer::Compose(const std::vector<FocusEvent>& events, const Snapshot& snapshot, double now, std::vector<NoteEvent>* notes)
{
	const SoundTheme& sound = SoundThemeAt(fTheme);
	while (!fStarts.empty() && now - fStarts.front() > 5.0)
		fStarts.pop_front();

	for (const FocusEvent& event : events) {
		if (event.item < 0 || event.item >= snapshot.Count())
			continue;
		const Item& item = snapshot.At(event.item);
		const int layer = static_cast<int>(event.layer);
		if (layer < 0 || layer > 5)
			continue;
		if (event.layer == Layer::Context) {
			_Context(item, now, sound, notes);
			continue;
		}

		const VoiceSound& voice = sound.voices[layer];
		// breathing room: the cooldown of the voice, and no more than seven notes in five seconds
		if (now - fLast[layer] < voice.cooldown * sound.cooldownScale)
			continue;
		const int busy = static_cast<int>(fStarts.size());
		if (busy >= 7)
			continue;

		const std::vector<int> pitches = ScaleNotes(fRoot, sound.scale, sound.scaleSize, voice.low, voice.high);
		if (pitches.empty())
			continue;
		// a hub low and full, a leaf light and high; the hash of the id decides the rest
		const uint32_t hash = HashOf(item.id);
		const float degree = std::min(std::log2(1.0f + std::max(event.degree, 0)) / 6.0f, 1.0f);
		const float t = 0.55f * Fraction(hash, 4) + 0.45f * (1.0f - degree);
		int index = static_cast<int>(std::lround(t * (pitches.size() - 1)));
		if (pitches[index] == fLastNote[layer] && pitches.size() > 1)
			index += index + 1 < static_cast<int>(pitches.size()) ? 1 : -1;

		NoteEvent note;
		note.channel = layer + 1;
		note.note = pitches[index];
		const float strength = std::max(0.55f, 1.0f - 0.07f * busy);
		note.velocity = std::max(1, std::min(127, static_cast<int>(std::lround(voice.velocity * strength * (0.9f + 0.2f * Fraction(hash, 12))))));
		note.duration = voice.duration * sound.durationScale * (0.85f + 0.3f * Fraction(hash, 20));
		const float pan = std::max(-1.0f, std::min(1.0f, event.pan));
		note.pan = 64 + static_cast<int>(std::lround(pan * 48));
		notes->push_back(note);

		fLast[layer] = now;
		fLastNote[layer] = note.note;
		fStarts.push_back(now);
	}
}

}	// namespace flow
}	// namespace sen
