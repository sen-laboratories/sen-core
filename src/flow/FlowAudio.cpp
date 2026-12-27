/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowAudio.h"

#include <Directory.h>
#include <Entry.h>
#include <Path.h>
#include <PathFinder.h>
#include <StringList.h>

#include <algorithm>
#include <cmath>

#include <ctype.h>

#include <fluidlite.h>

namespace sen {
namespace flow {

namespace {

const int kBankSelect = 0;
const int kVolume = 7;
const int kPan = 10;
const int kReverbSend = 91;

bool
LooksLikeSoundFont(const char* name)
{
	std::string text(name);
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
	return text.rfind("generaluser", 0) == 0 && text.size() > 4 && text.compare(text.size() - 4, 4, ".sf2") == 0;
}

std::string
FindSoundFont()
{
	BStringList folders;
	if (BPathFinder::FindPaths(B_FIND_PATH_DATA_DIRECTORY, "synth", folders) != B_OK)
		return "";
	for (int32 i = 0; i < folders.CountStrings(); i++) {
		BDirectory directory(folders.StringAt(i).String());
		BEntry entry;
		while (directory.InitCheck() == B_OK && directory.GetNextEntry(&entry) == B_OK) {
			char name[B_FILE_NAME_LENGTH];
			if (entry.GetName(name) == B_OK && LooksLikeSoundFont(name)) {
				BPath path(&entry);
				return path.Path() != NULL ? path.Path() : "";
			}
		}
	}
	return "";
}

/** the rooms of the MIDI Kit (reverb_mode: 1 none, 2 closet, 3 garage, 4 ballroom, 5 cavern, 6 dungeon) as the reverb of FluidLite: size, damping, width, level */
void
SetRoom(fluid_synth_t* synth, int mode)
{
	static const double kRooms[7][4] = {
		{0.0, 0.0, 0.0, 0.0}, {0.0, 0.0, 0.0, 0.0},	// (0 and 1: none)
		{0.20, 0.50, 0.5, 0.15},
		{0.35, 0.40, 0.7, 0.20},
		{0.60, 0.30, 0.9, 0.30},
		{0.80, 0.20, 1.0, 0.40},
		{0.90, 0.15, 1.0, 0.50},
	};
	const int index = std::max(0, std::min(6, mode));
	if (index <= 1) {
		fluid_synth_set_reverb_on(synth, 0);
		return;
	}
	fluid_synth_set_reverb_on(synth, 1);
	fluid_synth_set_reverb(synth, kRooms[index][0], kRooms[index][1], kRooms[index][2], kRooms[index][3]);
}

}	// namespace


OfflineSynth::OfflineSynth()
	:
	fSettings(NULL),
	fSynth(NULL),
	fRate(44100),
	fTime(0),
	fRampStart(0),
	fRamping(false),
	fThemeApplied(false),
	fPeak(0)
{
	for (int i = 0; i < kChannelCount; i++)
		fProgram[i] = fVolume[i] = fReverbSend[i] = fVolumeTo[i] = fReverbSendTo[i] = fVolumeFrom[i] = fReverbSendFrom[i] = 0;
}


OfflineSynth::~OfflineSynth()
{
	if (fSynth != NULL)
		delete_fluid_synth(static_cast<fluid_synth_t*>(fSynth));
	if (fSettings != NULL)
		delete_fluid_settings(static_cast<fluid_settings_t*>(fSettings));
}


bool
OfflineSynth::Load(const std::string& soundFont, int sampleRate)
{
	fRate = sampleRate;
	fSoundFont = soundFont.empty() ? FindSoundFont() : soundFont;
	if (fSoundFont.empty()) {
		fError = "no SoundFont found (GeneralUser GS in a synth folder of the data directories)";
		return false;
	}
	fluid_settings_t* settings = new_fluid_settings();
	fluid_settings_setnum(settings, "synth.sample-rate", sampleRate);
	fluid_synth_t* synth = new_fluid_synth(settings);
	if (synth == NULL) {
		delete_fluid_settings(settings);
		fError = "the synthesiser could not start";
		return false;
	}
	if (fluid_synth_sfload(synth, fSoundFont.c_str(), 1) < 0) {
		delete_fluid_synth(synth);
		delete_fluid_settings(settings);
		fError = "the SoundFont " + fSoundFont + " could not be loaded";
		return false;
	}
	fSettings = settings;
	fSynth = synth;
	fluid_synth_set_gain(synth, 0.7f);		// (the volume that FlowSound asks of the MIDI Kit)
	fluid_synth_set_chorus_on(synth, 0);
	return true;
}


void
OfflineSynth::ApplyTheme(int theme)
{
	if (fSynth == NULL)
		return;
	fluid_synth_t* synth = static_cast<fluid_synth_t*>(fSynth);
	const SoundTheme& sound = SoundThemeAt(theme);
	const bool arranged = sound.arrangement != nullptr || SoundThemeAt(fTheme).arrangement != nullptr;
	fTheme = theme;
	SetRoom(synth, sound.reverb);
	// (the synthesiser of the window has the chorus on; the movie has it for the arranged theme, which asks for it, and stays as it was for the others)
	fluid_synth_set_chorus_on(synth, sound.arrangement != nullptr ? 1 : 0);
	fLfoExpression = fLfoPan = -1;
	for (int index = 0; index < kChannelCount; index++) {
		const ChannelSetup setup = SetupOf(sound, index + 1);
		const int program = setup.program;
		const int volume = setup.volume;
		const int reverb = setup.reverbSend;
		fProgram[index] = program;
		fluid_synth_cc(synth, index, kBankSelect, 0);
		fluid_synth_program_change(synth, index, program);
		fluid_synth_cc(synth, index, kPan, setup.pan);
		if (arranged) {
			for (const auto& control : SetupControls(setup))
				fluid_synth_cc(synth, index, control.first, control.second);
			fluid_synth_pitch_bend(synth, index, 8192);
		}
		fVolumeTo[index] = volume;
		fReverbSendTo[index] = reverb;
		if (!fThemeApplied) {
			fVolume[index] = volume;
			fReverbSend[index] = reverb;
			fluid_synth_cc(synth, index, kVolume, volume);
			fluid_synth_cc(synth, index, kReverbSend, reverb);
		} else {
			fVolumeFrom[index] = fVolume[index];
			fReverbSendFrom[index] = fReverbSend[index];
		}
	}
	if (fThemeApplied) {
		fRampStart = fTime;
		fRamping = true;
	}
	fThemeApplied = true;
}


void
OfflineSynth::Play(const std::vector<NoteEvent>& notes)
{
	if (fSynth == NULL)
		return;
	for (const NoteEvent& note : notes) {
		const Pending on = {note.channel, note.note, note.velocity, note.pan};
		const Pending off = {note.channel, note.note, 0, note.pan};
		const double start = fTime + note.delay;
		for (const ControlStep& step : ExpressionOf(note)) {
			const Pending control = {note.channel, step.value, 0, note.pan, step.kind};
			fQueue.insert(std::make_pair(step.at > 0.001f ? start + step.at : start - 1e-6, control));
		}
		fQueue.insert(std::make_pair(start, on));
		fQueue.insert(std::make_pair(start + note.duration, off));
	}
}


void
OfflineSynth::_Send(const Pending& event)
{
	fluid_synth_t* synth = static_cast<fluid_synth_t*>(fSynth);
	const int channel = event.channel - 1;
	if (event.control == ControlStep::kPitchBend) {
		fluid_synth_pitch_bend(synth, channel, event.note);
		return;
	}
	if (event.control == ControlStep::kModulation) {
		fluid_synth_cc(synth, channel, 1, event.note);
		return;
	}
	if (event.control == ControlStep::kExpression) {
		fluid_synth_cc(synth, channel, 11, event.note);
		return;
	}
	const int key = event.channel * 128 + event.note;
	if (event.velocity > 0) {
		if (event.channel >= 1 && event.channel <= kChannelCount) {
			fluid_synth_cc(synth, channel, kBankSelect, 0);
			fluid_synth_program_change(synth, channel, fProgram[event.channel - 1]);
		}
		const Arrangement* arrangement = SoundThemeAt(fTheme).arrangement;
		if (arrangement == nullptr || event.channel != arrangement->lfo.channel)		// (the auto-pan has the place of that channel)
			fluid_synth_cc(synth, channel, kPan, event.pan);
		fluid_synth_noteon(synth, channel, event.note, event.velocity);
		fHeld[key]++;
	} else {
		const auto held = fHeld.find(key);
		if (held != fHeld.end() && --held->second > 0)
			return;
		if (held != fHeld.end())
			fHeld.erase(held);
		fluid_synth_noteoff(synth, channel, event.note);
	}
}


void
OfflineSynth::Advance(double seconds, int frames, std::vector<int16_t>* out)
{
	if (fSynth == NULL)
		return;
	fluid_synth_t* synth = static_cast<fluid_synth_t*>(fSynth);
	while (!fQueue.empty() && fQueue.begin()->first <= fTime) {
		const Pending event = fQueue.begin()->second;
		fQueue.erase(fQueue.begin());
		_Send(event);
	}
	if (const Arrangement* arrangement = SoundThemeAt(fTheme).arrangement) {
		const Lfo& lfo = arrangement->lfo;
		int expression, pan;
		LfoValues(lfo, fTime, &expression, &pan);
		if (lfo.channel > 0 && expression != fLfoExpression)
			fluid_synth_cc(synth, lfo.channel - 1, 11, fLfoExpression = expression);
		if (lfo.channel > 0 && pan != fLfoPan)
			fluid_synth_cc(synth, lfo.channel - 1, kPan, fLfoPan = pan);
	}
	if (fRamping) {
		const float t = std::min(1.0f, static_cast<float>((fTime - fRampStart) / 1.5));
		const float eased = t * t * (3 - 2 * t);
		for (int index = 0; index < kChannelCount; index++) {
			const int volume = static_cast<int>(std::lround(fVolumeFrom[index] + (fVolumeTo[index] - fVolumeFrom[index]) * eased));
			const int reverb = static_cast<int>(std::lround(fReverbSendFrom[index] + (fReverbSendTo[index] - fReverbSendFrom[index]) * eased));
			if (volume != fVolume[index]) {
				fVolume[index] = volume;
				fluid_synth_cc(synth, index, kVolume, volume);
			}
			if (reverb != fReverbSend[index]) {
				fReverbSend[index] = reverb;
				fluid_synth_cc(synth, index, kReverbSend, reverb);
			}
		}
		if (t >= 1.0f)
			fRamping = false;
	}
	fTime += seconds;
	if (frames <= 0)
		return;
	const size_t first = out->size();
	out->resize(first + static_cast<size_t>(frames) * 2);
	int16_t* data = out->data() + first;
	fluid_synth_write_s16(synth, frames, data, 0, 2, data, 1, 2);
	for (int i = 0; i < frames * 2; i++)
		fPeak = std::max(fPeak, static_cast<float>(std::abs(static_cast<int>(data[i]))) / 32768.0f);
}



}	// namespace flow
}	// namespace sen
