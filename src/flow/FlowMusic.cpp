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
const int kMixolydian[] = {0, 2, 4, 5, 7, 9, 10};		// the sunny scale of the groove
const int kHirajoshi[] = {0, 2, 3, 7, 8};
const int kAeolian[] = {0, 2, 3, 5, 7, 8, 10};		// the natural minor of the Epic theme: brooding and wide		// the Japanese pentatonic scale of the Asian theme: no dissonant neighbours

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
		{0, Accompaniment::kNone, 0, 0, 0, 0.0f, 0, 0, 0.0f}, 0.0f, {false, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0, 0}},
	// Cathedral: stone, slow voices, longer notes that blend into chords
	{"Cathedral", kDorian, 7, kReverbCavern, 1.6f, 1.25f, {
		/* Context  Church Organ      */ {19, 36, 47, 44, 9.0f, 7.0f, 72, 100},
		/* Topic    String Ensemble 2 */ {49, 48, 65, 50, 5.0f, 3.0f, 90, 105},
		/* Concept  Reed Organ        */ {20, 60, 77, 42, 4.0f, 2.4f, 80, 105},
		/* Label    Recorder          */ {74, 72, 88, 44, 2.2f, 1.6f, 80, 110},
		/* Tag      Celesta           */ {8, 79, 96, 42, 1.4f, 1.2f, 80, 110},
		/* Node     Choir Aahs        */ {52, 55, 79, 52, 3.0f, 0.9f, 92, 105}},
		{0, Accompaniment::kNone, 0, 0, 0, 0.0f, 0, 0, 0.0f}, 0.0f, {false, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0, 0}},
	// Modern: pads, open space
	{"Modern", kLydian, 7, kReverbGarage, 1.3f, 1.0f, {
		/* Context  Warm Pad          */ {89, 36, 53, 46, 9.0f, 8.0f, 78, 95},
		/* Topic    Bowed Pad         */ {92, 48, 65, 50, 5.0f, 3.0f, 90, 100},
		/* Concept  Halo Pad          */ {94, 60, 77, 46, 4.0f, 2.4f, 84, 105},
		/* Label    Crystal           */ {98, 72, 88, 44, 2.2f, 1.6f, 80, 105},
		/* Tag      Kalimba           */ {108, 79, 96, 44, 1.4f, 1.2f, 82, 100},
		/* Node     Electric Piano 1  */ {4, 55, 84, 58, 3.0f, 0.9f, 98, 95}},
		{0, Accompaniment::kNone, 0, 0, 0, 0.0f, 0, 0, 0.0f}, 0.0f, {false, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0, 0}},
	// Asian (Zen): East Asian instruments of General MIDI on a pentatonic scale, a Taiko that keeps a slow beat, and a Fiddle that improvises between the notes
	// (the plucked strings and the woodblock are kept soft: the small SoundFont has sharp attacks there)
	{"Asian (Zen)", kHirajoshi, 5, kReverbBallroom, 1.3f, 1.2f, {
		/* Context  Warm Pad          */ {89, 36, 53, 44, 9.0f, 8.0f, 72, 95},
		/* Topic    Shakuhachi        */ {77, 52, 69, 52, 5.0f, 3.0f, 84, 100},
		/* Concept  Dulcimer          */ {15, 60, 79, 46, 4.0f, 2.4f, 80, 100},
		/* Label    Tinkle Bell       */ {112, 74, 90, 42, 2.2f, 1.6f, 72, 105},
		/* Tag      Woodblock         */ {115, 72, 90, 40, 1.4f, 1.2f, 70, 90},
		/* Node     Koto              */ {107, 55, 84, 52, 3.0f, 0.9f, 90, 100}},
		/* Taiko: a stroke for every Context, and a slow, steady beat */ {116, Accompaniment::kBeat, 36, 47, 58, 2.5f, 112, 110, 2.4f}, 0.0f,
		/* the Fiddle, the nearest that General MIDI has to a kokyu: phrases between the notes of the nodes */ {true, 110, 62, 82, 50, 1.5f, 1.5f, 4.0f, 80, 108}},
	// Deep Space: synthesizer pads and a round sub-bass with hushed piano keys; a vast reverb, slow notes that cross-fade
	{"Deep Space", kLydian, 7, kReverbDungeon, 1.2f, 1.4f, {
		/* Context  Synth Bass 2      */ {39, 36, 47, 46, 6.0f, 5.0f, 78, 80},
		/* Topic    Synth Strings 1   */ {50, 48, 65, 46, 5.0f, 3.0f, 84, 105},
		/* Concept  Choir Pad         */ {91, 60, 77, 40, 4.0f, 2.4f, 78, 110},
		/* Label    Echoes            */ {102, 72, 88, 40, 2.2f, 1.6f, 74, 110},
		/* Tag      Rain              */ {96, 79, 96, 38, 1.4f, 1.2f, 74, 100},
		/* Node     Piano, hushed     */ {0, 55, 84, 50, 3.0f, 0.9f, 84, 80}},
		/* Sweep Pad, with the bed */ {95, Accompaniment::kWithBed, 48, 59, 40, 7.0f, 80, 110, 0.0f}, 0.0f, {false, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0, 0}},
	// Warm Groove: a pulsing bass on the beat (98 beats a minute), a Rhodes and a vibraphone, organ swells, a jazz guitar and marimba plucks; a tight room
	{"Warm Groove", kMixolydian, 7, kReverbBallroom, 1.0f, 0.9f, {
		/* Context  Electric Bass (Finger) */ {33, 36, 47, 90, 1.0f, 4.0f, 84, 40},
		/* Topic    Drawbar Organ          */ {16, 48, 65, 46, 4.0f, 3.0f, 84, 65},
		/* Concept  Jazz Guitar            */ {26, 60, 77, 62, 1.4f, 2.4f, 88, 50},
		/* Label    Vibraphone             */ {11, 72, 88, 62, 1.8f, 1.6f, 90, 65},
		/* Tag      Marimba                */ {12, 72, 90, 58, 0.9f, 1.2f, 86, 45},
		/* Node     Electric Piano 1       */ {4, 55, 84, 58, 1.8f, 0.9f, 90, 45}},
		{0, Accompaniment::kNone, 0, 0, 0, 0.0f, 0, 0, 0.0f}, 98.0f, {false, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0, 0}},
	// Epic: a sub-bass bed with one distant timpani stroke when a Context is entered, string ensembles, clean guitars drenched in reverb, glockenspiel, tremolo strings and an electronic
	// choir for the nodes; long notes and wide cooldowns, so that dense clusters swell into chords; the deepest reverb (no brass)
	{"Epic", kAeolian, 7, kReverbDungeon, 1.5f, 1.4f, {
		/* Context  Synth Bass 2      */ {39, 36, 47, 50, 8.0f, 6.0f, 84, 90},
		/* Topic    String Ensemble 1 */ {48, 48, 65, 54, 3.2f, 3.0f, 94, 90},
		/* Concept  Clean Guitar      */ {27, 55, 76, 54, 4.0f, 2.4f, 86, 110},
		/* Label    Glockenspiel      */ {9, 72, 88, 48, 2.2f, 1.6f, 80, 88},
		/* Tag      Tremolo Strings   */ {44, 67, 88, 46, 3.0f, 1.2f, 82, 105},
		/* Node     Synth Voice       */ {54, 55, 79, 56, 3.0f, 0.9f, 92, 110}},
		/* Timpani, once */ {47, Accompaniment::kOnEntering, 36, 47, 56, 3.5f, 110, 115, 0.0f}, 0.0f, {false, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0, 0}},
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
	if (sound.bpm > 0) {
		_Groove(now, sound, entering, notes);
		return;
	}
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
	if ((other.mode == Accompaniment::kWithBed) || ((other.mode == Accompaniment::kOnEntering || other.mode == Accompaniment::kBeat) && entering)) {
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


namespace {

/** two bars of eighth notes: the slot (0..15), the interval above the root, the strength (percent of the voice), the length in eighth notes */
struct GrooveStep {
	int		slot;
	int		interval;
	int		strength;
	float	length;
};

const GrooveStep kGroove[] = {
	{0, 0, 100, 1.6f}, {3, 0, 78, 1.0f}, {5, 7, 84, 1.0f}, {7, 0, 72, 0.8f},
	{8, 0, 96, 1.6f}, {11, 0, 78, 1.0f}, {13, 7, 84, 1.0f}, {14, 10, 76, 0.9f},		// (the 10 is the flat seventh, or the sixth every other round: see _Groove)
};

}	// namespace


/** The groove: the bass is a syncopated pattern of two bars on the root and fifth of the Context (now and then with the flat seventh or the sixth as a passing note), played
 * a half bar at a time and a little ahead, so that its time is its own and not the one of the frames. Everything else snaps to the eighth notes of this pattern. */
void
Composer::_Groove(double now, const SoundTheme& sound, bool entering, std::vector<NoteEvent>* notes)
{
	if (entering && fGroovePos > 0)
		return;		// (the pattern goes on; the next piece is in the key of the new Context)
	const double eighth = 30.0 / sound.bpm;
	if (fGroovePos <= 0 || fGroovePos < now - 0.5) {
		fGroovePos = now + 0.1;
		fGrooveOrigin = fGroovePos;
		fGrooveSlot = 0;
		fBedBeats = 0;
	}
	const VoiceSound& voice = sound.voices[static_cast<int>(Layer::Context)];
	int bottom = -1;
	for (int note = voice.low; note <= voice.high && bottom < 0; note++) {
		if (note % 12 == fRoot)
			bottom = note;
	}
	const int piece = 4;
	if (bottom >= 0) {
		for (const GrooveStep& step : kGroove) {
			if (step.slot < fGrooveSlot || step.slot >= fGrooveSlot + piece)
				continue;
			int interval = step.interval;
			if (interval == 10 && fBedBeats % 2 == 1)
				interval = 9;
			NoteEvent note;
			note.channel = static_cast<int>(Layer::Context) + 1;
			note.note = bottom + interval;
			note.velocity = std::max(1, voice.velocity * step.strength / 100);
			note.delay = static_cast<float>(std::max(0.0, fGroovePos + (step.slot - fGrooveSlot) * eighth - now));
			note.duration = static_cast<float>(step.length * eighth * 0.9);
			note.pan = 64;
			notes->push_back(note);
		}
	}
	fGroovePos += piece * eighth;
	fGrooveSlot += piece;
	if (fGrooveSlot >= 16) {
		fGrooveSlot = 0;
		fBedBeats++;
	}
	fBedNext = fGroovePos - 0.3;
}


bool
Composer::_Voice(const Item& item, int layer, int degree, float pan, float delay, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const VoiceSound& voice = sound.voices[layer];
	// breathing room: the cooldown of the voice, and no more than eleven notes in five seconds
	if (now - fLast[layer] < voice.cooldown * sound.cooldownScale * kCooldownFactor)
		return false;
	const int busy = static_cast<int>(fStarts.size());
	if (busy >= 11)
		return false;

	const std::vector<int> pitches = ScaleNotes(fRoot, sound.scale, sound.scaleSize, voice.low, voice.high);
	if (pitches.empty())
		return false;
	// a hub low and full, a leaf light and high; the hash of the id decides the rest
	const uint32_t hash = HashOf(item.id);
	const float weight = std::min(std::log2(1.0f + std::max(degree, 0)) / 6.0f, 1.0f);
	const float t = 0.55f * Fraction(hash, 4) + 0.45f * (1.0f - weight);
	int index = static_cast<int>(std::lround(t * (pitches.size() - 1)));
	if (pitches[index] == fLastNote[layer] && pitches.size() > 1)
		index += index + 1 < static_cast<int>(pitches.size()) ? 1 : -1;

	NoteEvent note;
	note.channel = layer + 1;
	note.note = pitches[index];
	const float strength = std::max(0.55f, 1.0f - 0.07f * busy);
	note.velocity = std::max(1, std::min(127, static_cast<int>(std::lround(voice.velocity * strength * (0.9f + 0.2f * Fraction(hash, 12))))));
	if (sound.bpm > 0 && fGroovePos > 0) {
		// in the pocket: on the next eighth note of the bass pattern
		const double eighth = 30.0 / sound.bpm;
		const double on = fGrooveOrigin + std::ceil((now + delay - fGrooveOrigin) / eighth - 1e-6) * eighth;
		delay = static_cast<float>(std::max(0.0, on - now));
	}
	note.delay = delay;
	note.duration = voice.duration * sound.durationScale * (0.85f + 0.3f * Fraction(hash, 20));
	const float across = std::max(-1.0f, std::min(1.0f, pan));
	note.pan = 64 + static_cast<int>(std::lround(across * 48));
	notes->push_back(note);

	fLast[layer] = now;
	fLastNote[layer] = note.note;
	fStarts.push_back(now);
	return true;
}


std::vector<ControlStep>
ExpressionOf(const NoteEvent& note)
{
	std::vector<ControlStep> steps;
	if (!note.expressive)
		return steps;
	// the pitch: it starts below the note and slides up into it over about a tenth of a second (the same rise for every note, so that it sounds like a habit)
	const int slides = note.bend > 0.01f ? 5 : 0;
	for (int i = 0; i <= slides; i++) {
		const float t = slides > 0 ? static_cast<float>(i) / slides : 1.0f;
		const float left = note.bend * (1.0f - t) * (1.0f - t);
		steps.push_back({0.12f * t * (slides > 0 ? 1.0f : 0.0f), ControlStep::kPitchBend, 8192 - static_cast<int>(std::lround(left * 4096.0f))});
	}
	// the swell (expression, CC 11): the bow starts softly, the tone blooms within a third of a second, and a long note dies away a little at its end
	steps.push_back({0.0f, ControlStep::kExpression, 62});
	steps.push_back({0.15f, ControlStep::kExpression, 88});
	steps.push_back({0.4f, ControlStep::kExpression, 112});
	if (note.duration > 1.0f)
		steps.push_back({note.duration * 0.8f, ControlStep::kExpression, 84});
	// the vibrato: none at first, then it grows
	steps.push_back({0.0f, ControlStep::kModulation, 0});
	if (note.vibrato > 0.01f && note.duration > 0.6f) {
		steps.push_back({0.35f, ControlStep::kModulation, static_cast<int>(std::lround(127 * note.vibrato * 0.3f))});
		steps.push_back({0.55f, ControlStep::kModulation, static_cast<int>(std::lround(127 * note.vibrato * 0.65f))});
		steps.push_back({0.8f, ControlStep::kModulation, static_cast<int>(std::lround(127 * note.vibrato))});
	}
	std::stable_sort(steps.begin(), steps.end(), [](const ControlStep& a, const ControlStep& b) { return a.at < b.at; });
	return steps;
}


uint32_t
Composer::_Random()
{
	fRandom = fRandom * 1664525u + 1013904223u;
	return fRandom >> 8;
}


/** A slow, steady pulse on the root of the key, as long as the music plays: a strong stroke, then three softer ones. The first one comes at once. */
void
Composer::_Beat(double now, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const Accompaniment& other = sound.bed2;
	if (other.mode != Accompaniment::kBeat || other.beat <= 0.2f)
		return;
	if (fBeatNext <= 0 || now - fBeatNext > 3 * other.beat)
		fBeatNext = now;		// (the start, or a long pause: no catching up)
	while (now >= fBeatNext) {
		static const int kAccent[4] = {100, 55, 72, 55};
		int bottom = -1;
		for (int note = other.low; note <= other.high && bottom < 0; note++) {
			if (note % 12 == fRoot)
				bottom = note;
		}
		if (bottom >= 0) {
			NoteEvent stroke;
			stroke.channel = kAccompanimentChannel;
			stroke.note = bottom;
			stroke.velocity = std::max(1, other.velocity * kAccent[fBeatCount % 4] / 100);
			stroke.delay = static_cast<float>(std::max(0.0, fBeatNext - now));
			stroke.duration = other.duration * sound.durationScale;
			stroke.pan = 64;
			notes->push_back(stroke);
		}
		fBeatCount++;
		fBeatNext += other.beat;
	}
}


/** A phrase of three to five notes on the scale, mostly by steps, the last one held: it plays when the voices of the nodes have been quiet for a moment, and then rests for a while. */
void
Composer::_Improvise(double now, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const Improvisation& solo = sound.improv;
	if (!solo.active || now < fImproNext)
		return;
	if (!fStarts.empty() && now - fStarts.back() < 1.2) {
		fImproNext = now + 0.4;		// (a node has just sounded: after it)
		return;
	}
	const std::vector<int> pitches = ScaleNotes(fRoot, sound.scale, sound.scaleSize, solo.low, solo.high);
	if (pitches.size() < 3)
		return;
	int index = fImproNote < 0 ? static_cast<int>(pitches.size() / 2) : 0;
	if (fImproNote >= 0) {
		for (size_t i = 0; i < pitches.size(); i++) {
			if (pitches[i] <= fImproNote)
				index = static_cast<int>(i);
		}
	}
	const int count = 3 + static_cast<int>(_Random() % 3);
	double at = 0;
	for (int i = 0; i < count; i++) {
		// the steps: mostly the neighbour, sometimes the next but one, now and then the same note again; toward the middle of the register when it has gone far
		const uint32_t roll = _Random() % 100;
		int step = roll < 62 ? 1 : roll < 85 ? 2 : roll < 93 ? 0 : 3;
		const int middle = static_cast<int>(pitches.size() / 2);
		const bool up = (_Random() % 100) < (index < middle ? 62 : 38);
		index = std::max(0, std::min(static_cast<int>(pitches.size()) - 1, index + (up ? step : -step)));
		const bool last = i == count - 1;
		NoteEvent note;
		note.channel = kImprovChannel;
		note.note = pitches[index];
		note.velocity = std::max(1, solo.velocity * (last ? 80 : 90 + static_cast<int>(_Random() % 15)) / 100);
		note.delay = static_cast<float>(at);
		note.duration = solo.noteLength * (last ? 2.2f : 0.7f + 0.2f * static_cast<float>(_Random() % 4)) * sound.durationScale / 1.3f;
		note.pan = 64 + static_cast<int>(_Random() % 25) - 12;
		// (a bowed string: most notes are slid up into from below, and the long ones get a vibrato that comes in late)
		note.expressive = true;
		note.bend = (_Random() % 100) < 65 ? (last ? 1.0f : 0.6f + 0.4f * static_cast<float>(_Random() % 2)) : 0.0f;
		note.vibrato = note.duration > 1.0f ? 0.55f : 0.0f;
		notes->push_back(note);
		fImproNote = note.note;
		at += note.duration * (last ? 1.0 : 0.85);
	}
	fImproNext = now + at + solo.gapMin + (solo.gapMax - solo.gapMin) * (_Random() % 1000) / 1000.0;
}


void
Composer::Compose(const std::vector<FocusEvent>& events, const Snapshot& snapshot, double now, std::vector<NoteEvent>* notes)
{
	const SoundTheme& sound = SoundThemeAt(fTheme);
	while (!fStarts.empty() && now - fStarts.front() > 5.0)
		fStarts.pop_front();

	// there is always a Context (the default one, if there is no other): the bass is there from the first moment, in the key of C until the flight enters a Context of its own
	if (!fBed) {
		fRoot = 0;
		fContext = 0;
		fBed = true;
		fBedBeats = 0;
		_Bed(now, sound, true, notes);
	}

	for (const FocusEvent& event : events) {
		if (event.item < 0 || event.item >= snapshot.Count())
			continue;
		const Item& item = snapshot.At(event.item);
		int layer = static_cast<int>(event.layer);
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

		_Voice(item, layer, event.degree, event.pan, 0, now, sound, notes);

		if (event.layer == Layer::Node) {
			// what the Node is filed under sounds with it, one after the other like a short run: its Topic, Concept, Label and Tag (the best connected one of each, if there is any)
			float delay = 0;
			for (Layer wanted : {Layer::Topic, Layer::Concept, Layer::Label, Layer::Tag}) {
				int best = -1;
				for (int neighbor : snapshot.Neighbors(event.item)) {
					const Item& other = snapshot.At(neighbor);
					if (other.layer == wanted && (best < 0 || other.degree > snapshot.At(best).degree))
						best = neighbor;
				}
				if (best < 0)
					continue;
				delay += 0.45f;
				_Voice(snapshot.At(best), static_cast<int>(wanted), snapshot.At(best).degree, event.pan, delay, now, sound, notes);
			}
		}
	}

	// the bass goes on, whatever happens (a new Context has just made its own bed: then it is not due); after a change of the theme it is an entrance
	if (fBed && now >= fBedNext) {
		_Bed(now, sound, fRestarted, notes);
		fRestarted = false;
	}
	if (fBed) {
		_Beat(now, sound, notes);
		_Improvise(now, sound, notes);
	}
}

}	// namespace flow
}	// namespace sen
