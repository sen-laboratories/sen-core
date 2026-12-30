/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * sen_access: the dialog that sets the access level of files and folders (public, restricted, private). The Tracker add-on "Set Access to…" starts it with the selection;
 * it can also be started with paths: `sen_access <file or folder>...`. With a level it applies it at once and shows the progress (Akita does this for the contents of a folder):
 * `sen_access --level <public|restricted|private> [--recursive] <file or folder>...`.
 */

#include <Application.h>
#include <Entry.h>
#include <Path.h>

#include <stdio.h>
#include <string.h>

#include <vector>

#include "AccessWindow.h"

namespace {

const char* const kSignature = "application/x-vnd.sen-labs.sen-access";
const uint32 kWindowClosed = 'ACcl';

class AccessApp : public BApplication {
public:
	AccessApp() : BApplication(kSignature), fWindows(0), fOpened(false) {}

	virtual void
	RefsReceived(BMessage* message)
	{
		std::vector<entry_ref> refs;
		entry_ref ref;
		for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; i++)
			refs.push_back(ref);
		_Open(refs);
	}

	virtual void
	ArgvReceived(int32 argc, char** argv)
	{
		std::vector<entry_ref> refs;
		const char* level = NULL;
		bool recursive = false;
		for (int32 i = 1; i < argc; i++) {
			if (strcmp(argv[i], "--level") == 0 && i + 1 < argc) {
				level = argv[++i];
				continue;
			}
			if (strcmp(argv[i], "--recursive") == 0) {
				recursive = true;
				continue;
			}
			entry_ref ref;
			if (get_ref_for_path(argv[i], &ref) == B_OK)
				refs.push_back(ref);
			else
				fprintf(stderr, "sen_access: %s: not found\n", argv[i]);
		}
		if (level != NULL && strcasecmp(level, sen::access::Key(sen::access::Parse(level))) != 0) {
			// (what is none of the three is not read as private here: nothing is changed)
			fprintf(stderr, "sen_access: %s: not a level (public, restricted, private)\n", level);
			return;
		}
		sen::access::AccessWindow* window = _Open(refs);
		if (window != NULL && level != NULL && window->Lock()) {
			window->Apply(sen::access::Parse(level), recursive);
			window->Unlock();
		}
	}

	virtual void
	ReadyToRun()
	{
		if (!fOpened)
			PostMessage(B_QUIT_REQUESTED);	// (started without anything to do)
	}

	virtual void
	MessageReceived(BMessage* message)
	{
		if (message->what == kWindowClosed) {
			if (--fWindows <= 0)
				PostMessage(B_QUIT_REQUESTED);
			return;
		}
		BApplication::MessageReceived(message);
	}

private:
	sen::access::AccessWindow*
	_Open(const std::vector<entry_ref>& refs)
	{
		if (refs.empty())
			return NULL;
		fOpened = true;
		fWindows++;
		sen::access::AccessWindow* window = new sen::access::AccessWindow(refs);
		window->Show();
		return window;
	}

	int32	fWindows;
	bool	fOpened;
};

}	// namespace


int
main()
{
	AccessApp app;
	app.Run();
	return 0;
}
