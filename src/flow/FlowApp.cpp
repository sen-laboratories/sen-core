/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowView.h"

#include "../graph/GraphData.h"

#include <Application.h>
#include <GroupLayout.h>
#include <LayoutBuilder.h>
#include <Screen.h>
#include <View.h>
#include <Window.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include <spdlog/spdlog.h>

using namespace sen::flow;

static const uint32 kGraphRead = 'FLgr';

/** The window of Flow: just the picture. The full screen is a window without a border that covers the screen. */
class FlowWindow : public BWindow {
public:
	FlowWindow(const FlowOptions& options)
		:
		BWindow(options.render.empty() ? BRect(60, 60, 1019, 619) : BRect(10, 30, 10 + options.renderWidth - 1, 30 + options.renderHeight - 1), "SEN Flow", B_TITLED_WINDOW, B_QUIT_ON_WINDOW_CLOSE | B_AUTO_UPDATE_SIZE_LIMITS),
		fView(new FlowView(options)),
		fFull(false),
		fCursorHidden(false)
	{
		// (the picture fills the window: a view without a layout would keep its size of nothing)
		BLayoutBuilder::Group<>(this, B_VERTICAL, 0).Add(fView);
		AddShortcut('Q', B_COMMAND_KEY, new BMessage(B_QUIT_REQUESTED));
		AddShortcut('W', B_COMMAND_KEY, new BMessage(B_QUIT_REQUESTED));
	}

	virtual bool QuitRequested()
	{
		_Full(false);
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
					fView->SetGraph(collected->graph, collected->refs);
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
			default:
				BWindow::MessageReceived(message);
		}
	}

private:
	void _Full(bool on)
	{
		if (on == fFull)
			return;
		fFull = on;
		if (on) {
			fWindowFrame = Frame();
			const BRect screen = BScreen(this).Frame();
			SetLook(B_NO_BORDER_WINDOW_LOOK);
			SetFeel(B_MODAL_ALL_WINDOW_FEEL);
			MoveTo(screen.LeftTop());
			ResizeTo(screen.Width(), screen.Height());
			if (!fCursorHidden) {
				be_app->HideCursor();
				fCursorHidden = true;
			}
		} else {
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
};


/** sen_flow: the application of SEN Flow, a slow flight through the graph of the objects. A separate program, so that the picture (and later the music) never burdens or endangers the server. */
class FlowApp : public BApplication {
public:
	FlowApp() : BApplication("application/x-vnd.sen-labs.sen-flow"), fWindow(NULL) {}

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
			else if (strcmp(argv[i], "--no-sound") == 0)
				fOptions.sound = fOptions.renderSound = false;
			else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc)
				fOptions.theme = atoi(argv[++i]);
			else if (strcmp(argv[i], "--render") == 0 && i + 2 < argc) {
				// --render <file.mkv|.avi|.ogv> <seconds> [<width>x<height> [<frames a second>]]: a video of the flight with its music, made as fast as the machine can (--no-sound: the picture only)
				fOptions.render = argv[++i];
				fOptions.renderSeconds = std::max(1, atoi(argv[++i]));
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
		fWindow = new FlowWindow(fOptions);
		fWindow->Show();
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
};


int
main()
{
	spdlog::set_level(spdlog::level::warn);
	FlowApp app;
	app.Run();
	return 0;
}
