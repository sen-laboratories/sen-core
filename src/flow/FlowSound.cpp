/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowSound.h"

#include <Directory.h>
#include <Entry.h>
#include <MidiSynth.h>
#include <Path.h>
#include <PathFinder.h>
#include <StringList.h>
#include <Synth.h>

#include <algorithm>
#include <cmath>

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace sen {
namespace flow {

namespace {

const uchar kAllNotesOff = 123;
const uchar kBankSelect = 0;
const uchar kVolume = 7;
const uchar kPan = 10;
const uchar kReverbSend = 91;

bool
LooksLikeSoundFont(const char* name)
{
	std::string text(name);
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
	return text.rfind("generaluser", 0) == 0 && text.size() > 4 && text.compare(text.size() - 4, 4, ".sf2") == 0;
}

}	// namespace


FlowSound::FlowSound()
	:
	fSynth(NULL),
	fThread(-1),
	fReady(false),
	fWorking(false),
	fQuit(false),
	fMuted(false),
	fTheme(0),
	fWantedTheme(0),
	fRampStart(0),
	fRamping(false),
	fThemeApplied(false),
	fStatus("not started"),
	fLock(create_sem(1, "flow sound"))
{
	for (int i = 0; i < kChannelCount; i++)
		fProgram[i] = 0;
}


FlowSound::~FlowSound()
{
	fQuit = true;
	if (fThread >= 0) {
		status_t result;
		wait_for_thread(fThread, &result);
	}
	if (fSynth != NULL) {
		_Silence();
		delete fSynth;
	}
	delete_sem(fLock);
}


void
FlowSound::Start(int theme)
{
	fWantedTheme = theme;
	fTheme = theme;
	if (fThread >= 0)
		return;
	fThread = spawn_thread(_Run, "flow sound", B_NORMAL_PRIORITY, this);
	if (fThread >= 0)
		resume_thread(fThread);
}


int32
FlowSound::_Run(void* self)
{
	static_cast<FlowSound*>(self)->_Init();
	return 0;
}


/** looks for GeneralUser GS in the synth folders of the data directories; empty if there is none */
std::string
FlowSound::_FindSoundFont()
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


void
FlowSound::_Init()
{
	BMidiSynth* synth = new BMidiSynth();
	std::string status;
	const std::string soundFont = _FindSoundFont();
	if (!soundFont.empty() && be_synth != NULL) {
		entry_ref ref;
		if (get_ref_for_path(soundFont.c_str(), &ref) == B_OK && be_synth->LoadSynthData(&ref) == B_OK)
			status = "SoundFont " + soundFont;
		else
			status = "SoundFont " + soundFont + " could not be loaded; ";
	}
	// (this opens the sound player and loads the default SoundFont of Haiku if no other was given)
	const status_t result = synth->EnableInput(true, true);
	if (result != B_OK)
		status += std::string("the synthesiser could not start: ") + strerror(result);
	else if (be_synth == NULL || !be_synth->IsLoaded())
		status += "no SoundFont found (install timgmsoundfont or GeneralUser GS): silent";
	else if (status.empty())
		status = "the SoundFont of Haiku";
	fWorking = result == B_OK && be_synth != NULL && be_synth->IsLoaded();
	acquire_sem(fLock);
	fStatus = status;
	release_sem(fLock);
	if (fQuit) {
		delete synth;
		return;
	}
	fSynth = synth;
	be_synth->SetSynthVolume(0.7);
	be_synth->EnableReverb(true);
	ApplyTheme(fWantedTheme);
	fReady = true;
}


std::string
FlowSound::Status()
{
	acquire_sem(fLock);
	const std::string status = fStatus;
	release_sem(fLock);
	return status;
}


void
FlowSound::ApplyTheme(int theme)
{
	fWantedTheme = theme;
	if (fSynth == NULL)
		return;
	// (an arranged theme sets more of the channels, which has to be undone when it is left)
	const bool arranged = SoundThemeAt(theme).arrangement != nullptr || SoundThemeAt(fTheme).arrangement != nullptr;
	fTheme = theme;
	const SoundTheme& sound = SoundThemeAt(theme);
	be_synth->SetReverb(static_cast<reverb_mode>(sound.reverb));
	fLfoExpression = fLfoPan = -1;
	for (int index = 0; index < kChannelCount; index++) {
		const ChannelSetup setup = SetupOf(sound, index + 1);
		const int program = setup.program;
		const int volume = setup.volume;
		const int reverb = setup.reverbSend;
		const uchar channel = static_cast<uchar>(index + 1);
		// (the voices that ring keep the instrument they began with; the new instrument is for the notes that follow)
		fProgram[index] = program;
		fSynth->ControlChange(channel, kBankSelect, 0);
		fSynth->ProgramChange(channel, static_cast<uchar>(program));
		fSynth->ControlChange(channel, kPan, static_cast<uchar>(setup.pan));
		if (arranged) {
			for (const auto& control : SetupControls(setup))
				fSynth->ControlChange(channel, static_cast<uchar>(control.first), static_cast<uchar>(control.second));
			fSynth->PitchBend(channel, 0, 64);
		}
		fVolumeTo[index] = volume;
		fReverbSendTo[index] = reverb;
		if (!fThemeApplied) {
			fVolume[index] = volume;
			fReverbSend[index] = reverb;
			fSynth->ControlChange(channel, kVolume, static_cast<uchar>(volume));
			fSynth->ControlChange(channel, kReverbSend, static_cast<uchar>(reverb));
		} else {
			fVolumeFrom[index] = fVolume[index];
			fReverbSendFrom[index] = fReverbSend[index];
		}
	}
	if (fThemeApplied) {
		fRampStart = system_time();
		fRamping = true;
	}
	fThemeApplied = true;
}


int
FlowSound::_LfoChannel() const
{
	const Arrangement* arrangement = SoundThemeAt(fTheme).arrangement;
	return arrangement != nullptr ? arrangement->lfo.channel : 0;
}


void
FlowSound::SetMuted(bool muted)
{
	fMuted = muted;
	if (muted)
		_Silence();
}


void
FlowSound::FadeOut(float seconds)
{
	fFadeStart = system_time();
	fFadeLength = std::max<bigtime_t>(1, static_cast<bigtime_t>(seconds * 1000000.0f));
	for (int index = 0; index < kChannelCount; index++)
		fFadeSent[index] = -1;
	fRamping = false;		// (the volumes are the fade's now)
	fFading = true;
}


void
FlowSound::Unfade()
{
	if (!fFading)
		return;
	fFading = false;
	if (fSynth == NULL)
		return;
	for (int index = 0; index < kChannelCount; index++) {
		fVolume[index] = fVolumeTo[index];
		fReverbSend[index] = fReverbSendTo[index];
		fSynth->ControlChange(static_cast<uchar>(index + 1), kVolume, static_cast<uchar>(fVolume[index]));
		fSynth->ControlChange(static_cast<uchar>(index + 1), kReverbSend, static_cast<uchar>(fReverbSend[index]));
	}
}


/** everything that rings is switched off, and what was waiting is dropped */
void
FlowSound::_Silence()
{
	fQueue.clear();
	fHeld.clear();
	if (fSynth == NULL)
		return;
	for (int channel = 1; channel <= kChannelCount; channel++)
		fSynth->ControlChange(static_cast<uchar>(channel), kAllNotesOff, 0);
}


void
FlowSound::Play(const std::vector<NoteEvent>& notes)
{
	if (!fReady || fMuted || notes.empty())
		return;
	const bigtime_t now = system_time();
	for (const NoteEvent& note : notes) {
		Pending on = {note.channel, note.note, note.velocity, note.pan};
		Pending off = {note.channel, note.note, 0, note.pan};
		const bigtime_t start = now + static_cast<bigtime_t>(note.delay * 1000000.0f);
		// (the expression of a note comes before it: its pitch is where it starts when the note begins)
		for (const ControlStep& step : ExpressionOf(note)) {
			Pending control = {note.channel, step.value, 0, note.pan, step.kind};
			fQueue.insert(std::make_pair(step.at > 0.001f ? start + static_cast<bigtime_t>(step.at * 1000000.0f) : start - 1, control));
		}
		fQueue.insert(std::make_pair(start, on));
		fQueue.insert(std::make_pair(start + static_cast<bigtime_t>(note.duration * 1000000.0f), off));
	}
}


void
FlowSound::_Send(const Pending& event)
{
	const uchar channel = static_cast<uchar>(event.channel);
	if (event.control == ControlStep::kPitchBend) {
		fSynth->PitchBend(channel, static_cast<uchar>(event.note & 0x7f), static_cast<uchar>((event.note >> 7) & 0x7f));
		return;
	}
	if (event.control == ControlStep::kModulation) {
		fSynth->ControlChange(channel, 1, static_cast<uchar>(event.note));
		return;
	}
	if (event.control == ControlStep::kExpression) {
		fSynth->ControlChange(channel, 11, static_cast<uchar>(event.note));
		return;
	}
	const int key = event.channel * 128 + event.note;
	if (event.velocity > 0) {
		// (the instrument is set again with every note: a note must never sound with another voice than the one of the theme)
		if (event.channel >= 1 && event.channel <= kChannelCount) {
			fSynth->ControlChange(channel, kBankSelect, 0);
			fSynth->ProgramChange(channel, static_cast<uchar>(fProgram[event.channel - 1]));
		}
		if (event.channel != _LfoChannel())		// (the auto-pan has the place of that channel)
			fSynth->ControlChange(channel, kPan, static_cast<uchar>(event.pan));
		fSynth->NoteOn(channel, static_cast<uchar>(event.note), static_cast<uchar>(event.velocity));
		fHeld[key]++;
	} else {
		// the end of a note that has been played again belongs to the newer one
		const auto held = fHeld.find(key);
		if (held != fHeld.end() && --held->second > 0)
			return;
		if (held != fHeld.end())
			fHeld.erase(held);
		fSynth->NoteOff(channel, static_cast<uchar>(event.note), 0);
	}
}


void
FlowSound::Tick()
{
	if (!fReady)
		return;
	const bigtime_t now = system_time();
	while (!fQueue.empty() && fQueue.begin()->first <= now) {
		const Pending event = fQueue.begin()->second;
		fQueue.erase(fQueue.begin());
		if (!fMuted)
			_Send(event);
	}
	if (!fMuted && fSynth != NULL && _LfoChannel() > 0) {
		// the tremolo and the auto-pan of the arranged theme: sent when a value changes
		const Lfo& lfo = SoundThemeAt(fTheme).arrangement->lfo;
		int expression, pan;
		LfoValues(lfo, static_cast<double>(now) / 1000000.0, &expression, &pan);
		if (expression != fLfoExpression)
			fSynth->ControlChange(static_cast<uchar>(lfo.channel), 11, static_cast<uchar>(fLfoExpression = expression));
		if (pan != fLfoPan)
			fSynth->ControlChange(static_cast<uchar>(lfo.channel), kPan, static_cast<uchar>(fLfoPan = pan));
	}
	if (fFading && fSynth != NULL) {
		// the volume of every channel goes down with the square of the time left: it sounds even, as a fade does
		const float left = 1.0f - std::min(1.0f, static_cast<float>(now - fFadeStart) / static_cast<float>(fFadeLength));
		for (int index = 0; index < kChannelCount; index++) {
			const int volume = static_cast<int>(std::lround(fVolume[index] * left * left));
			if (volume != fFadeSent[index]) {
				fFadeSent[index] = volume;
				fSynth->ControlChange(static_cast<uchar>(index + 1), kVolume, static_cast<uchar>(volume));
			}
		}
	}
	if (fRamping && fSynth != NULL) {
		// 1.5 s, eased: what the channels were -> what the new theme wants
		const float t = std::min(1.0f, static_cast<float>(now - fRampStart) / 1500000.0f);
		const float eased = t * t * (3 - 2 * t);
		for (int index = 0; index < kChannelCount; index++) {
			const int volume = static_cast<int>(std::lround(fVolumeFrom[index] + (fVolumeTo[index] - fVolumeFrom[index]) * eased));
			const int reverb = static_cast<int>(std::lround(fReverbSendFrom[index] + (fReverbSendTo[index] - fReverbSendFrom[index]) * eased));
			const uchar channel = static_cast<uchar>(index + 1);
			if (volume != fVolume[index]) {
				fVolume[index] = volume;
				fSynth->ControlChange(channel, kVolume, static_cast<uchar>(volume));
			}
			if (reverb != fReverbSend[index]) {
				fReverbSend[index] = reverb;
				fSynth->ControlChange(channel, kReverbSend, static_cast<uchar>(reverb));
			}
		}
		if (t >= 1.0f)
			fRamping = false;
	}
}

}	// namespace flow
}	// namespace sen
