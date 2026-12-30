/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Entry.h>
#include <Messenger.h>
#include <Node.h>
#include <String.h>

#include <set>
#include <string>
#include <vector>

#include <sen/SenStripeDialog.h>

#include "Worker.h"

class BButton;
class BStatusBar;
class BTextView;
class BView;
class RelationHandler;
class SenConfigHandler;

namespace sen {
namespace ui {

/**
 * SENricherr, the window for missing metadata (sen::cmd::kUiShowMetadata): the files of contexts that no plugin has described. These are files that are of no type of SEN (no entity type, no `META:TYPE`) or
 * without technical provenance (`pav:importedBy`, see SenProvenance.h): the graph has little more than their names. They can be enriched in one go: one sen::cmd::kEnrichRefs for the
 * files of a type after the other, quiet (no dialogs, no notifications) and without overwriting what a file has.
 *
 * From the Deskbar menu it works on the current context only, as *Enrich* does elsewhere. A program that wants to know before it shows the graph (Flow, before it renders a movie) names
 * the contexts that it shows: the files of all of them are enriched, and the window says that it may take a while if they are many.
 *
 * What a plugin makes of a file (authors, places, topics) goes into the contexts in view that the file is in: the current context from the menu, the chosen ones for a program. The
 * request names them (`SEN:context`). That program is told with
 * sen::cmd::kUiMetadataChecked whether to go on; nothing is shown to it when no file is missing anything.
 *
 * It looks like the About windows (sento: SenStripeDialog.h), with its own picture on the stripe.
 */
class MetadataWindow : public sen::StripeDialog {
public:
	/** @param request the message kUiShowMetadata: the contexts (`SEN:context`, none = the current one), the access levels (`SEN:accessLevels`) and who is to be told (`reply_to`) */
					MetadataWindow(SenConfigHandler* config, RelationHandler* relations, const BMessage& request);
	virtual			~MetadataWindow();

	virtual bool	QuitRequested();
	virtual void	MessageReceived(BMessage* message);

private:
	enum State { kChecking, kFound, kEnriching, kDone };

	/** a file of the batch that is at the plugin */
	struct Item {
		entry_ref	ref;
		BNode		node;				///< open while it is enriched: a plugin may rename the file
		bool		reported = false;	///< its plugin has said what became of it, or it has none
		bool		counted = false;	///< it is in one of the three numbers of the status line
		bool		handled = false;	///< the server has found a plugin for it
		entry_ref	plugin;
	};

	void			_Check();
	void			_Found(const BMessage* result);
	void			_Enrich();
	void			_SendNextBatch();
	void			_CountBatch();
	/** enriched or not: what counts is that a plugin has written */
	void			_Count(Item& item);
	/** the file that the plugins are at: its name at the bar, the icon of its plugin on the stripe */
	void			_ShowCurrent();
	/** the picture of SENricherr on the stripe, or the icon of @p plugin */
	void			_ShowPicture(const entry_ref* plugin);
	/** the status line: how many files were enriched, skipped, or had nothing found */
	void			_UpdateTally();
	void			_Finish();
	void			_Tell(bool proceed);
	void			_Update();
	/** the context that is current now */
	static std::string	_CurrentContext();

	SenConfigHandler*	fConfig;
	RelationHandler*	fRelations;
	Worker*				fWorker;
	BMessenger			fCaller;		///< who waits to hear whether to go on; not valid for the menu
	bool				fTold = false;
	std::vector<std::string>	fContexts;
	uint32				fLevels;
	State				fState = kChecking;
	int32				fSerial = 0;

	std::string			fCurrent;		///< the menu: the current context at the time of the check
	/** a file that misses something */
	struct Missing {
		BString						type;		///< what decides the plugin
		std::vector<std::string>	contexts;	///< those that what is made of it goes into, the first one first
		entry_ref					ref;
	};
	/** the files that miss something, ordered by type and contexts */
	std::vector<Missing>	fFiles;
	size_t				fNext = 0;			///< the first that was not sent
	std::vector<Item>	fBatch;
	std::vector<entry_ref>	fHandled;		///< of the batch: a plugin was found for them
	std::vector<entry_ref>	fEnded;			///< of the batch: their plugin has ended
	bool				fAnswered = false;	///< the server has said which of the batch it handles
	int32				fEnriched = 0;
	int32				fFailed = 0;
	std::vector<BString>	fSkippedNames;	///< no plugin for them
	std::vector<BString>	fFailedNames;	///< a plugin found nothing
	std::vector<BString>	fHeldNames;		///< restricted or private, and the user said no to looking them up
	bool				fAllowed = false;	///< the user said yes to it, for this run
	entry_ref			fShownPlugin;		///< whose icon is on the stripe (none: the picture of SENricherr)
	bool				fShowsPlugin = false;
	bool				fStopped = false;

	BTextView*			fStatus;
	BTextView*			fNote;
	BTextView*			fHint;
	BStatusBar*			fBar;
	BTextView*			fTally;			///< the status line
	BButton*			fClose;
	BButton*			fIgnore = NULL;
	BButton*			fAction;
};

}	// namespace ui
}	// namespace sen
