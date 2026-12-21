/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/** Tests of the WAV writer of the movie music (src/flow/FlowWave.h). Plain C++, no Haiku API. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "FlowWave.h"

static int sChecks = 0, sFailed = 0;

#define CHECK(cond) \
	do { \
		sChecks++; \
		if (!(cond)) { \
			sFailed++; \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		} \
	} while (0)

using namespace sen::flow;

static std::vector<unsigned char>
ReadAll(const std::string& path)
{
	std::vector<unsigned char> bytes;
	FILE* file = fopen(path.c_str(), "rb");
	if (file == NULL)
		return bytes;
	unsigned char buffer[4096];
	size_t count;
	while ((count = fread(buffer, 1, sizeof(buffer), file)) > 0)
		bytes.insert(bytes.end(), buffer, buffer + count);
	fclose(file);
	return bytes;
}

static unsigned
Get32(const std::vector<unsigned char>& b, size_t at)
{
	return b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (static_cast<unsigned>(b[at + 3]) << 24);
}

static int
Sample(const std::vector<unsigned char>& b, size_t index)
{
	return static_cast<int16_t>(b[44 + index * 2] | (b[44 + index * 2 + 1] << 8));
}

int
main()
{
	const std::string path = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp") + "/sen-flow-wave-test.wav";

	// the header and the samples as they were written
	{
		WaveWriter wave;
		CHECK(wave.Open(path, 44100));
		std::vector<int16_t> samples;
		for (int i = 0; i < 1000; i++) {
			samples.push_back(static_cast<int16_t>(i));
			samples.push_back(static_cast<int16_t>(-i));
		}
		CHECK(wave.Write(samples.data(), 400));
		CHECK(wave.Write(samples.data() + 800, 600));
		CHECK(wave.Write(samples.data(), 0));
		CHECK(wave.Frames() == 1000);
		CHECK(wave.Close());
		CHECK(wave.Close());		// (twice is harmless)
		const std::vector<unsigned char> b = ReadAll(path);
		CHECK(b.size() == 44 + 4000);
		CHECK(memcmp(&b[0], "RIFF", 4) == 0 && memcmp(&b[8], "WAVEfmt ", 8) == 0 && memcmp(&b[36], "data", 4) == 0);
		CHECK(Get32(b, 4) == 36 + 4000);
		CHECK(Get32(b, 24) == 44100 && Get32(b, 28) == 44100 * 4 && Get32(b, 40) == 4000);
		CHECK(b[20] == 1 && b[22] == 2 && b[32] == 4 && b[34] == 16);
		CHECK(Sample(b, 0) == 0 && Sample(b, 2) == 1 && Sample(b, 3) == -1);
		CHECK(Sample(b, 800) == 400 && Sample(b, 801) == -400);		// (the second write continues the first)
	}

	// the gain: every sample is scaled, what is too loud is clipped, and a long file (more than one block) is done to its end
	{
		WaveWriter wave;
		CHECK(wave.Open(path, 48000));
		std::vector<int16_t> samples;
		for (int i = 0; i < 10000; i++) {
			samples.push_back(static_cast<int16_t>(i % 2 == 0 ? 1000 : -2000));
			samples.push_back(static_cast<int16_t>(20000));
		}
		CHECK(wave.Write(samples.data(), 10000));
		CHECK(wave.Close(2.0f));
		const std::vector<unsigned char> b = ReadAll(path);
		CHECK(b.size() == 44 + 40000);
		CHECK(Get32(b, 24) == 48000 && Get32(b, 40) == 40000);
		CHECK(Sample(b, 0) == 2000 && Sample(b, 1) == 32767);			// (20000 * 2 is clipped)
		CHECK(Sample(b, 2) == -4000);
		CHECK(Sample(b, 2 * 9999) == -4000 && Sample(b, 2 * 9999 + 1) == 32767);	// (the last frame, in the third block)
		CHECK(Sample(b, 2 * 5000) == 2000);
	}

	// a file that cannot be made
	{
		WaveWriter wave;
		CHECK(!wave.Open("/no/such/folder/x.wav", 44100));
		CHECK(!wave.Write(NULL, 0));
		CHECK(wave.Close());		// (nothing was open: nothing went wrong)
	}

	remove(path.c_str());
	printf("%d checks, %d failed\n", sChecks, sFailed);
	return sFailed == 0 ? 0 : 1;
}
