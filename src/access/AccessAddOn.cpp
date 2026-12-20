/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * The Tracker add-on "Set Access to…": it hands the selection to the application sen_access, which asks for the level and sets it. The add-on runs inside the file manager, so it does no
 * work of its own: a dialog that waits there would hold the file manager's thread, and a fault in it would be a fault of the file manager.
 *
 * Tracker calls process_refs() with the selected items; with nothing selected it is the folder of the window that is meant.
 */

#include <Alert.h>
#include <Entry.h>
#include <Message.h>
#include <Roster.h>

extern "C" void
process_refs(entry_ref directory, BMessage* refs, void* /*reserved*/)
{
	BMessage message(B_REFS_RECEIVED);
	entry_ref ref;
	for (int32 i = 0; refs != NULL && refs->FindRef("refs", i, &ref) == B_OK; i++)
		message.AddRef("refs", &ref);
	if (message.IsEmpty())
		message.AddRef("refs", &directory);

	const status_t status = be_roster->Launch("application/x-vnd.sen-labs.sen-access", &message);
	if (status != B_OK && status != B_ALREADY_RUNNING) {
		BAlert* alert = new BAlert("", "The application that sets the access level (sen_access) could not be started. It belongs to the package sen_core.",
			"OK", NULL, NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
		alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
		alert->Go();
	}
}
