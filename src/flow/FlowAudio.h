/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "FlowMusic.h"

namespace sen {
namespace flow {

/**
 * The music of a video: the notes of the Composer are played by FluidLite into a buffer, not into the sound player, so that a movie can be made faster than it plays.
 *
 * It does what FlowSound does with the MIDI Kit (the instrument of the theme set before every note, the volume and the reverb send of the channels going over to a new theme in
 * 1.5 s, the end of a note that was played again belongs to the newer one), and it keeps its own clock: Advance() is called once per frame of the movie, as Tick() is once per frame of the
 * window, so the notes start at the same moments as they would sound in the window.
 */
class OfflineSynth {
public:
					OfflineSynth();
					~OfflineSynth();

	/** loads the SoundFont (GeneralUser GS from a `synth` folder of the data directories if the path is empty); false and Error() if it cannot */
	bool			Load(const std::string& soundFont, int sampleRate);
	const std::string&	Error() const { return fError; }
	const std::string&	SoundFont() const { return fSoundFont; }
	int				SampleRate() const { return fRate; }

	/** the instruments, volumes and the room of a theme (the first call sets them at once, the following ones go over) */
	void			ApplyTheme(int theme);
	/** the notes of the Composer, due from the clock of the synthesiser on */
	void			Play(const std::vector<NoteEvent>& notes);
	/** starts and stops what is due, then makes @p frames sample frames (interleaved 16 bit stereo) that cover @p seconds; appended to @p out */
	void			Advance(double seconds, int frames, std::vector<int16_t>* out);

	/** the largest sample made so far, 0..1 (to see whether it is too loud) */
	float			Peak() const { return fPeak; }

private:
	struct Pending {
		int		channel;
		int		note;
		int		velocity;		///< 0: off
		int		pan;
		int		control = 0;	///< 0 a note, else a ControlStep::Kind: `note` is the value
	};

	void			_Send(const Pending& event);

	void*			fSettings;
	void*			fSynth;
	std::string		fError, fSoundFont;
	int				fRate;
	double			fTime;
	std::multimap<double, Pending>	fQueue;
	std::map<int, int>	fHeld;
	int				fProgram[kChannelCount];
	int				fVolume[kChannelCount], fReverbSend[kChannelCount];
	int				fVolumeTo[kChannelCount], fReverbSendTo[kChannelCount];
	int				fVolumeFrom[kChannelCount], fReverbSendFrom[kChannelCount];
	double			fRampStart;
	bool			fRamping;
	bool			fThemeApplied;
	float			fPeak;
	int				fTheme = 0;
	int				fLfoExpression = -1, fLfoPan = -1;		///< what the tremolo sent last
};

}	// namespace flow
}	// namespace sen
