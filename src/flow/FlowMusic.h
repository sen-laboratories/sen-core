/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file FlowMusic.h
 * @brief SEN Flow: turns the nodes that pass the focal band into a few quiet notes. Plain C++, no Haiku API (FlowSound.h plays them).
 *
 * The rules (specification, 4.2 and 4.3): every layer of the graph has a voice and a register; all notes are of one scale (Lydian or Dorian), whose key comes from
 * the Context that is flown through; the pitch of a node comes from the hash of its id and its degree (a hub low, a leaf high), the pan from its place on the screen;
 * a voice has a cooldown and the velocity is lowered when many notes sound, so that a dense cluster gives a calm swell and not a wall. No brass in any theme.
 * The instruments are numbers of General MIDI (programs 0..127), which GeneralUser GS and the TimGM6mb of Haiku both have.
 */

#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

#include "FlowScene.h"

namespace sen {
namespace flow {

/** the reverbs, with the numbers of `reverb_mode` of the MIDI Kit (B_REVERB_NONE is 1) */
enum Reverb { kReverbNone = 1, kReverbCloset, kReverbGarage, kReverbBallroom, kReverbCavern, kReverbDungeon };

/** one voice of a theme: the channel of a layer (MIDI channel 1 to 6, the one of the layer index + 1) */
struct VoiceSound {
	int		program;		///< General MIDI, 0 based
	int		low, high;		///< the register (MIDI notes)
	int		velocity;		///< the usual strength 1..127
	float	duration;		///< seconds
	float	cooldown;		///< the least time between two notes of the voice, seconds; for the Context (the bass) the time between two notes of the bed, so that it never stops
	int		volume;			///< controller 7
	int		reverbSend;		///< controller 91
};

/** a second voice of the bed (MIDI channel 7), played with the bass of the Context: a pad that sounds with every note of the bed, or a single stroke when a Context is entered */
struct Accompaniment {
	enum Mode { kNone = 0, kWithBed = 1, kOnEntering = 2, kBeat = 3 };		// (kBeat: a stroke when a Context is entered and a steady, slow pulse all the while)
	int		program;		///< General MIDI, 0 based (ignored for kNone)
	int		mode;
	int		low, high;		///< the register, the root of the key is the lowest note of its pitch class in it
	int		velocity;
	float	duration;		///< seconds
	int		volume;			///< controller 7
	int		reverbSend;		///< controller 91
	float	beat;			///< kBeat: seconds between two strokes (the root of the key; every fourth is the strong one)
};

/** A voice that improvises between the notes of the nodes (MIDI channel 8): a short phrase on the scale now and then, when it has been quiet for a while, moving by steps. */
struct Improvisation {
	bool	active;
	int		program;		///< General MIDI, 0 based
	int		low, high;		///< the register
	int		velocity;
	float	noteLength;		///< seconds of a note (the last of a phrase is held longer)
	float	gapMin, gapMax;	///< seconds of rest between two phrases
	int		volume;			///< controller 7
	int		reverbSend;		///< controller 91
	bool	phrases = true;	///< false: the voice plays no phrases of its own (the groove uses the channel for its piano)
	bool	expressive = true;	///< slides into the notes and a late vibrato (a bowed string); false: the notes are plain (a keyboard)
};

inline constexpr int kAccompanimentChannel = 7;
inline constexpr int kImprovChannel = 8;
inline constexpr int kChannelCount = 9;		///< the six layers, the second voice of the bed, the improvising voice, and one more for an arranged theme
/** An arranged theme (Arrangement) has no second voice of the bed and no improvisation: their channels and the last one carry the echoes and the harmony of its lead. */
inline constexpr int kEchoChannel = 7;
inline constexpr int kEcho2Channel = 8;
inline constexpr int kHarmonyChannel = 9;		///< (not 10: that is the percussion of General MIDI)

/** How a channel is set up (FlowSound and OfflineSynth do the same with it, see SetupControls()). */
struct ChannelSetup {
	int		program = 0;		///< General MIDI, 0 based
	int		volume = 0;			///< controller 7
	int		reverbSend = 0;		///< controller 91
	int		pan = 64;			///< controller 10 (the notes of a voice of the graph bring their own)
	int		chorus = 0;			///< controller 93
	int		modulation = 0;		///< controller 1
	// Controllers 73 and 74 (attack, brightness) do nothing with GeneralUser GS. These two are offsets of generators of the SoundFont, sent as its NRPN messages:
	int		attack = 0;			///< attackVolEnv in timecents, more than 0 is a softer onset
	int		filter = 0;			///< initialFilterFc in cents, less than 0 is darker
};

/** A tremolo and auto-pan that runs by itself on a channel: expression (controller 11) and pan (controller 10) as sine waves. */
struct Lfo {
	int		channel = 0;		///< 1 based, 0: none
	float	tremoloHz = 0;
	int		expressionLow = 127, expressionHigh = 127;
	float	panHz = 0;
	int		panLow = 64, panHigh = 64;
};

/** the values of an Lfo at a time */
void LfoValues(const Lfo& lfo, double seconds, int* expression, int* pan);

/** one chord of a progression: MIDI notes in the registers of the voices */
struct Chord {
	int		bass;				///< the pedal of the Context
	int		topic[4];			///< the voicing of the keyboard
	int		strings[3];			///< the swell of the strings (the Concepts)
	int		node[6];			///< what the arpeggios of the plucked voice are picked from, ascending
};

/**
 * A theme that is written out: it has a home key of its own instead of the key of the Context, a chord progression on a tempo grid that all voices follow, and a lead
 * with echoes. The voices of the SoundTheme still say the registers, strengths, lengths and rests of the layers.
 */
struct Arrangement {
	int				root;				///< pitch class of the key
	float			tempo;				///< beats a minute; four to a bar
	int				barsPerChord;
	const Chord*	chords;
	int				chordCount;
	ChannelSetup	channels[kChannelCount];
	Lfo				lfo;
	float			echoBeats[2];		///< when the lead is heard again, in beats
	float			echoStrength[2];	///< the velocity of an echo against that of the lead
};

/** How much of the cooldown of a voice (and of the cooldown scale of its theme) counts: the themes are tuned against each other, this makes them all denser (the music was too thin on a real graph). */
inline constexpr float kCooldownFactor = 0.8f;

struct SoundTheme {
	const char*		name;
	const int*		scale;				///< the intervals above the root
	int				scaleSize;
	int				reverb;				///< a Reverb
	float			durationScale;
	float			cooldownScale;
	VoiceSound		voices[6];			///< by Layer
	Accompaniment	bed2;				///< what plays with the bass of the Context, if anything
	float			bpm;				///< 0, or the tempo of a groove: the bass is a pattern on the beat, and the notes of the other voices snap to the eighth notes
	Improvisation	improv;				///< a voice that plays along between the notes of the nodes (active = false: none)
	float			swell = 0;			///< 0, or how far the loudness of the voices rises and falls in a slow wave of about a minute (0.3: a third louder at the crest, a third softer in the trough): intensity
	int				beatSnap = 0;		///< 0, or into how many parts a stroke of the beat (bed2, kBeat) is divided: the voices start on these parts, so that everything is in the same rhythm
	const Arrangement*	arrangement = nullptr;	///< a theme that is written out (Afterglow)
};

const SoundTheme& SoundThemeAt(int index);	///< like ThemeAt(): 0 Classical, 1 Cathedral, 2 Modern, 3 Asian (Zen), 4 Deep Space, 5 Warm Groove, 6 Afterglow

/** how a channel (1 .. kChannelCount) of a theme is set up */
ChannelSetup SetupOf(const SoundTheme& theme, int channel);

/** the controller messages (number, value) beyond program, volume, reverb and pan that put a channel in the state of @p setup; also what undoes those of an arranged theme */
std::vector<std::pair<int, int>> SetupControls(const ChannelSetup& setup);

/** a note that is to sound `delay` seconds from now, for `duration` seconds */
struct NoteEvent {
	int		channel = 1;		///< 1..16
	int		note = 60;
	int		velocity = 64;
	float	delay = 0;
	float	duration = 1;
	int		pan = 64;			///< controller 10, 0..127
	// the expression of a bowed note (the improvising voice): it slides up into the note, swells from a soft bow stroke and the vibrato comes in late, as a player of a kokyu does it
	bool	expressive = false;
	float	bend = 0;			///< semitones below the note that it starts at, 0 = dead on (the range of the pitch bend is the two semitones of General MIDI)
	float	vibrato = 0;		///< 0 .. 1, how deep the vibrato (modulation wheel) becomes after about a third of a second
	// a sung lead (the guitar of Afterglow): a picked onset that settles, a bend up into the note (`bend`), a vibrato that blooms (`vibrato`) and a tail that eases out
	bool	lead = false;
	float	bendTime = 0;		///< seconds that the bend takes to reach the note
};

/** a controller that is set some time after the start of a note */
struct ControlStep {
	enum Kind { kPitchBend = 1, kModulation = 2, kExpression = 3 };
	float	at;					///< seconds after the start of the note
	int		kind;
	int		value;				///< kPitchBend 0..16383 (8192 is the middle), kModulation and kExpression 0..127
};

/** the controllers of an expressive note, in the order of time (nothing for a note that is not) */
std::vector<ControlStep> ExpressionOf(const NoteEvent& note);

/** the notes of a scale (root: a pitch class 0..11) between low and high, both included, ascending */
std::vector<int> ScaleNotes(int root, const int* scale, int size, int low, int high);

/** a stable 32 bit hash of a text (FNV 1a) */
uint32_t HashOf(const std::string& text);

/** The musician: remembers the key, when a voice sounded last and how many notes sounded lately. */
class Composer {
public:
					Composer();

	void			SetTheme(int theme) { fTheme = theme % kThemeCount; }
	int				ThemeIndex() const { return fTheme; }
	/** the pitch class of the key (0 C .. 11 B) */
	int				Root() const { return fRoot; }

	/** the bed starts again with the next frame (after a mute or a change of the theme) */
	void			Restart() { fBedNext = 0; fGroovePos = 0; fBeatNext = 0; fBeatOrigin = -1; fImproNext = 0; fRestarted = true; fOrigin = -1; }

	/** the notes for the events of one step of the scene; @p now is a clock in seconds that goes on while the flight is paused (the bass does not stop) */
	void			Compose(const std::vector<FocusEvent>& events, const Snapshot& snapshot, double now, std::vector<NoteEvent>* notes);

private:
	void			_Bed(double now, const SoundTheme& sound, bool entering, std::vector<NoteEvent>* notes);
	/** one note of the voice of a layer for an item, if the voice is not resting; true if it sounds */
	/** the bass pattern of a groove: the next piece of it (a half bar), played ahead of time so that it stays on the beat */
	void			_Groove(double now, const SoundTheme& sound, bool entering, std::vector<NoteEvent>* notes);
	/** the steady pulse of a theme that has one (Accompaniment::kBeat) */
	/** the time of the next part of a stroke of the beat from @p time on (the time itself in a theme without a snap, or before the beat has begun) */
	double			_Snap(double time, const SoundTheme& sound) const;
	void			_Beat(double now, const SoundTheme& sound, std::vector<NoteEvent>* notes);
	/** a phrase of the improvising voice, if it is time and the nodes are quiet */
	void			_Improvise(double now, const SoundTheme& sound, std::vector<NoteEvent>* notes);
	uint32_t		_Random();
	/** a little off the beat: the time of the eighth note @p grid (counted from the origin of the groove) with swing, and a human unevenness of up to @p jitter seconds */
	double			_Feel(double on, long long grid, double jitter, const SoundTheme& sound);
	bool			_Voice(const Item& item, int layer, int degree, float pan, float delay, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes);
	/** Compose() of an arranged theme */
	void			_Arranged(const std::vector<FocusEvent>& events, const Snapshot& snapshot, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes);
	void			_Pedal(float delay, bool strong, const SoundTheme& sound, std::vector<NoteEvent>* notes);
	/** what an item of a layer plays in the chord of the moment, if its voice is not resting */
	void			_ArrangedVoice(const Item& item, int layer, float pan, float delay, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes);
	void			_Lead(uint32_t hash, float delay, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes);
	/** the delay that puts a note on the next sixteenth of the grid */
	float			_OnGrid(double now, float delay, const Arrangement& arrangement) const;

	int				fTheme;
	int				fRoot;
	uint32_t		fContext;
	bool			fBed;			///< a Context has been flown into: the bass goes on until the end
	double			fBedNext;		///< when the bed is played again
	int				fBedBeats;
	int				fGroovePattern = 0;	///< which of the patterns of two bars the bass plays now
	double			fGroovePos = 0;		///< the time of the next piece of the groove, 0 = not started (the beat is origin + k eighth notes)
	double			fGrooveOrigin = 0;
	int				fGrooveSlot = 0;	///< the eighth note of the two bars that comes next (0..15)
	double			fLast[6];
	int				fLastNote[6];
	std::deque<double>	fStarts;
	bool			fRestarted = false;	///< the bed starts again after a change of the theme: it is an entrance, as when a Context is entered
	double			fBeatNext = 0;
	double			fBeatOrigin = -1;	///< the time of a stroke of the beat (the strokes are origin + k beats), -1 before the first

	int				fBeatCount = 0;
	double			fImproNext = 0;
	int				fImproNote = -1;	///< the last note of the improvisation
	// an arranged theme
	double			fOrigin = -1;		///< the time of the first beat of the grid, -1 before the start
	long			fBar = 0;			///< the bar that the pedal was played for last
	long			fChordBar = 0;		///< the bar that the chord of the moment began in
	int				fChord = 0;
	bool			fMoveOn = false;	///< another Context was entered: the next chord comes with the next bar
	int				fArpeggio = 0;		///< where the arpeggios are, so that one goes on from the last
	int				fLeadNote = -1;
	double			fLeadUntil = 0;		///< the lead sings one note at a time
	double			fLeadAsked = -1000;	///< when a Label last wanted the lead (several together bring its harmony)
	uint32_t		fRandom = 2463534242u;
};

}	// namespace flow
}	// namespace sen
