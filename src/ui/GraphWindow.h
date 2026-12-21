/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Entry.h>
#include <Message.h>
#include <Window.h>

#include "Worker.h"

#include <map>
#include <vector>
#include <string>

#include <sen/SenGraph.h>

class BBitmap;
class BButton;
class BCheckBox;
class BFilePanel;
class BMenuItem;
class BMessageRunner;
class BQuery;
class BStringView;
namespace sen {
namespace graph {
class TimeFrameSlider;
}
}
class SenConfigHandler;

namespace sen {
class EntityCard;

namespace ui {

class GraphView;

/** to the window: centre the graph on a file (refs) */
static const uint32 kGraphFocus = 'GWfo';

/**
 * The window of the Graph item of the Deskbar menu (also the Knot with the SEN key): the objects of SEN as the nodes of a graph and their relations as its
 * edges, laid out by SenGraph.h. The objects are read by a worker (Worker.h, see graph::Collect()). A click selects an object (its relations are
 * emphasised), a double click opens it as Tracker does; the mouse wheel zooms, dragging moves, F fits the graph into the window. The graph can be
 * saved as SVG.
 */
class GraphWindow : public BWindow {
public:
					GraphWindow(SenConfigHandler* config);
	virtual			~GraphWindow();

	virtual void	DispatchMessage(BMessage* message, BHandler* handler);
	virtual void	MessageReceived(BMessage* message);
	virtual bool	QuitRequested();
	virtual void	WindowActivated(bool active);

private:
	/** @param live a refresh because the files changed: the zoom, the place and the selection stay, and nothing is said while it is read */
	void			_Start(bool collect, bool live = false);
	/** watch the files of the graph (their attributes and names) and the objects of SEN (a live query), so that the graph follows what changes on the disk */
	void			_Watch();
	void			_StopWatching();
	/** something that is in the graph, or is an object of SEN, changed: read the objects again after a moment of quiet (what is written in a burst is read once) */
	void			_Changed(const BMessage* message);
	void			_ScheduleLive(bigtime_t delay);
	void			_Done(BMessage* message);
	void			_Open(const BMessage* message);
	void			_ApplyFocus();
	void			_OpenRelations(const BMessage* message);
	void			_Save(const BMessage* message);
	/** the cards of what is under the mouse in the graph: on or off */
	void			_UpdatePreview();
	sen::EntityCard*	_LoadCard(const std::string& id) const;
	BBitmap*			_LoadPicture(const std::string& id) const;
	/** "Sync with Akita": the graph observes what is open and selected there (sen::cmd::kSelectionNotice) and shows there what is clicked here */
	bool			_Syncing() const;
	void			_Sync(bool on);
	void			_Align();
	void			_ShowInAkita(const char* id);

	GraphView*		fView;
	// the menu "Show": what the graph shows besides the objects and their relations (the items are marked while they are on)
	BMenuItem*		fMeta;
	BMenuItem*		fUnconnected;
	BMenuItem*		fShowPrivate;
	sen::graph::TimeFrameSlider*	fFrame;
	BCheckBox*		fSync;
	BCheckBox*		fPreview;
	BCheckBox*		fDark;
	BButton*		fSaveSelection;
	SenConfigHandler*	fConfig;
	bool			fSelectionOnly;	///< what the file panel is for: the selection, not the view
	BButton*		fRefresh;
	BStringView*	fStatus;
	BFilePanel*		fSavePanel;

	Worker*							fWorker;
	bool							fWorking;
	sen::graph::Graph				fAll;		///< every object and relation that was read
	std::map<std::string, entry_ref>	fRefs;
	std::map<std::string, time_t>	fModified;	///< when each object was changed (for the time frame)
	bool							fTruncated;
	int32							fObjects;
	bool							fLiveRun;	///< the work that is running (or was started last) is a live refresh
	bool							fCollecting;	///< ... and it reads the files again (not only a new layout)
	bool							fLiveAgain;	///< something changed while the objects were read: read them again
	BMessageRunner*					fLiveRunner;
	std::vector<BQuery*>			fQueries;	///< live queries for the objects of SEN, one for each volume that has them
	bool							fHasFocus;	///< a file to centre the graph on, as soon as the graph is there
	entry_ref						fFocusRef;
	BMessage						fNotice;		///< what Akita said last, until it is followed
	BMessageRunner*					fShowRunner;	///< a clicked node is shown in Akita after the time of a double click
	std::string						fShowing;		///< the id of the file that Akita was asked to show ...
	bigtime_t						fShowingSince;	///< ... and when
};

}	// namespace ui
}	// namespace sen
