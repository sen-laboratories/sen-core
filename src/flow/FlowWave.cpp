/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowWave.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <string.h>

namespace sen {
namespace flow {

namespace {

void
Put32(unsigned char* p, uint32_t v)
{
	p[0] = static_cast<unsigned char>(v);
	p[1] = static_cast<unsigned char>(v >> 8);
	p[2] = static_cast<unsigned char>(v >> 16);
	p[3] = static_cast<unsigned char>(v >> 24);
}

void
Put16(unsigned char* p, uint16_t v)
{
	p[0] = static_cast<unsigned char>(v);
	p[1] = static_cast<unsigned char>(v >> 8);
}

/** the 44 bytes of the header of a WAV file of 16 bit stereo PCM */
void
WaveHeader(unsigned char* h, int rate, long long frames)
{
	const uint32_t bytes = static_cast<uint32_t>(frames * 4);
	memcpy(h, "RIFF", 4);
	Put32(h + 4, 36 + bytes);
	memcpy(h + 8, "WAVEfmt ", 8);
	Put32(h + 16, 16);
	Put16(h + 20, 1);			// PCM
	Put16(h + 22, 2);			// channels
	Put32(h + 24, static_cast<uint32_t>(rate));
	Put32(h + 28, static_cast<uint32_t>(rate) * 4);
	Put16(h + 32, 4);			// bytes of a frame
	Put16(h + 34, 16);
	memcpy(h + 36, "data", 4);
	Put32(h + 40, bytes);
}

}	// namespace


WaveWriter::WaveWriter()
	:
	fFile(NULL),
	fRate(44100),
	fFrames(0),
	fFailed(false)
{
}


WaveWriter::~WaveWriter()
{
	Close();
}


bool
WaveWriter::Open(const std::string& path, int sampleRate)
{
	fFile = std::fopen(path.c_str(), "w+b");
	if (fFile == NULL)
		return false;
	fRate = sampleRate;
	unsigned char header[44];
	WaveHeader(header, fRate, 0);
	fFailed = std::fwrite(header, 1, sizeof(header), fFile) != sizeof(header);
	return !fFailed;
}


bool
WaveWriter::Write(const int16_t* samples, int frames)
{
	if (fFile == NULL)
		return false;
	if (fFailed || frames <= 0)
		return !fFailed;
	// (little endian: Haiku on x86 is, and so is a WAV file)
	if (std::fwrite(samples, 4, static_cast<size_t>(frames), fFile) != static_cast<size_t>(frames))
		fFailed = true;
	fFrames += frames;
	return !fFailed;
}


bool
WaveWriter::Close(float gain)
{
	if (fFile == NULL)
		return !fFailed;
	if (!fFailed && gain != 1.0f && fFrames > 0) {
		// a second pass over what was written: the loudness is only known when the music is over
		std::vector<int16_t> block(4096 * 2);
		long long done = 0;
		while (!fFailed && done < fFrames) {
			const size_t frames = static_cast<size_t>(std::min<long long>(4096, fFrames - done));
			const long position = 44 + static_cast<long>(done) * 4;
			if (std::fseek(fFile, position, SEEK_SET) != 0 || std::fread(block.data(), 4, frames, fFile) != frames) {
				fFailed = true;
				break;
			}
			for (size_t i = 0; i < frames * 2; i++) {
				const float scaled = block[i] * gain;
				block[i] = static_cast<int16_t>(std::max(-32768.0f, std::min(32767.0f, std::round(scaled))));
			}
			if (std::fseek(fFile, position, SEEK_SET) != 0 || std::fwrite(block.data(), 4, frames, fFile) != frames)
				fFailed = true;
			done += static_cast<long long>(frames);
		}
	}
	unsigned char header[44];
	WaveHeader(header, fRate, fFrames);
	if (std::fseek(fFile, 0, SEEK_SET) != 0 || std::fwrite(header, 1, sizeof(header), fFile) != sizeof(header))
		fFailed = true;
	if (std::fclose(fFile) != 0)
		fFailed = true;
	fFile = NULL;
	return !fFailed;
}

}	// namespace flow
}	// namespace sen
