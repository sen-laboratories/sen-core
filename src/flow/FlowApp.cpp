/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowFilm.h"
#include "FlowSettings.h"
#include "FlowView.h"

#include "../graph/GraphData.h"
#include "../graph/TimeFrame.h"

#include <Application.h>
#include <GroupLayout.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <Roster.h>
#include <List.h>
#include <Screen.h>
#include <View.h>
#include <Window.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include <sen/SenAccess.h>
#include <spdlog/spdlog.h>

using namespace sen::flow;

static const uint32 kGraphRead = 'FLgr';
static const uint32 kFlowCursorCheck = 'FLcc';
static const uint32 kFlowFadeDone = 'FLfe';

/** where the window was when Flow was left (a position and size that still show on the screen), else where it starts */
static BRect
InitialFrame(const FlowOptions& options)
{
	if (!options.render.empty())
		return BRect(10, 30, 10 + options.renderWidth - 1, 30 + options.renderHeight - 1);
	BRect frame(60, 60, 1019, 619);
	BRect wanted;
	if (!options.background && GetFlowRect("window", &wanted) && wanted.Width() >= 319 && wanted.Height() >= 199) {
		const BRect screen = BScreen().Frame();
		// (a screen that is gone, or smaller than before: at least a good part of the window must be on one)
		const BRect shown = wanted & screen;
		if (shown.IsValid() && shown.Width() >= 200 && shown.Height() >= 120)
			frame = wanted;
	}
	return frame;
}


/** to the window: the application quits (all of it, not only the flight) */
static const uint32 kFlowQuit = 'FLqt';

/** to the window: Flow was started again, the flight comes to the front, or back if it was closed */
static const uint32 kFlowReturn = 'FLrt';

/** The window of Flow: just the picture. The full screen is a window without a border that covers the screen. */
class FlowWindow : public BWindow {
public:
	FlowWindow(const FlowOptions& options)
		:
		BWindow(InitialFrame(options), "SEN Flow", B_TITLED_WINDOW, B_QUIT_ON_WINDOW_CLOSE | B_AUTO_UPDATE_SIZE_LIMITS),
		fView(new FlowView(options)),
		fFull(false),
		fCursorHidden(false),
		fLastMove(0),
		fCursorRunner(NULL),
		fFilm(NULL),
		fFadeRunner(NULL),
		fFading(false),
		fSince(options.since),
		fRendering(!options.render.empty())
	{
		// (the picture fills the window: a view without a layout would keep its size of nothing)
		BLayoutBuilder::Group<>(this, B_VERTICAL, 0).Add(fView);
		// (Alt+Q is the one of every window: it quits the application; Alt+W and the close box close the flight)
		AddShortcut('W', B_COMMAND_KEY, new BMessage(B_QUIT_REQUESTED));
	}

	virtual bool QuitRequested()
	{
		// (a flight that is closed already is not on the screen: only the dialog, or quitting, ends Flow)
		if (fAlone && !fQuitting)
			return false;
		// a soft end: the picture goes dark and the music down (not in the program that makes a movie: it has no one to hear it); a second request ends it at once
		if (!fFading && !fRendering && !fAlone) {
			fFading = true;
			fView->FadeOut(1.8f);
			delete fFadeRunner;
			fFadeRunner = new BMessageRunner(BMessenger(this), new BMessage(kFlowFadeDone), 1900000, 1);
			return false;
		}
		delete fFadeRunner;
		fFadeRunner = NULL;
		// closing the flight while the dialog Render movie is open leaves the dialog: the movie can be rendered without the flight (quitting ends both)
		if (!fQuitting && !fAlone && _FilmDialogShown()) {
			_CloseFlight();
			return false;
		}
		if (!fRendering && !fAlone)
			_KeepPlace();
		_Full(false);
		delete fCursorRunner;
		fCursorRunner = NULL;
		_CloseFilmDialog();
		be_app->PostMessage(B_QUIT_REQUESTED);
		return true;
	}

	virtual void MessageReceived(BMessage* message)
	{
		switch (message->what) {
			case kGraphRead:
			{
				sen::graph::Collected* collected = NULL;
				if (message->FindPointer("collected", (void**) &collected) == B_OK && collected != NULL) {
					// a review: only what changed in the time frame, with what it is related to
					const sen::graph::Graph part = sen::graph::InTimeFrame(collected->graph, collected->modified, fSince);
					if (fSince > 0 && part.Nodes().empty() && fRendering)
						fView->FilmFailed("No object was changed in this time frame: there is nothing to render a movie of.");
					else
						fView->SetGraph(part, collected->refs);
					delete collected;
				}
				break;
			}
			case kFlowFullScreen:
				_Full(!fFull);
				break;
			case kFlowLeaveFullScreen:
				_Full(false);
				break;
			case kFlowFilmDialog:
				if (fFilm == NULL)
					fFilm = new FilmWindow(fView->ThemeIndex(), fView->Cycles(), fView->Seed(), BMessenger(this));
				else
					fFilm->Offer(fView->ThemeIndex(), fView->Cycles(), fView->Seed());
				if (fFilm->Lock()) {
					if (fFilm->IsHidden())
						fFilm->Show();
					fFilm->Activate();
					fFilm->Unlock();
				}
				break;
			case kFlowFilmProgress:
				// (a movie that an earlier Flow asked for: the dialog is made, hidden, and takes it over)
				if (fFilm == NULL && !fRendering && strcmp(message->GetString("state", ""), "running") == 0) {
					fFilm = new FilmWindow(fView->ThemeIndex(), fView->Cycles(), fView->Seed(), BMessenger(this));
					fFilm->Run();
				}
				if (fFilm != NULL)
					fFilm->PostMessage(message);
				break;
			case kFlowFilmOverlay:
				fView->SetFilmProgress(message->GetFloat("fraction", -1), message->GetString("text", ""));
				break;
			case kFlowFilmStop:
				if (fFilm != NULL)
					fFilm->PostMessage('FMst');
				break;
			case kFlowQuit:
				fQuitting = true;
				PostMessage(B_QUIT_REQUESTED);
				break;
			case kFlowFilmClosed:
				if (fAlone) {
					fQuitting = true;
					PostMessage(B_QUIT_REQUESTED);
				}
				break;
			case kFlowReturn:
				_Return();
				break;
			case kFlowFadeDone:
				if (fFading)
					PostMessage(B_QUIT_REQUESTED);		// (the fade is over: the second request is the real one)
				break;
			case kFlowMouseMoved:
				// (in the full screen the pointer is shown while it moves, so that nodes can be pointed at, and goes away after a few seconds of rest)
				fLastMove = system_time();
				if (fFull && fCursorHidden) {
					be_app->ShowCursor();
					fCursorHidden = false;
				}
				break;
			case kFlowCursorCheck:
				if (fFull && !fCursorHidden && system_time() - fLastMove > 3000000) {
					be_app->HideCursor();
					fCursorHidden = true;
				}
				break;
			default:
				BWindow::MessageReceived(message);
		}
	}

private:
	/** the dialog goes with Flow; a movie that is being made goes on by itself, and the next Flow takes it over */
	void _CloseFilmDialog()
	{
		if (fFilm != NULL && fFilm->Lock()) {
			fFilm->SaveSettings();
			fFilm->Quit();
			fFilm = NULL;
		}
	}

	/** what Flow is left as is the way it starts the next time: the place and size of the window (the one it has when it is not full screen) and the full screen */
	void _KeepPlace()
	{
		const BRect frame = fFull ? fWindowFrame : Frame();
		BMessage settings = ReadFlowSettings();
		settings.RemoveName("window");
		settings.RemoveName("full_screen");
		settings.AddRect("window", frame);
		settings.AddBool("full_screen", fFull);
		WriteFlowSettings(settings);
	}

	bool _FilmDialogShown()
	{
		if (fFilm == NULL || !fFilm->Lock())
			return false;
		const bool shown = !fFilm->IsHidden();
		fFilm->Unlock();
		return shown;
	}

	void _TellDialog(bool alone)
	{
		if (fFilm == NULL)
			return;
		BMessage message(kFlowFilmAlone);
		message.AddBool("alone", alone);
		fFilm->PostMessage(&message);
	}

	/** the flight goes, the program and the dialog stay */
	void _CloseFlight()
	{
		_KeepPlace();
		_Full(false);
		fFading = false;
		fAlone = true;
		fView->Rest();
		Hide();
		_TellDialog(true);
	}

	void _Return()
	{
		if (fAlone) {
			fAlone = false;
			fView->Wake();
			Show();
			_TellDialog(false);
		}
		if (IsMinimized())
			Minimize(false);
		Activate();
	}

	void _Full(bool on)
	{
		if (on == fFull)
			return;
		fFull = on;
		fView->SetFullScreen(on);
		if (on) {
			fWindowFrame = Frame();
			const BRect screen = BScreen(this).Frame();
			SetLook(B_NO_BORDER_WINDOW_LOOK);
			SetFeel(B_MODAL_ALL_WINDOW_FEEL);
			MoveTo(screen.LeftTop());
			ResizeTo(screen.Width(), screen.Height());
			// (the pointer stays for the first seconds, then it hides itself when it rests: see kFlowCursorCheck)
			fLastMove = system_time();
			delete fCursorRunner;
			fCursorRunner = new BMessageRunner(BMessenger(this), new BMessage(kFlowCursorCheck), 1000000);
		} else {
			delete fCursorRunner;
			fCursorRunner = NULL;
			if (fCursorHidden) {
				be_app->ShowCursor();
				fCursorHidden = false;
			}
			SetFeel(B_NORMAL_WINDOW_FEEL);
			SetLook(B_TITLED_WINDOW_LOOK);
			MoveTo(fWindowFrame.LeftTop());
			ResizeTo(fWindowFrame.Width(), fWindowFrame.Height());
		}
	}

	FlowView*	fView;
	bool		fFull;
	bool		fCursorHidden;
	BRect		fWindowFrame;
	bigtime_t	fLastMove;
	BMessageRunner*	fCursorRunner;
	FilmWindow*	fFilm;
	BMessageRunner*	fFadeRunner;
	bool		fFading;		///< the soft end has begun (the next request to quit is the real one)
	time_t		fSince;			///< the time frame of a review (0: everything)
	bool		fRendering;		///< this program makes a movie
	bool		fQuitting = false;	///< the application was asked to quit
	bool		fAlone = false;		///< the flight is closed, only the dialog Render movie is left
};


/** sen_flow: the application of SEN Flow, a slow flight through the graph of the objects. A separate program, so that the picture (and later the music) never burdens or endangers the server. */
class FlowApp : public BApplication {
public:
	/** @p signature is the one of Flow, or the one of the program that makes a movie (a copy of Flow that runs next to it: see FilmWindow) */
	FlowApp(const char* signature) : BApplication(signature), fWindow(NULL) {}

	/** the reports of a movie that is being made, and the like: they go to the window */
	virtual void MessageReceived(BMessage* message)
	{
		if (message->what == kFlowFilmProgress && fWindow != NULL)
			fWindow->PostMessage(message);
		else if (message->what == B_SILENT_RELAUNCH && fWindow != NULL)
			fWindow->PostMessage(kFlowReturn);
		else
			BApplication::MessageReceived(message);
	}

	virtual bool QuitRequested()
	{
		// the window ends a movie that is being made, in its own thread: waiting here would hold the lock of the application, and the small dialog that says what is being waited for could not be drawn
		if (fWindow != NULL && BMessenger(fWindow).IsValid() && !fQuitAsked) {
			fQuitAsked = true;
			fWindow->PostMessage(kFlowQuit);
			return false;
		}
		return BApplication::QuitRequested();
	}

	virtual void ArgvReceived(int32 argc, char** argv)
	{
		for (int32 i = 1; i < argc; i++) {
			if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc)
				fOptions.seed = static_cast<uint32_t>(atol(argv[++i]));
			else if (strcmp(argv[i], "--stats") == 0)
				fOptions.stats = true;
			else if (strcmp(argv[i], "--info") == 0)
				fOptions.info = true;
			else if (strcmp(argv[i], "--keys") == 0)
				fOptions.keys = true;
			else if (strcmp(argv[i], "--cycle") == 0)
				fOptions.cycle = true;
			else if (strcmp(argv[i], "--since") == 0 && i + 1 < argc)
				fOptions.since = static_cast<time_t>(atoll(argv[++i]));
			else if (strcmp(argv[i], "--turns") == 0 && i + 1 < argc)
				fOptions.turnSeconds = atoi(argv[++i]);
			else if (strcmp(argv[i], "--background") == 0)
				fOptions.background = true;
			else if (strcmp(argv[i], "--no-sound") == 0)
				fOptions.sound = fOptions.renderSound = false;
			else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc)
			{
				fOptions.theme = atoi(argv[++i]);
				fThemeGiven = true;
			}
			else if (strcmp(argv[i], "--credits") == 0 && i + 2 < argc) {
				fOptions.credits = argv[++i];
				fOptions.creditsSeconds = std::max(0, atoi(argv[++i]));
			}
			else if (strcmp(argv[i], "--still-credits") == 0)
				fOptions.creditsRolling = false;
			else if (strcmp(argv[i], "--context") == 0 && i + 1 < argc)
				fOptions.contexts.push_back(argv[++i]);
			else if (strcmp(argv[i], "--access") == 0 && i + 1 < argc) {
				// --access public,restricted,private
				std::string levels = argv[++i];
				fOptions.levels = 0;
				for (size_t start = 0; start < levels.size();) {
					const size_t end = std::min(levels.find(',', start), levels.size());
					fOptions.levels |= sen::access::Bit(sen::access::Parse(levels.substr(start, end - start)));
					start = end + 1;
				}
			}
			else if (strcmp(argv[i], "--render") == 0 && i + 2 < argc) {
				// --render <file.mkv|.avi|.ogv> <seconds|all> [<width>x<height> [<frames a second>]]: a video of the flight with its music, made as fast as the machine can (--no-sound: the picture only)
				fOptions.render = argv[++i];
				// (a length in seconds, or "all": until every Context was visited and its nodes shown)
				const char* length = argv[++i];
				fOptions.renderTour = strcmp(length, "all") == 0;
				fOptions.renderSeconds = fOptions.renderTour ? 0 : std::max(1, atoi(length));
				fOptions.renderWidth = 1280;
				fOptions.renderHeight = 720;
				int width = 0, height = 0;
				if (i + 1 < argc && sscanf(argv[i + 1], "%dx%d", &width, &height) == 2 && width >= 320 && height >= 200) {
					fOptions.renderWidth = width;
					fOptions.renderHeight = height;
					i++;
					if (i + 1 < argc && atoi(argv[i + 1]) > 0)
						fOptions.renderFps = std::min(60, atoi(argv[++i]));
				}
				fOptions.sound = false;
			}
			else if (strcmp(argv[i], "--dump") == 0 && i + 3 < argc) {
				// --dump <files> <count> <seconds between two>
				fOptions.dump = argv[++i];
				fOptions.dumpCount = atoi(argv[++i]);
				fOptions.dumpEvery = static_cast<float>(atof(argv[++i]));
			}
		}
	}

	virtual void ReadyToRun()
	{
		// One flight at a time: a second start brings the first to the front (the movie program has a signature of its own and runs beside it)
		if (strcmp(Signature(), kFlowSignature) == 0 && fOptions.render.empty()) {
			BList teams;
			be_roster->GetAppList(kFlowSignature, &teams);
			for (int32 i = 0; i < teams.CountItems(); i++) {
				const team_id team = static_cast<team_id>(reinterpret_cast<addr_t>(teams.ItemAt(i)));
				if (team != Team()) {
					BMessenger(NULL, team).SendMessage(B_SILENT_RELAUNCH);
					PostMessage(B_QUIT_REQUESTED);
					return;
				}
			}
		}
		if (fOptions.render.empty() && !fOptions.background) {
			// what was chosen the last time: the theme (unless one is asked for) and a new theme with every Context
			if (!fThemeGiven)
				fOptions.theme = std::max(0, std::min(kThemeCount - 1, GetFlowInt("theme", fOptions.theme)));
			if (!fOptions.cycle)
				fOptions.cycle = GetFlowBool("cycle", false);
		}
		fWindow = new FlowWindow(fOptions);
		// The movie that the dialog asks for is made in a window that is never shown: it is only there to have the size of the picture (a window that is shown, or
		// minimised, comes to the front and hides the dialog, and every frame of it would be drawn on the screen as well).
		if (fOptions.background)
			fWindow->Run();
		else {
			fWindow->Show();
			// (full screen, as it was left)
			if (fOptions.render.empty() && GetFlowBool("full_screen", false))
				fWindow->PostMessage(kFlowFullScreen);
		}
		thread_id reader = spawn_thread(_Read, "flow read", B_NORMAL_PRIORITY, new BMessenger(fWindow));
		if (reader >= 0)
			resume_thread(reader);
	}

private:
	/** the objects are read from the disk once (a thread of its own: it takes a while), then Flow has its snapshot and asks nothing more */
	static int32 _Read(void* data)
	{
		BMessenger* window = static_cast<BMessenger*>(data);
		sen::graph::Collected* collected = new sen::graph::Collected();
		sen::graph::Collect(collected, 5000);
		BMessage done(kGraphRead);
		done.AddPointer("collected", collected);
		if (window->SendMessage(&done) != B_OK)
			delete collected;
		delete window;
		return 0;
	}

	FlowOptions		fOptions;
	FlowWindow*		fWindow;
	bool			fQuitAsked = false;
	bool			fThemeGiven = false;		///< --theme: not what was kept
};


int
main(int argc, char** argv)
{
	spdlog::set_level(spdlog::level::warn);
	// (a movie is made by a copy of Flow with a signature of its own: the one of Flow is a single launch, and the flight goes on in the first one)
	bool movie = false;
	for (int i = 1; i < argc; i++)
		movie = movie || strcmp(argv[i], "--render") == 0;
	FlowApp app(movie ? kFilmSignature : kFlowSignature);
	app.Run();
	return 0;
}
