/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Messenger.h>
#include <OS.h>
#include <Window.h>

#include <string>
#include <vector>

#include "../ui/ContextList.h"

class BButton;
class BCheckBox;
class BFilePanel;
class BMenuField;
class BRadioButton;
class BMessageRunner;
class BStatusBar;
class BStringView;
class BTextControl;

namespace sen {
namespace graph {
class TimeFrameSlider;
}
namespace flow {

/** to the application of a movie that is being made, from the program that makes it: how far it is (`state` running, done or failed; `done` and `total` in seconds; `text` for a failure) */
static const uint32 kFlowFilmProgress = 'FLfp';

/** to the window: show the dialog that makes a movie (key V) */
static const uint32 kFlowFilmDialog = 'FLfd';

/** to the window of the flight: how far the movie is (`fraction` 0 .. 1, less than 0 when none is being made, `text`): it is drawn over the flight, as a blue bar */
static const uint32 kFlowFilmOverlay = 'FLfo';

/** to the window of the flight, from the bar: stop the movie */
static const uint32 kFlowFilmStop = 'FLst';

/** to the dialog: the flight is closed (`alone`) and the dialog is all there is of Flow, or it is back */
static const uint32 kFlowFilmAlone = 'FLal';

/** to the window of the flight, from a dialog that was alone: it is closed, Flow ends */
static const uint32 kFlowFilmClosed = 'FLcl';

/** the signature of the program that makes a movie: a copy of Flow that runs next to it, so that the flight can go on while the movie is made (one movie at a time: a second program with this signature does not start) */
extern const char* const kFilmSignature;

/** the signature of Flow itself, where a movie reports to */
inline constexpr const char* kFlowSignature = "application/x-vnd.sen-labs.sen-flow";

/**
 * The dialog "Render movie": the theme, the length, the size, the frame rate, the format, the access levels of what it shows, the music, the file and the end credits. A movie is made by a second Flow (`sen_flow --render ...`, which
 * flies as fast as the machine can and writes the frames), started from here; it reports how far it is, and Stop ends it. The movie does not depend on Flow: it goes on when Flow is closed.
 * When the flight is closed while the dialog is open, the dialog stays (kFlowFilmAlone): it then shows how far the movie is itself, and closing it ends Flow.
 */
class FilmWindow : public BWindow {
public:
					/** @p flight is the window of the flight, where the bar of the progress is drawn while the dialog is put away */
					FilmWindow(int theme, bool cycle, uint32_t seed, BMessenger flight);
	virtual			~FilmWindow();

	virtual bool	QuitRequested();
	virtual void	MessageReceived(BMessage* message);

	/** the theme (or Auto-Cycle, @p cycle) and the journey that the flight has now, offered for the next movie (not while one is being made) */
	void			Offer(int theme, bool cycle, uint32_t seed);
	/** what the dialog is set to (length, size, speed, format, time frame, music, file, and where the window is) is kept for the next start of Flow */
	void			SaveSettings();
	/** a movie is being made */
	bool			Busy() const { return fTeam >= 0; }

private:
	void			_MarkTheme(int theme, bool cycle);
	int				fFlightTheme = 0;	///< the theme of the flight: with Auto-Cycle the movie begins with it
	void			_Overlay(float fraction, const char* text);
	void			_RestoreSettings();
	void			_Start();
	/** the movie itself, once the check of the metadata says to go on */
	void			_Render();
	/** asks the server whether files of the chosen contexts miss metadata (it shows SENricherr if so); false if there is nobody to ask */
	bool			_CheckMetadata();
	void			_Checked(bool proceed);
	/** the chosen contexts, empty for everything; the chosen access levels, as sen::access::Levels */
	std::vector<std::string>	_Contexts() const;
	uint32			_Levels() const;
	void			_Stop();
	void			_Update();
	void			_Finished(const char* text, bool ok, bool show = true);
	std::string		_Path() const;
	void			_FixExtension();
	bool			_Launch(const std::string& path);

	BMenuField*		fThemeField;
	BMenuField*		fTurnsField;
	BMenuField*		fLengthField;
	BMenuField*		fSizeField;
	BMenuField*		fRateField;
	BMenuField*		fFormatField;
	sen::graph::TimeFrameSlider*	fFrame;
	BCheckBox*		fMusic;
	BTextControl*	fFile;
	BButton*		fChoose;
	BCheckBox*		fLevels[3];		///< the access levels of what the movie shows: public, restricted, private
	std::string		fCurrentContext;
	BRadioButton*	fCurrentOption;		///< the movie is of the current context, or of those chosen in the list
	BRadioButton*	fSelectedOption;
	sen::ui::ContextList*	fContextList;
	BCheckBox*		fCredits;		///< the end credits: whether there are any, how long, and whether they roll
	BCheckBox*		fCreditsRolling;
	BMenuField*		fCreditsLength;
	BButton*		fStart;
	BButton*		fClose;
	BStatusBar*		fBar;
	BStringView*	fStatus;
	BFilePanel*		fPanel;
	BMessageRunner*	fCheck;
	BMessenger		fFlight;
	float			fLastFraction = 0;
	uint32_t		fSeed;
	team_id			fTeam;
	bigtime_t		fStopped;		///< when Stop was asked, 0 = not
	bool			fFinishedByReport;
	bool			fAlone = false;		///< the flight is closed: there is only this dialog
	bool			fMade = false;		///< alone: the movie has been rendered, the button says Close
	bool			fChecking = false;	///< the metadata is being looked at, or its window waits for the user
	bool			fTaken = false;		///< the server has taken the check: its answer comes later
	std::string		fPending;			///< the file of the movie that waits for it
};

}	// namespace flow
}	// namespace sen
