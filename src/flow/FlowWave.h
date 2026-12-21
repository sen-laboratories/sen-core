/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace sen {
namespace flow {

/**
 * A WAV file of 16 bit stereo samples, written as they are made (the header gets its sizes when the file is closed). The ffmpeg plugin of Haiku cannot write an audio
 * track (AAC and AC-3 do not open with the sample format that it hands to ffmpeg, FLAC and PCM fail after the first frames, see sento/docs/haiku-issues.md), so the music of a movie is
 * a file beside it. Plain C++.
 */
class WaveWriter {
public:
					WaveWriter();
					~WaveWriter();

	bool			Open(const std::string& path, int sampleRate);
	bool			Write(const int16_t* samples, int frames);
	/** writes the sizes into the header, after making every sample @p gain times as loud (clipped); false if something went wrong on the way */
	bool			Close(float gain = 1.0f);

	long long		Frames() const { return fFrames; }

private:
	std::FILE*		fFile;
	int				fRate;
	long long		fFrames;
	bool			fFailed;
};

}	// namespace flow
}	// namespace sen
