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
const int kHirajoshi[] = {0, 2, 3, 7, 8};		// the Japanese pentatonic scale of the Asian theme: no dissonant neighbours

/** the keys that a Context may have: a chain of fifths (B flat, F, C, G, D), so that the change from one to the next shares nearly all notes */
const int kRoots[] = {10, 5, 0, 7, 2};
const int kRootCount = 5;

// General MIDI programs (0 based). No brass (56 to 63) anywhere.
const SoundTheme kThemes[kThemeCount] = {
	// Classical: concert hall
	{"Classical", kLydian, 7, kReverbBallroom, 1.0f, 1.0f, {
		/* Context  Contrabass (arco) */ {43, 36, 47, 46, 6.5f, 4.5f, 80, 70},
		/* Topic    Cello             */ {42, 48, 65, 56, 5.0f, 3.0f, 96, 80},
		/* Concept  Violin            */ {40, 60, 77, 50, 4.0f, 2.4f, 88, 85},
		/* Label    Flute             */ {73, 72, 88, 46, 2.2f, 1.6f, 84, 90},
		/* Tag      Orchestral Harp   */ {46, 79, 96, 44, 1.4f, 1.2f, 80, 90},
		/* Node     Acoustic Piano    */ {0, 55, 84, 60, 3.0f, 0.9f, 100, 80}},
		{0, Accompaniment::kNone, 0, 0, 0, 0.0f, 0, 0}},
	// Cathedral: stone, slow voices, longer notes that blend into chords
	{"Cathedral", kDorian, 7, kReverbCavern, 1.6f, 1.25f, {
		/* Context  Church Organ      */ {19, 36, 47, 44, 9.0f, 7.0f, 72, 100},
		/* Topic    String Ensemble 2 */ {49, 48, 65, 50, 5.0f, 3.0f, 90, 105},
		/* Concept  Reed Organ        */ {20, 60, 77, 42, 4.0f, 2.4f, 80, 105},
		/* Label    Recorder          */ {74, 72, 88, 44, 2.2f, 1.6f, 80, 110},
		/* Tag      Celesta           */ {8, 79, 96, 42, 1.4f, 1.2f, 80, 110},
		/* Node     Choir Aahs        */ {52, 55, 79, 52, 3.0f, 0.9f, 92, 105}},
		{0, Accompaniment::kNone, 0, 0, 0, 0.0f, 0, 0}},
	// Modern: pads, open space
	{"Modern", kLydian, 7, kReverbGarage, 1.3f, 1.0f, {
		/* Context  Warm Pad          */ {89, 36, 53, 46, 9.0f, 8.0f, 78, 95},
		/* Topic    Bowed Pad         */ {92, 48, 65, 50, 5.0f, 3.0f, 90, 100},
		/* Concept  Halo Pad          */ {94, 60, 77, 46, 4.0f, 2.4f, 84, 105},
		/* Label    Crystal           */ {98, 72, 88, 44, 2.2f, 1.6f, 80, 105},
		/* Tag      Kalimba           */ {108, 79, 96, 44, 1.4f, 1.2f, 82, 100},
		/* Node     Electric Piano 1  */ {4, 55, 84, 58, 3.0f, 0.9f, 98, 95}},
		{0, Accompaniment::kNone, 0, 0, 0, 0.0f, 0, 0}},
	// Asian (Zen): East Asian instruments of General MIDI on a pentatonic scale; sparse, with a deep Taiko stroke when a Context is entered
	// (the plucked strings and the woodblock are kept soft: the small SoundFont has sharp attacks there)
	{"Asian (Zen)", kHirajoshi, 5, kReverbBallroom, 1.3f, 1.5f, {
		/* Context  Warm Pad          */ {89, 36, 53, 44, 9.0f, 8.0f, 72, 95},
		/* Topic    Shakuhachi        */ {77, 52, 69, 52, 5.0f, 3.0f, 84, 100},
		/* Concept  Dulcimer          */ {15, 60, 79, 46, 4.0f, 2.4f, 80, 100},
		/* Label    Tinkle Bell       */ {112, 74, 90, 42, 2.2f, 1.6f, 72, 105},
		/* Tag      Woodblock         */ {115, 72, 90, 40, 1.4f, 1.2f, 70, 90},
		/* Node     Koto              */ {107, 55, 84, 52, 3.0f, 0.9f, 90, 100}},
		/* Taiko, once */ {116, Accompaniment::kOnEntering, 36, 47, 40, 2.5f, 80, 90}},
	// Deep Space: synthesizer pads and a round sub-bass with hushed piano keys; a vast reverb, slow notes that cross-fade
	{"Deep Space", kLydian, 7, kReverbDungeon, 1.2f, 1.4f, {
		/* Context  Synth Bass 2      */ {39, 36, 47, 46, 6.0f, 5.0f, 78, 80},
		/* Topic    Synth Strings 1   */ {50, 48, 65, 46, 5.0f, 3.0f, 84, 105},
		/* Concept  Choir Pad         */ {91, 60, 77, 40, 4.0f, 2.4f, 78, 110},
		/* Label    Echoes            */ {102, 72, 88, 40, 2.2f, 1.6f, 74, 110},
		/* Tag      Rain              */ {96, 79, 96, 38, 1.4f, 1.2f, 74, 100},
		/* Node     Piano, hushed     */ {0, 55, 84, 50, 3.0f, 0.9f, 84, 80}},
		/* Sweep Pad, with the bed */ {95, Accompaniment::kWithBed, 48, 59, 40, 7.0f, 80, 110}},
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
	return kThemes[((index % kThemeCount) + kThemeCount) % kThemeCount];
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
	fContext(0),
	fBed(false),
	fBedNext(0),
	fBedBeats(0)
{
	for (int i = 0; i < 6; i++) {
		fLast[i] = -1000;
		fLastNote[i] = -1;
	}
}


/** The basso continuo: the root of the key in the bass, again and again before the last note has died away, so that it is a ground that never stops; every second time with its fifth. */
void
Composer::_Bed(double now, const SoundTheme& sound, bool entering, std::vector<NoteEvent>* notes)
{
	const VoiceSound& voice = sound.voices[static_cast<int>(Layer::Context)];
	fBedNext = now + std::max(voice.cooldown, 1.0f);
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
	if (fBedBeats % 2 == 0) {
		NoteEvent fifth = root;
		fifth.note = bottom + 7;
		fifth.velocity = std::max(1, voice.velocity * 2 / 3);
		fifth.delay = 0.7f;
		notes->push_back(fifth);
	}
	// the second voice: a pad with every note of the bed, or one stroke when the Context is entered
	const Accompaniment& other = sound.bed2;
	if ((other.mode == Accompaniment::kWithBed) || (other.mode == Accompaniment::kOnEntering && entering)) {
		for (int note = other.low; note <= other.high; note++) {
			if (note % 12 != fRoot)
				continue;
			NoteEvent pad;
			pad.channel = kAccompanimentChannel;
			pad.note = note;
			pad.velocity = other.velocity;
			pad.duration = other.duration * sound.durationScale;
			pad.pan = 64;
			notes->push_back(pad);
			break;
		}
	}
	fBedBeats++;
	fLast[0] = now;
	fLastNote[0] = bottom;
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
			// a new Context is a new key and a new bed at once; the one that is flown through already goes on by itself
			const uint32_t hash = HashOf(item.id);
			if (fBed && hash == fContext)
				continue;
			fContext = hash;
			fRoot = kRoots[hash % kRootCount];
			fBed = true;
			fBedBeats = 0;
			_Bed(now, sound, true, notes);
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

	// the bass goes on, whatever happens (a new Context has just made its own bed: then it is not due)
	if (fBed && now >= fBedNext)
		_Bed(now, sound, false, notes);
}

}	// namespace flow
}	// namespace sen
