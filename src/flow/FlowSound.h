/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <OS.h>

#include <atomic>
#include <map>
#include <string>
#include <vector>

#include "FlowMusic.h"

class BMidiSynth;

namespace sen {
namespace flow {

/**
 * The sound of Flow: plays the notes of the Composer with the soft synthesiser of the MIDI Kit (BMidiSynth, which is fluidsynth with a SoundFont, and plays by itself
 * through the sound player). It starts in a thread of its own, because loading a SoundFont takes a moment; the notes that come before it is ready are dropped.
 *
 * Which SoundFont: GeneralUser GS (a file `GeneralUser*.sf2` in a `synth` folder of the data directories), else the one that Haiku uses (the settings of the Midi
 * preferences, TimGM6mb). Without any of them, or without a sound device, there is no sound and nothing else is wrong; Status() says why.
 *
 * The notes are switched on and off by the clock of the view (Tick(), once per frame): the MIDI Kit has no scheduler that could be relied on.
 */
class FlowSound {
public:
					FlowSound();
					~FlowSound();

	/** begins to start the synthesiser; @p theme is the sound that is set up (ApplyTheme() later changes it) */
	void			Start(int theme);

	/** the notes of the Composer; they are dropped while it is muted or not ready */
	void			Play(const std::vector<NoteEvent>& notes);
	/** switches off what is due, and starts what is due; call it once per frame */
	void			Tick();

	/** the instruments, volumes and the room of a theme; what rings goes on ringing */
	void			ApplyTheme(int theme);
	void			SetMuted(bool muted);
	/** the volume of every channel goes down to nothing over @p seconds (the program is quitting: a soft end, not a cut) */
	void			FadeOut(float seconds);
	/** after a fade that did not end the program: the channels have the volumes of the theme again */
	void			Unfade();
	bool			Muted() const { return fMuted; }
	bool			Ready() const { return fReady; }
	/** true if there is a synthesiser with a SoundFont that will make sound (false: silent, Status() says why) */
	bool			Working() const { return fWorking; }
	/** what the synthesiser is, or why there is none (for the log) */
	std::string		Status();

private:
	struct Pending {
		int		channel;
		int		note;
		int		velocity;		///< 0: off
		int		pan;
		int		control = 0;	///< 0 a note, else a ControlStep::Kind: `note` is the value
	};

	static int32	_Run(void* self);
	void			_Init();
	void			_Send(const Pending& event);
	void			_Silence();
	int				_LfoChannel() const;	///< the channel of the tremolo of the theme, 0 if it has none
	std::string		_FindSoundFont();

	BMidiSynth*		fSynth;
	thread_id		fThread;
	std::atomic<bool>	fReady;
	std::atomic<bool>	fWorking;
	std::atomic<bool>	fQuit;
	bool			fMuted;
	int				fTheme;
	int				fWantedTheme;
	std::string		fStatus;
	std::multimap<bigtime_t, Pending>	fQueue;
	std::map<int, int>	fHeld;			///< how many notes of a channel and pitch ring (the bass is played again before the last one ends: only the last end switches it off)
	int				fProgram[kChannelCount];	///< what each channel is to play
	// The change of a theme is a ramp: the volume and the reverb send of every channel go from what they were to what the new theme wants over a moment (the new instrument comes
	// in with its first note at once, the old note rings out under it), so that there is no jump in the bass.
	int				fVolume[kChannelCount], fReverbSend[kChannelCount];			///< what the channels have now
	int				fVolumeTo[kChannelCount], fReverbSendTo[kChannelCount];		///< where they are going
	int				fVolumeFrom[kChannelCount], fReverbSendFrom[kChannelCount];
	bigtime_t		fRampStart;
	bool			fRamping;
	bool			fFading = false;
	bigtime_t		fFadeStart = 0, fFadeLength = 1;
	int				fFadeSent[kChannelCount];
	int				fLfoExpression = -1, fLfoPan = -1;		///< what the tremolo sent last
	bool			fThemeApplied;						///< a theme has been set up before (the first one is set at once)
	sem_id			fLock;			///< guards fStatus (the thread writes it)
};

}	// namespace flow
}	// namespace sen
