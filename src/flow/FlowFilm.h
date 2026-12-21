/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Messenger.h>
#include <OS.h>
#include <Window.h>

#include <string>

class BButton;
class BCheckBox;
class BFilePanel;
class BMenuField;
class BMessageRunner;
class BStatusBar;
class BStringView;
class BTextControl;

namespace sen {
namespace flow {

/** to the application of a film that is being made, from the program that makes it: how far it is (`state` running, done or failed; `done` and `total` in seconds; `text` for a failure) */
static const uint32 kFlowFilmProgress = 'FLfp';

/** to the window: show the dialog that makes a film (key V) */
static const uint32 kFlowFilmDialog = 'FLfd';

/** the signature of the program that makes a film: a copy of Flow that runs next to it, so that the flight can go on while the film is made (one film at a time: a second program with this signature does not start) */
extern const char* const kFilmSignature;

/** the signature of Flow itself, where a film reports to */
inline constexpr const char* kFlowSignature = "application/x-vnd.sen-labs.sen-flow";

/**
 * The dialog "Make a film": the theme, the length, the size, the frame rate, the format, the music and the file. A film is made by a second Flow (`sen_flow --render ...`, which
 * flies as fast as the machine can and writes the frames), started from here; it reports how far it is, and Stop ends it.
 */
class FilmWindow : public BWindow {
public:
					FilmWindow(int theme, uint32_t seed);
	virtual			~FilmWindow();

	virtual bool	QuitRequested();
	virtual void	MessageReceived(BMessage* message);

	/** the theme and the journey that the flight shows now, offered for the next film (not while one is being made) */
	void			Offer(int theme, uint32_t seed);
	/** a film is being made */
	bool			Busy() const { return fTeam >= 0; }

private:
	void			_Start();
	void			_Stop();
	void			_Update();
	void			_Finished(const char* text, bool ok);
	std::string		_Path() const;
	void			_FixExtension();
	bool			_Launch(const std::string& path);

	BMenuField*		fThemeField;
	BMenuField*		fLengthField;
	BMenuField*		fSizeField;
	BMenuField*		fRateField;
	BMenuField*		fFormatField;
	BCheckBox*		fMusic;
	BTextControl*	fFile;
	BButton*		fChoose;
	BButton*		fStart;
	BButton*		fClose;
	BStatusBar*		fBar;
	BStringView*	fStatus;
	BFilePanel*		fPanel;
	BMessageRunner*	fCheck;
	uint32_t		fSeed;
	team_id			fTeam;
	bigtime_t		fStopped;		///< when Stop was asked, 0 = not
	bool			fFinishedByReport;
};

}	// namespace flow
}	// namespace sen
