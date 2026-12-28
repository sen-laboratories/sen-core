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
const int kRyukyu[] = {0, 4, 5, 7, 11};		// the bright pentatonic scale of the Okinawan islands: a major third and a leading note, light and curious
const int kAeolian[] = {0, 2, 3, 5, 7, 8, 10};	// natural minor: Afterglow, in E

// Afterglow: Em9 - Cmaj7 - Gmaj7(add9) - D/F# - Am9, two bars each at 68 beats a minute. The bass is a pedal between E2 and A2 (the E stays under the Cmaj7).
const Chord kAfterglowChords[] = {
	/* Em9      */ {40, {55, 59, 62, 66}, {59, 64, 67}, {52, 59, 64, 66, 67, 71}},
	/* Cmaj7/E  */ {40, {48, 55, 59, 64}, {60, 64, 71}, {55, 60, 64, 67, 71, 72}},
	/* Gmaj7add9*/ {43, {59, 62, 66, 69}, {59, 62, 67}, {55, 59, 62, 66, 69, 71}},
	/* D/F#     */ {42, {57, 62, 64, 66}, {57, 62, 66}, {54, 57, 62, 64, 66, 69}},
	/* Am9      */ {45, {55, 60, 64, 71}, {60, 64, 69}, {57, 60, 64, 67, 69, 71}},
};

// (program, volume, reverb, pan, chorus, modulation, attack, filter)
const Arrangement kAfterglow = {4, 68.0f, 2, kAfterglowChords, 5, {
	/* Context  Fretless Bass        */ {35, 96, 68, 64, 0, 20},
	/* Topic    Electric Piano 1     */ {4, 104, 94, 64, 52, 54},
	/* Concept  String Ensemble 1    */ {48, 82, 104, 70, 0, 30},
	/* Label    Overdriven Guitar    */ {29, 84, 116, 74, 60, 0},
	/* Tag      Guitar Harmonics     */ {31, 72, 108, 84, 0, 0},
	/* Node     Steel Guitar         */ {25, 90, 84, 48, 0, 0},
	/* echo 1: left, soft and dark   */ {29, 52, 127, 34, 88, 0, 2000, -2000},
	/* echo 2: right, further away   */ {29, 34, 127, 98, 90, 0, 2400, -2600},
	/* harmony below the lead        */ {29, 64, 120, 48, 0, 0, 800, -900}},
	/* the Suitcase tremolo of the piano */ {2, 3.8f, 56, 127, 1.9f, 40, 88},
	{0.75f, 1.5f}, {0.58f, 0.42f}};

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
	{"Cathedral", kDorian, 7, kReverbCavern, 1.2f, 1.45f, {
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
	// Asian (Zen): East Asian instruments of General MIDI on a bright pentatonic scale, high and playful: a light Taiko beat, and a Flute that runs short phrases between the notes of the nodes
	// (the plucked strings and the bells are kept soft: the small SoundFont has sharp attacks there)
	{"Asian (Zen)", kRyukyu, 5, kReverbBallroom, 1.3f, 1.3f, {
		/* Context  New Age Pad       */ {88, 48, 65, 40, 9.0f, 8.0f, 64, 100},
		/* Topic    Shakuhachi        */ {77, 60, 77, 50, 5.0f, 3.0f, 84, 100},
		/* Concept  Dulcimer          */ {15, 67, 86, 46, 4.0f, 2.4f, 80, 100},
		/* Label    Tinkle Bell       */ {112, 79, 96, 40, 2.2f, 1.6f, 70, 105},
		/* Tag      Kalimba           */ {108, 79, 96, 42, 1.4f, 1.2f, 74, 100},
		/* Node     Koto              */ {107, 62, 88, 52, 3.0f, 0.9f, 90, 100}},
		/* Taiko: a stroke for every Context, and a light, steady beat */ {116, Accompaniment::kBeat, 43, 54, 44, 2.0f, 104, 110, 2.4f}, 0.0f,
		/* the Flute, high and quick: little runs of notes between the notes of the nodes */ {true, 73, 76, 94, 54, 0.55f, 1.5f, 4.0f, 82, 108}, 0.0f,
		/* every voice starts on a quarter of a stroke of the Taiko: one rhythm */ 4},
	// Deep Space: synthesizer pads and a round sub-bass with hushed piano keys; a vast reverb, slow notes that cross-fade
	{"Deep Space", kLydian, 7, kReverbDungeon, 1.2f, 1.4f, {
		/* Context  Synth Bass 2      */ {39, 36, 47, 46, 6.0f, 5.0f, 78, 80},
		/* Topic    Synth Strings 1   */ {50, 48, 65, 46, 5.0f, 3.0f, 84, 105},
		/* Concept  Choir Pad         */ {91, 60, 77, 40, 4.0f, 2.4f, 78, 110},
		/* Label    Echoes            */ {102, 72, 88, 40, 2.2f, 1.6f, 74, 110},
		/* Tag      Rain              */ {96, 79, 96, 38, 1.4f, 1.2f, 74, 100},
		/* Node     Piano, hushed     */ {0, 55, 84, 50, 3.0f, 0.9f, 84, 80}},
		/* Sweep Pad, with the bed */ {95, Accompaniment::kWithBed, 48, 59, 40, 7.0f, 80, 110, 0.0f}, 0.0f, {false, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0, 0}},
	// Warm Groove: a bass that plays four patterns of two bars with ghost notes, octave jumps and a fill, swung eighth notes at 108 beats a minute, muted guitar chops on the offbeats
	// (the drive), a Rhodes and a vibraphone, organ swells, a jazz guitar and marimba plucks, all a little off the beat and in waves of louder and softer bars; a tight room
	{"Warm Groove", kMixolydian, 7, kReverbBallroom, 1.0f, 0.9f, {
		/* Context  Electric Bass (Finger) */ {33, 36, 59, 90, 1.0f, 4.0f, 84, 40},
		/* Topic    Drawbar Organ          */ {16, 48, 65, 46, 4.0f, 3.0f, 84, 65},
		/* Concept  Jazz Guitar            */ {26, 60, 77, 62, 1.4f, 2.4f, 88, 50},
		/* Label    Vibraphone             */ {11, 72, 88, 62, 1.8f, 1.6f, 90, 65},
		/* Tag      Marimba                */ {12, 72, 90, 58, 0.9f, 1.2f, 86, 45},
		/* Node     Electric Piano 1       */ {4, 55, 84, 58, 1.8f, 0.9f, 90, 45}},
		/* Muted Guitar: the chops on the offbeats */ {28, Accompaniment::kWithBed, 55, 67, 54, 0.3f, 82, 35, 0.0f}, 108.0f,
		/* the Piano, soft, that frames the groove: a chord on the first beat of a round, an answer on the third, a pickup before a fill */ {true, 0, 52, 84, 50, 0.0f, 0.0f, 0.0f, 92, 55, false}},
	// Afterglow (ambient prog), after the addendum of the specification, where it is still called Epic: a singing fretless bass as a pedal, a Rhodes with the Suitcase tremolo, chamber strings, rolling steel guitar
	// arpeggios, glassy harmonics and a sung lead on the overdriven guitar with a ping-pong echo, in a cavern. It is written out (kAfterglow): its own key, chords and tempo.
	// (the strength of a voice is the top of its range, see _ArrangedVoice; the Context rests one bar, which is how often the pedal is struck)
	// The levels are those of the addendum.
	{"Afterglow", kAeolian, 7, kReverbCavern, 1.0f, 1.0f, {
		/* Context  Fretless Bass      */ {35, 40, 45, 72, 3.7f, 3.53f, 96, 68},
		/* Topic    Electric Piano 1   */ {4, 48, 71, 68, 6.0f, 6.6f, 104, 94},
		/* Concept  String Ensemble 1  */ {48, 55, 76, 60, 5.0f, 6.5f, 82, 104},
		/* Label    Overdriven Guitar  */ {29, 76, 88, 98, 4.0f, 4.4f, 84, 116},
		/* Tag      Guitar Harmonics   */ {31, 76, 91, 52, 3.0f, 1.5f, 72, 108},
		/* Node     Steel Guitar       */ {25, 52, 79, 56, 3.0f, 2.0f, 90, 84}},
		{0, Accompaniment::kNone, 0, 0, 0, 0.0f, 0, 0, 0.0f}, 0.0f, {false, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0, 0}, 0.0f, 0, &kAfterglow},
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


ChannelSetup
SetupOf(const SoundTheme& theme, int channel)
{
	const int index = channel - 1;
	if (index < 0 || index >= kChannelCount)
		return ChannelSetup();
	if (theme.arrangement != nullptr)
		return theme.arrangement->channels[index];
	ChannelSetup setup;
	if (index < 6) {
		setup.program = theme.voices[index].program;
		setup.volume = theme.voices[index].volume;
		setup.reverbSend = theme.voices[index].reverbSend;
	} else if (channel == kAccompanimentChannel) {
		setup.program = theme.bed2.program;
		setup.volume = theme.bed2.volume;
		setup.reverbSend = theme.bed2.reverbSend;
	} else if (channel == kImprovChannel) {
		setup.program = theme.improv.program;
		setup.volume = theme.improv.active ? theme.improv.volume : 0;
		setup.reverbSend = theme.improv.reverbSend;
	}
	return setup;
}


std::vector<std::pair<int, int>>
SetupControls(const ChannelSetup& setup)
{
	std::vector<std::pair<int, int>> controls = {{93, setup.chorus}, {1, setup.modulation}, {11, 127}};
	// an offset of a generator of the SoundFont as the NRPN of SoundFont 2: 99 = 120, 98 = the generator, the value around 8192 in the data entry
	const auto offset = [&](int generator, int amount) {
		const int value = 8192 + amount / 2;		// (both generators count in steps of 2)
		controls.insert(controls.end(), {{99, 120}, {98, generator}, {38, value & 0x7f}, {6, (value >> 7) & 0x7f}});
	};
	offset(34, setup.attack);		// attackVolEnv
	offset(8, setup.filter);		// initialFilterFc
	return controls;
}


void
LfoValues(const Lfo& lfo, double seconds, int* expression, int* pan)
{
	const double turn = 2 * 3.14159265358979;
	const auto wave = [&](float hertz, int low, int high) {
		return static_cast<int>(std::lround((low + high) / 2.0 + (high - low) / 2.0 * std::sin(seconds * hertz * turn)));
	};
	*expression = wave(lfo.tremoloHz, lfo.expressionLow, lfo.expressionHigh);
	*pan = wave(lfo.panHz, lfo.panLow, lfo.panHigh);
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
	const size_t firstNote = notes->size();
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
	// (the notes of the bed too start on the parts of the beat, in a theme that has one)
	for (size_t i = firstNote; i < notes->size(); i++)
		(*notes)[i].delay = static_cast<float>(std::max(0.0, _Snap(now + (*notes)[i].delay, sound) - now));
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

/** the patterns of two bars (intervals above the root; 12 is the octave): the first is the plain one, the others are busier with ghost notes and passing notes, the last is a fill into the next round */
const GrooveStep kGrooveA[] = {
	{0, 0, 100, 1.6f}, {3, 0, 78, 1.0f}, {5, 7, 84, 1.0f}, {7, 0, 72, 0.8f},
	{8, 0, 96, 1.6f}, {11, 0, 78, 1.0f}, {13, 7, 84, 1.0f}, {14, 10, 76, 0.9f},		// (the 10 is the flat seventh, or the sixth every other round: see _Groove)
};
const GrooveStep kGrooveB[] = {
	{0, 0, 100, 1.4f}, {2, 0, 52, 0.4f}, {3, 0, 80, 1.0f}, {5, 7, 84, 1.0f}, {6, 10, 62, 0.5f},
	{8, 0, 96, 1.4f}, {10, 12, 74, 0.7f}, {11, 7, 78, 1.0f}, {13, 0, 80, 1.0f}, {14, 9, 72, 0.9f},
};
const GrooveStep kGrooveC[] = {
	{0, 0, 100, 1.6f}, {3, 7, 80, 1.0f}, {4, 0, 54, 0.4f}, {5, 0, 82, 1.0f}, {7, 10, 70, 0.8f},
	{8, 0, 96, 1.2f}, {9, 0, 52, 0.4f}, {11, 0, 80, 1.0f}, {12, 7, 78, 1.0f}, {14, 5, 74, 0.8f},
};
const GrooveStep kGrooveFill[] = {
	{0, 0, 100, 1.6f}, {3, 0, 78, 1.0f}, {5, 7, 84, 1.0f}, {7, 0, 72, 0.8f},
	{8, 0, 96, 1.0f}, {10, 7, 80, 0.8f}, {11, 9, 76, 0.8f}, {12, 10, 78, 0.8f}, {13, 12, 84, 0.8f}, {14, 10, 76, 0.7f}, {15, 7, 80, 0.8f},
};
struct GroovePattern {
	const GrooveStep*	steps;
	int					count;
};
const GroovePattern kGroovePatterns[] = {
	{kGrooveA, sizeof(kGrooveA) / sizeof(kGrooveA[0])}, {kGrooveB, sizeof(kGrooveB) / sizeof(kGrooveB[0])},
	{kGrooveC, sizeof(kGrooveC) / sizeof(kGrooveC[0])}, {kGrooveFill, sizeof(kGrooveFill) / sizeof(kGrooveFill[0])}};

/** the slow wave of intensity of a theme (about a minute): 1 for a theme without one */
inline float
SwellOf(double now, const SoundTheme& sound)
{
	return sound.swell <= 0 ? 1.0f : 1.0f + sound.swell * static_cast<float>(std::sin(now * 2 * 3.14159265358979 / 52.0));
}

/** the bars get louder and softer in a slow wave: the weight of the round */
inline float
RoundWeight(int round)
{
	static const float kWeights[4] = {0.9f, 1.0f, 1.08f, 0.95f};
	return kWeights[((round % 4) + 4) % 4];
}

}	// namespace


/** The time of an eighth note of the groove as a player would play it: the offbeats (the odd eighths) a little late, which swings, and every note a little earlier or later than the grid. */
double
Composer::_Feel(double on, long long grid, double jitter, const SoundTheme& sound)
{
	const double eighth = 30.0 / sound.bpm;
	const double swing = (grid % 2 != 0) ? 0.11 * eighth : 0.0;
	return on + swing + jitter * ((_Random() % 2001) / 1000.0 - 1.0);
}


/** The groove: the bass plays patterns of two bars on the root and fifth of the Context (with ghost notes, passing notes, an octave now and then and a fill after every third round),
 * played a half bar at a time and a little ahead, so that its time is its own and not the one of the frames. The offbeats are swung, nothing is quite on the grid, the bars get louder
 * and softer in a wave, and a muted guitar chops on the offbeats (the drive). Everything else snaps to the eighth notes of this pattern. */
void
Composer::_Groove(double now, const SoundTheme& sound, bool entering, std::vector<NoteEvent>* notes)
{
	if (entering && fGroovePos > 0)
		return;		// (the pattern goes on; the next piece is in the key of the new Context)
	const double eighth = 30.0 / sound.bpm;
	bool intro = false;
	if (fGroovePos <= 0 || fGroovePos < now - 0.5) {
		fGroovePos = now + 0.1;
		fGrooveOrigin = fGroovePos;
		fGrooveSlot = 0;
		fBedBeats = 0;
		fGroovePattern = 0;
		intro = true;
	}
	const VoiceSound& voice = sound.voices[static_cast<int>(Layer::Context)];
	int bottom = -1;
	for (int note = voice.low; note <= voice.high && bottom < 0; note++) {
		if (note % 12 == fRoot)
			bottom = note;
	}
	const int piece = 4;
	const float weight = RoundWeight(fBedBeats);
	const double origin = fGrooveOrigin;
	auto gridOf = [&](int slot) { return static_cast<long long>(std::llround((fGroovePos + (slot - fGrooveSlot) * eighth - origin) / eighth)); };
	if (bottom >= 0) {
		const GroovePattern& pattern = kGroovePatterns[fGroovePattern];
		for (int i = 0; i < pattern.count; i++) {
			const GrooveStep& step = pattern.steps[i];
			if (step.slot < fGrooveSlot || step.slot >= fGrooveSlot + piece)
				continue;
			int interval = step.interval;
			if (interval == 10 && fBedBeats % 2 == 1)
				interval = 9;
			NoteEvent note;
			note.channel = static_cast<int>(Layer::Context) + 1;
			note.note = bottom + interval;
			const float human = 0.93f + 0.14f * static_cast<float>(_Random() % 1000) / 1000.0f;
			note.velocity = std::max(1, std::min(static_cast<int>(voice.velocity * 1.1f), static_cast<int>(std::lround(voice.velocity * step.strength / 100.0f * weight * human))));
			// (a bass that sits a little behind the beat)
			const double on = _Feel(fGroovePos + (step.slot - fGrooveSlot) * eighth + 0.006, gridOf(step.slot), 0.010, sound);
			note.delay = static_cast<float>(std::max(0.0, on - now));
			note.duration = static_cast<float>(step.length * eighth * 0.9);
			note.pan = 64;
			notes->push_back(note);
		}
	}
	// the chops of the muted guitar: the backbeat (the third and the seventh eighth of a bar) always, the other offbeats now and then and softly; a third and a flat seventh
	const Accompaniment& chops = sound.bed2;
	if (chops.mode == Accompaniment::kWithBed && chops.program > 0) {
		int third = -1, seventh = -1;
		for (int note = chops.low; note <= chops.high; note++) {
			if (third < 0 && note % 12 == (fRoot + 4) % 12)
				third = note;
			if (seventh < 0 && note % 12 == (fRoot + 10) % 12)
				seventh = note;
		}
		for (int slot = fGrooveSlot; slot < fGrooveSlot + piece && third >= 0 && seventh >= 0; slot++) {
			const int inBar = slot % 8;
			int chance = 0, strength = 0;
			switch (inBar) {
				case 2: case 6: chance = 100; strength = 100; break;
				case 3: chance = 35; strength = 55; break;
				case 5: chance = 30; strength = 50; break;
				case 7: chance = 45; strength = 58; break;
				case 1: chance = 20; strength = 48; break;
				default: break;
			}
			if (chance == 0 || static_cast<int>(_Random() % 100) >= chance)
				continue;
			const double on = _Feel(fGroovePos + (slot - fGrooveSlot) * eighth, gridOf(slot), 0.014, sound);
			for (int k = 0; k < 2; k++) {
				NoteEvent chop;
				chop.channel = kAccompanimentChannel;
				chop.note = k == 0 ? third : seventh;
				chop.velocity = std::max(1, std::min(127, static_cast<int>(std::lround(chops.velocity * strength / 100.0f * weight * (0.9f + 0.2f * static_cast<float>(_Random() % 1000) / 1000.0f)))));
				chop.delay = static_cast<float>(std::max(0.0, on + k * 0.012 - now));
				chop.duration = static_cast<float>(eighth * 0.6);
				chop.pan = 54;
				notes->push_back(chop);
			}
		}
	}
	// the piano frames the groove, soft: a chord on the first beat of a round (an arpeggio when the groove begins), a lighter answer on the third beat now and then, and two notes that
	// rise into the next round before a fill
	const Improvisation& piano = sound.improv;
	if (piano.active && !piano.phrases) {
		const auto above = [](int pitchClass, int low) {
			int note = low;
			while (((note % 12) + 12) % 12 != ((pitchClass % 12) + 12) % 12)
				note++;
			return note;
		};
		const int r = above(fRoot, piano.low);
		const int third = above(fRoot + 4, r + 9);
		const auto play = [&](int slot, int pitch, float strength, double extra, double length, int pan) {
			NoteEvent note;
			note.channel = kImprovChannel;
			note.note = pitch;
			const float human = 0.9f + 0.1f * static_cast<float>(_Random() % 1000) / 1000.0f;
			note.velocity = std::max(1, std::min(static_cast<int>(piano.velocity * 1.15f), static_cast<int>(std::lround(piano.velocity * strength * weight * human))));
			const double on = _Feel(fGroovePos + (slot - fGrooveSlot) * eighth + 0.004 + extra, gridOf(slot), 0.012, sound);
			note.delay = static_cast<float>(std::max(0.0, on - now));
			note.duration = static_cast<float>(length);
			note.pan = pan;
			notes->push_back(note);
		};
		for (int slot = fGrooveSlot; slot < fGrooveSlot + piece; slot++) {
			if (slot == 0) {
				// (the chord: root, fifth, flat seventh, third on top; rolled a little from below, and when the groove begins, spread like a harp)
				const int chord[4] = {r, r + 7, r + 10, third};
				for (int k = 0; k < 4; k++)
					play(0, chord[k], k == 3 ? 0.9f : 1.0f, k * (intro ? 0.16 : 0.022), eighth * (intro ? 9.0 : 7.0), 58 + k * 3);
			} else if (slot == 8 && (_Random() % 100) < 55) {
				play(8, r + 10, 0.75f, 0.0, eighth * 3.0, 62);
				play(8, third, 0.7f, 0.02, eighth * 3.0, 66);
			} else if (slot == 14 && fGroovePattern == 3) {
				play(14, third + 3 > piano.high ? third : third + 3, 0.8f, 0.0, eighth * 1.2, 68);
				play(15, r + 19 > piano.high ? r + 12 : r + 19, 0.85f, 0.0, eighth * 1.4, 70);
			}
		}
	}
	fGroovePos += piece * eighth;
	fGrooveSlot += piece;
	if (fGrooveSlot >= 16) {
		fGrooveSlot = 0;
		fBedBeats++;
	}
	if (fGrooveSlot == 0) {
		// the next round: every fourth one has a fill at its end, else one of the three patterns (the plain one the most)
		if (fBedBeats % 4 == 3)
			fGroovePattern = 3;
		else {
			const uint32_t pick = _Random() % 10;
			fGroovePattern = pick < 4 ? 0 : pick < 7 ? 1 : 2;
		}
	}
	fBedNext = fGroovePos - 0.3;
}


bool
Composer::_Voice(const Item& item, int layer, int degree, float pan, float delay, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const VoiceSound& voice = sound.voices[layer];
	// breathing room: the cooldown of the voice, and no more than nine notes in five seconds
	if (now - fLast[layer] < voice.cooldown * sound.cooldownScale * kCooldownFactor)
		return false;
	const int busy = static_cast<int>(fStarts.size());
	if (busy >= 9)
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
	note.velocity = std::max(1, std::min(127, static_cast<int>(std::lround(voice.velocity * strength * SwellOf(now, sound) * (0.9f + 0.2f * Fraction(hash, 12))))));
	bool swung = false;
	if (sound.bpm > 0 && fGroovePos > 0) {
		// in the pocket: on the next eighth note of the bass pattern, swung and a little off the grid; the bars are louder and softer in a wave
		const double eighth = 30.0 / sound.bpm;
		const long long grid = static_cast<long long>(std::ceil((now + delay - fGrooveOrigin) / eighth - 1e-6));
		const double on = _Feel(fGrooveOrigin + grid * eighth, grid, 0.018, sound);
		delay = static_cast<float>(std::max(0.0, on - now));
		note.velocity = std::max(1, std::min(127, static_cast<int>(std::lround(note.velocity * RoundWeight(fBedBeats)))));
		swung = true;
	}
	if (!swung)
		delay = static_cast<float>(std::max(0.0, _Snap(now + delay, sound) - now));
	note.delay = delay;
	note.duration = voice.duration * sound.durationScale * (0.85f + 0.3f * Fraction(hash, 20));
	const float across = std::max(-1.0f, std::min(1.0f, pan));
	note.pan = 64 + static_cast<int>(std::lround(across * 48));
	notes->push_back(note);
	// a groove plays richer than one line: the guitar and the Rhodes now and then add a second note of the scale (a third above) a moment later and softer
	if (swung && (layer == 2 || layer == 5) && pitches.size() > 3 && (_Random() % 100) < 30) {
		const size_t above = std::min(static_cast<size_t>(index) + 2, pitches.size() - 1);
		if (pitches[above] != note.note) {
			NoteEvent second = note;
			second.note = pitches[above];
			second.velocity = std::max(1, note.velocity * 7 / 10);
			second.delay = note.delay + 0.03f;
			second.duration = note.duration * 0.85f;
			notes->push_back(second);
		}
	}

	fLast[layer] = now;
	fLastNote[layer] = note.note;
	fStarts.push_back(now);
	return true;
}


std::vector<ControlStep>
ExpressionOf(const NoteEvent& note)
{
	std::vector<ControlStep> steps;
	if (note.lead) {
		// the pick: full before the note begins, then it settles within a sixth of a second
		steps.push_back({0.0f, ControlStep::kExpression, 122});
		for (int i = 1; i <= 4; i++)
			steps.push_back({0.04f * i, ControlStep::kExpression, 122 - 5 * i});
		// the bend up into the note, eased
		const int slides = note.bend > 0.01f ? 6 : 0;
		for (int i = 0; i <= slides; i++) {
			const float t = slides > 0 ? static_cast<float>(i) / slides : 1.0f;
			const float left = note.bend * (1.0f - t) * (1.0f - t);
			steps.push_back({slides > 0 ? note.bendTime * t : 0.0f, ControlStep::kPitchBend, 8192 - static_cast<int>(std::lround(left * 4096.0f))});
		}
		// the vibrato: none at the pick, it blooms from a quarter of a second on
		const int deep = static_cast<int>(std::lround(127 * note.vibrato));
		steps.push_back({0.0f, ControlStep::kModulation, 0});
		steps.push_back({0.25f, ControlStep::kModulation, deep / 4});
		steps.push_back({0.4f, ControlStep::kModulation, deep * 2 / 3});
		steps.push_back({0.55f, ControlStep::kModulation, deep});
		// the tail eases out over the last 0.4 seconds
		const float release = std::min(0.4f, note.duration * 0.4f);
		for (int i = 0; i <= 4; i++)
			steps.push_back({note.duration - release * (1.0f - i / 4.5f), ControlStep::kExpression, 102 - 17 * i});
		std::stable_sort(steps.begin(), steps.end(), [](const ControlStep& a, const ControlStep& b) { return a.at < b.at; });
		return steps;
	}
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
	// (what would come after the note is over is left out: a short note gets the beginning of the swell only)
	steps.erase(std::remove_if(steps.begin(), steps.end(), [&](const ControlStep& step) { return step.at > note.duration * 0.9f; }), steps.end());
	std::stable_sort(steps.begin(), steps.end(), [](const ControlStep& a, const ControlStep& b) { return a.at < b.at; });
	return steps;
}


double
Composer::_Snap(double time, const SoundTheme& sound) const
{
	const Accompaniment& other = sound.bed2;
	if (sound.beatSnap <= 0 || other.mode != Accompaniment::kBeat || other.beat <= 0.2f || fBeatOrigin < 0)
		return time;
	const double grid = other.beat / sound.beatSnap;
	return fBeatOrigin + std::ceil((time - fBeatOrigin) / grid - 1e-6) * grid;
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
	if (fBeatNext <= 0 || now - fBeatNext > 3 * other.beat) {
		fBeatNext = now;		// (the start, or a long pause: no catching up)
		fBeatOrigin = now;
	}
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
			stroke.velocity = std::max(1, std::min(127, static_cast<int>(std::lround(other.velocity * kAccent[fBeatCount % 4] / 100.0f * SwellOf(now, sound)))));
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
	if (!solo.active || !solo.phrases || now < fImproNext)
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
	const int count = 4 + static_cast<int>(_Random() % 4);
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
		note.velocity = std::max(1, std::min(127, static_cast<int>(std::lround(solo.velocity * (last ? 80 : 90 + static_cast<int>(_Random() % 15)) / 100.0f * SwellOf(now, sound)))));
		// (in a theme with a beat the notes of the phrase start on its parts)
		at = _Snap(now + at, sound) - now;
		note.delay = static_cast<float>(at);
		note.duration = solo.noteLength * (last ? 2.2f : 0.7f + 0.2f * static_cast<float>(_Random() % 4)) * sound.durationScale / 1.3f;
		note.pan = 64 + static_cast<int>(_Random() % 25) - 12;
		// (a bowed string: most notes are slid up into from below, and the long ones get a vibrato that comes in late)
		note.expressive = solo.expressive;
		if (solo.expressive) {
			note.bend = (_Random() % 100) < 60 ? (last ? 0.7f : 0.4f) : 0.0f;
			note.vibrato = note.duration > 1.0f ? 0.55f : 0.0f;
		}
		notes->push_back(note);
		fImproNote = note.note;
		at += note.duration * (last ? 1.0 : 0.85);
	}
	fImproNext = now + at + solo.gapMin + (solo.gapMax - solo.gapMin) * (_Random() % 1000) / 1000.0;
}


float
Composer::_OnGrid(double now, float delay, const Arrangement& arrangement) const
{
	const double sixteenth = 15.0 / arrangement.tempo;
	const double on = fOrigin + std::ceil((now + delay - fOrigin) / sixteenth - 1e-6) * sixteenth;
	return static_cast<float>(std::max(0.0, on - now));
}


/** The pedal of the Context: the bass of the chord, struck again with every bar, softer in the second bar of a chord. */
void
Composer::_Pedal(float delay, bool strong, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const VoiceSound& voice = sound.voices[static_cast<int>(Layer::Context)];
	NoteEvent note;
	note.channel = static_cast<int>(Layer::Context) + 1;
	note.note = sound.arrangement->chords[fChord].bass;
	note.velocity = strong ? voice.velocity : voice.velocity - 10;
	note.delay = delay;
	note.duration = voice.duration;
	note.pan = sound.arrangement->channels[note.channel - 1].pan;
	notes->push_back(note);
}


/** The lead: one note of the chord, near the one before, so that it sings a line; then its two echoes, and a second guitar below when several Labels come together. */
void
Composer::_Lead(uint32_t hash, float delay, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const Arrangement& arrangement = *sound.arrangement;
	const bool cluster = now - fLeadAsked < 3.0;
	fLeadAsked = now;
	const VoiceSound& voice = sound.voices[static_cast<int>(Layer::Label)];
	const double start = now + delay;
	if (start < fLeadUntil || now - fLast[static_cast<int>(Layer::Label)] < voice.cooldown * sound.cooldownScale * kCooldownFactor)
		return;

	const Chord& chord = arrangement.chords[fChord];
	std::vector<int> tones;		// the notes of the chord in the register of the lead
	for (int note = voice.low; note <= voice.high; note++) {
		bool inChord = false;
		for (int tone : chord.topic)
			inChord = inChord || note % 12 == tone % 12;
		if (inChord || note % 12 == chord.bass % 12)
			tones.push_back(note);
	}
	if (tones.empty())
		return;
	// (the next note of the chord above or below the last one, sometimes the one after it; the line turns back at the ends of the register)
	int index = static_cast<int>(hash % tones.size());
	if (fLeadNote >= 0) {
		int above = 0;
		while (above < static_cast<int>(tones.size()) && tones[above] <= fLeadNote)
			above++;
		int below = static_cast<int>(tones.size()) - 1;
		while (below >= 0 && tones[below] >= fLeadNote)
			below--;
		const int leap = static_cast<int>((hash >> 8) % 4) == 0 ? 1 : 0;
		bool up = ((hash >> 12) & 1) != 0;
		if (above >= static_cast<int>(tones.size()))
			up = false;
		if (below < 0)
			up = true;
		index = up ? std::min(above + leap, static_cast<int>(tones.size()) - 1) : std::max(below - leap, 0);
	}

	NoteEvent note;
	note.channel = static_cast<int>(Layer::Label) + 1;
	note.note = tones[index];
	note.velocity = 82 + static_cast<int>(std::lround(16 * Fraction(hash, 12)));		// (strong, for the picked sample)
	note.delay = delay;
	note.duration = voice.duration * (0.8f + 0.4f * Fraction(hash, 20));
	note.pan = arrangement.channels[note.channel - 1].pan;
	note.lead = true;
	note.bend = (hash >> 4) % 3 == 0 ? 2.0f : 1.0f;
	note.bendTime = 0.25f + 0.13f * Fraction(hash, 6);
	note.vibrato = (70 + 12 * Fraction(hash, 9)) / 127.0f;
	notes->push_back(note);

	const float beat = 60.0f / arrangement.tempo;
	const int echoes[2] = {kEchoChannel, kEcho2Channel};
	for (int i = 0; i < 2; i++) {
		NoteEvent echo = note;
		echo.channel = echoes[i];
		echo.velocity = std::max(1, static_cast<int>(std::lround(note.velocity * arrangement.echoStrength[i])));
		echo.delay = note.delay + arrangement.echoBeats[i] * beat;
		echo.pan = arrangement.channels[echo.channel - 1].pan;
		notes->push_back(echo);
	}
	if (cluster) {
		// a diatonic third below; a fifth when the progression is at home
		const std::vector<int> scale = ScaleNotes(arrangement.root, sound.scale, sound.scaleSize, note.note - 12, note.note);
		const int steps = fChord == 0 ? 4 : 2;
		if (static_cast<int>(scale.size()) > steps) {
			NoteEvent harmony = note;
			harmony.channel = kHarmonyChannel;
			harmony.note = scale[scale.size() - 1 - steps];
			harmony.pan = arrangement.channels[harmony.channel - 1].pan;
			notes->push_back(harmony);
		}
	}

	fLeadNote = note.note;
	fLeadUntil = start + note.duration;
	fLast[static_cast<int>(Layer::Label)] = now;
	fStarts.push_back(now);
}


void
Composer::_ArrangedVoice(const Item& item, int layer, float pan, float delay, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const Arrangement& arrangement = *sound.arrangement;
	const uint32_t hash = HashOf(item.id);
	delay = _OnGrid(now, delay, arrangement);
	if (layer == static_cast<int>(Layer::Label)) {
		_Lead(hash, delay, now, sound, notes);
		return;
	}
	const VoiceSound& voice = sound.voices[layer];
	if (now - fLast[layer] < voice.cooldown * sound.cooldownScale * kCooldownFactor || fStarts.size() >= 9)
		return;

	const Chord& chord = arrangement.chords[fChord];
	const float across = std::max(-1.0f, std::min(1.0f, pan));
	NoteEvent note;
	note.channel = layer + 1;
	note.delay = delay;
	note.duration = voice.duration;
	note.pan = arrangement.channels[layer].pan;
	const auto strength = [&](int range, int shift) { return voice.velocity - range + static_cast<int>(std::lround(range * Fraction(hash, shift))); };
	switch (static_cast<Layer>(layer)) {
		case Layer::Topic:		// the voicing of the chord, rolled slowly from below
			note.velocity = strength(10, 12);
			for (int i = 0; i < 4; i++) {
				note.note = chord.topic[i];
				note.delay = delay + 0.09f * i;
				notes->push_back(note);
			}
			break;
		case Layer::Concept:	// the swell of the strings
			note.velocity = strength(14, 12);
			for (int tone : chord.strings) {
				note.note = tone;
				notes->push_back(note);
			}
			break;
		case Layer::Tag: {		// one glassy chime
			std::vector<int> tones;
			for (int high = voice.low; high <= voice.high; high++) {
				for (int tone : chord.topic) {
					if (high % 12 == tone % 12)
						tones.push_back(high);
				}
			}
			if (tones.empty())
				return;
			note.velocity = strength(10, 12);
			note.note = tones[hash % tones.size()];
			note.pan = std::max(0, std::min(127, arrangement.channels[layer].pan + static_cast<int>(std::lround(across * 24))));
			notes->push_back(note);
			break;
		}
		default: {				// a fingerpicked figure of four notes, by turns slow (on the eighths) and quick (on the sixteenths); the next one goes on from here, so that nodes that pass together roll
			static const int kPick[4] = {0, 2, 1, 3};
			const bool slow = fArpeggio % 2 == 0;
			const double step = (slow ? 30.0 : 15.0) / arrangement.tempo;
			const float ring = voice.duration * (slow ? 1.0f : 0.7f);
			const int top = voice.velocity;
			note.pan = 64 + static_cast<int>(std::lround(across * 48));
			for (int i = 0; i < 4; i++) {
				note.note = chord.node[(fArpeggio + kPick[i]) % 6];
				note.velocity = i == 0 ? top - static_cast<int>(std::lround(6 * Fraction(hash, 12))) : top - 14 + static_cast<int>(std::lround(8 * Fraction(hash, 4 * i)));
				note.delay = delay + static_cast<float>(i * step);
				note.duration = ring * (0.87f + 0.26f * Fraction(hash, 20));
				notes->push_back(note);
			}
			fArpeggio = (fArpeggio + 1) % 6;
			break;
		}
	}
	fLast[layer] = now;
	fStarts.push_back(now);
}


void
Composer::_Arranged(const std::vector<FocusEvent>& events, const Snapshot& snapshot, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes)
{
	const Arrangement& arrangement = *sound.arrangement;
	const double bar = 240.0 / arrangement.tempo;
	fRoot = arrangement.root;

	// the start, and after a change of the theme or a long pause: the progression begins at home
	if (fOrigin < 0 || now - fOrigin - fBar * bar > 3 * bar) {
		fOrigin = now;
		fBar = 0;
		fChordBar = 0;
		fChord = 0;
		fMoveOn = false;
		fBed = true;
		fRestarted = false;
		fLeadUntil = 0;
		fLeadNote = -1;
		fBedBeats = 0;
		_Pedal(0, true, sound, notes);
	}
	// (a bar is prepared a little before it begins, so that its pedal is on time)
	const long at = static_cast<long>((now + 0.1 - fOrigin) / bar);
	if (at > fBar) {
		fBar = at;
		if (fMoveOn || fBar - fChordBar >= arrangement.barsPerChord) {
			fChord = (fChord + 1) % arrangement.chordCount;
			fChordBar = fBar;
			fMoveOn = false;
		}
		const float delay = static_cast<float>(std::max(0.0, fOrigin + fBar * bar - now));
		_Pedal(delay, fBar == fChordBar, sound, notes);
	}

	for (const FocusEvent& event : events) {
		if (event.item < 0 || event.item >= snapshot.Count())
			continue;
		const Item& item = snapshot.At(event.item);
		const int layer = static_cast<int>(event.layer);
		if (layer < 0 || layer > 5)
			continue;
		if (event.layer == Layer::Context) {
			// entering another Context moves the progression on (not the one that the flight begins in)
			const uint32_t hash = HashOf(item.id);
			if (hash != fContext && now - fOrigin > bar)
				fMoveOn = true;
			fContext = hash;
			continue;
		}
		_ArrangedVoice(item, layer, event.pan, 0, now, sound, notes);
		if (event.layer != Layer::Node)
			continue;
		// what the Node is filed under follows it, one beat after the other (the best connected Topic, Concept, Label and Tag)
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
			delay += static_cast<float>(60.0 / arrangement.tempo);
			_ArrangedVoice(snapshot.At(best), static_cast<int>(wanted), event.pan, delay, now, sound, notes);
		}
	}
}


void
Composer::Compose(const std::vector<FocusEvent>& events, const Snapshot& snapshot, double now, std::vector<NoteEvent>* notes)
{
	const SoundTheme& sound = SoundThemeAt(fTheme);
	while (!fStarts.empty() && now - fStarts.front() > 5.0)
		fStarts.pop_front();

	if (sound.arrangement != nullptr) {
		_Arranged(events, snapshot, now, sound, notes);
		return;
	}

	// (the strokes of the beat are made first, so that the voices can start on its parts, and are added to the notes last)
	std::vector<NoteEvent> beat;

	// there is always a Context (the default one, if there is no other): the bass is there from the first moment, in the key of C until the flight enters a Context of its own
	if (!fBed) {
		fRoot = 0;
		fContext = 0;
		fBed = true;
		fBedBeats = 0;
		_Beat(now, sound, &beat);
		_Bed(now, sound, true, notes);
	}
	_Beat(now, sound, &beat);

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
	if (fBed)
		_Improvise(now, sound, notes);
	notes->insert(notes->end(), beat.begin(), beat.end());
}

}	// namespace flow
}	// namespace sen
