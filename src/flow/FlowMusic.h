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
	enum Mode { kNone = 0, kWithBed = 1, kOnEntering = 2 };
	int		program;		///< General MIDI, 0 based (ignored for kNone)
	int		mode;
	int		low, high;		///< the register, the root of the key is the lowest note of its pitch class in it
	int		velocity;
	float	duration;		///< seconds
	int		volume;			///< controller 7
	int		reverbSend;		///< controller 91
};

inline constexpr int kAccompanimentChannel = 7;

/** How much of the cooldown of a voice (and of the cooldown scale of its theme) counts: the themes are tuned against each other, this makes them all denser (the music was too thin on a real graph). */
inline constexpr float kCooldownFactor = 0.65f;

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
};

const SoundTheme& SoundThemeAt(int index);	///< like ThemeAt(): 0 Classical, 1 Cathedral, 2 Modern, 3 Asian (Zen), 4 Deep Space, 5 Warm Groove, 6 Epic

/** a note that is to sound `delay` seconds from now, for `duration` seconds */
struct NoteEvent {
	int		channel = 1;		///< 1..16
	int		note = 60;
	int		velocity = 64;
	float	delay = 0;
	float	duration = 1;
	int		pan = 64;			///< controller 10, 0..127
};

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
	void			Restart() { fBedNext = 0; fGroovePos = 0; }

	/** the notes for the events of one step of the scene; @p now is a clock in seconds that goes on while the flight is paused (the bass does not stop) */
	void			Compose(const std::vector<FocusEvent>& events, const Snapshot& snapshot, double now, std::vector<NoteEvent>* notes);

private:
	void			_Bed(double now, const SoundTheme& sound, bool entering, std::vector<NoteEvent>* notes);
	/** one note of the voice of a layer for an item, if the voice is not resting; true if it sounds */
	/** the bass pattern of a groove: the next piece of it (a half bar), played ahead of time so that it stays on the beat */
	void			_Groove(double now, const SoundTheme& sound, bool entering, std::vector<NoteEvent>* notes);
	bool			_Voice(const Item& item, int layer, int degree, float pan, float delay, double now, const SoundTheme& sound, std::vector<NoteEvent>* notes);

	int				fTheme;
	int				fRoot;
	uint32_t		fContext;
	bool			fBed;			///< a Context has been flown into: the bass goes on until the end
	double			fBedNext;		///< when the bed is played again
	int				fBedBeats;
	double			fGroovePos = 0;		///< the time of the next piece of the groove, 0 = not started (the beat is origin + k eighth notes)
	double			fGrooveOrigin = 0;
	int				fGrooveSlot = 0;	///< the eighth note of the two bars that comes next (0..15)
	double			fLast[6];
	int				fLastNote[6];
	std::deque<double>	fStarts;
};

}	// namespace flow
}	// namespace sen
