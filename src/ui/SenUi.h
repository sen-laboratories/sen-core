/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <map>
#include <string>
#include <vector>
#include <MessageRunner.h>
#include <Messenger.h>
#include <Node.h>
#include <StringList.h>

class BMessage;
class BWindow;
class RelationHandler;
class SenConfigHandler;

namespace sen {
namespace ui {

/**
 * What the Deskbar menu of SEN does: the item in the Deskbar (see DeskbarView) sends messages to the server (the Deskbar is another team and
 * is not to hold up windows or queries), and this shows the windows (Info, Check, Settings, About), makes the query files that Tracker opens,
 * shows the ontologies and asks before the server quits (or restarts it).
 */
class SenUi {
public:
					SenUi(SenConfigHandler* config, RelationHandler* relations);
					~SenUi();

	/** Handle a message of the menu; false if it is not one. */
	bool			Handle(BMessage* message);

	/** Close the windows. */
	void			CloseWindows();

	/** Note the folder of the current context (call when the settings are loaded). */
	void			RememberCurrentContext();
	/** Asks how to report a problem, from the menu or after a crash of the server (@p crashed). */
	void			AskToReport(bool crashed);

	/** The entity types that were installed or changed: if a plugin is the preferred application of one, the user is asked which application opens them. */
	void			AskAboutTypeApps(const BStringList& types);

	/** A node monitor message `B_ENTRY_MOVED`: a renamed current context stays the current one. */
	void			ContextEntryMoved(const BMessage* monitor);
	/** A node monitor message `B_ENTRY_CREATED`: a context that was made is known by its name from now on, so that its rename can be told. */
	void			ContextEntryCreated(const BMessage* monitor);

private:
	void			_Show(BMessenger* window, BWindow* (SenUi::*make)(), uint32 activate);
	BWindow*		_MakeInfo();
	BWindow*		_MakeCheck();
	BWindow*		_MakeMetadata();
	/** SENricherr (the window for missing metadata) for a program that asked (kUiShowMetadata with a messenger): one of its own, shown only if there is something to say */
	void			_CheckMetadataFor(BMessage* request);
	BWindow*		_MakeExport();
	BWindow*		_MakeImport();
	void			_ShowSettings();
	BWindow*		_MakeAbout();
	BWindow*		_MakeGraph();

	void			_OpenObjects();
	void			_OpenGraph(const BMessage* message);
	void			_OpenClassification(const BMessage* message);
	void			_OpenClassified(const BMessage* message);
	void			_OpenPlugins(const BMessage* message);
	void			_ShowPluginAbout(const BMessage* message);
	void			_SetContext(const BMessage* message);
	void			_MakeCurrent(const char* name);
	void			_AskToQuit();
	void			_SendReport(int32 which);
	void			_Quit();
	void			_Restart();
	/** restarts Akita with its own command (`akita restart`), which quits it and starts it again */
	void			_RestartAkita();
	void			_OpenContexts();
	void			_NewContext();
	void			_OpenOntologies();
	void			_OpenOntology(const BMessage* message);
	void			_OpenType(const BMessage* message);
	void			_Report(const char* what, status_t result);

	SenConfigHandler*	fConfig;
	RelationHandler*	fRelations;
	BMessenger			fInfo;
	BMessenger			fCheck;
	BMessenger			fMetadata;
	std::vector<BMessenger>	fMetadataChecks;	///< those of programs that asked
	BMessenger			fExport;
	BMessenger			fImport;
	BMessenger			fAbout;
	BMessenger			fTypeApps;
	BMessenger			fGraph;
	node_ref			fCurrentContext;
	/** the contexts by the node of their folder: a rename tells the new name only, the old one is found here */
	std::map<ino_t, std::string>	fContextNames;
	void			_ScanContextNames();
	/** @brief When the server was asked to stop but is no service of the launch daemon, it quits by itself after a moment. */
	BMessageRunner*		fQuitFallback;
};

}	// namespace ui
}	// namespace sen
