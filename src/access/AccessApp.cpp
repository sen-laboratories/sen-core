/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * sen_access: the dialog that sets the access level of files and folders (public, restricted, private). The Tracker add-on "Set Access to…" starts it with the selection;
 * it can also be started with paths: `sen_access <file or folder>...`.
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
		for (int32 i = 1; i < argc; i++) {
			entry_ref ref;
			if (get_ref_for_path(argv[i], &ref) == B_OK)
				refs.push_back(ref);
			else
				fprintf(stderr, "sen_access: %s: not found\n", argv[i]);
		}
		_Open(refs);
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
	void
	_Open(const std::vector<entry_ref>& refs)
	{
		if (refs.empty())
			return;
		fOpened = true;
		fWindows++;
		(new sen::access::AccessWindow(refs))->Show();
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
