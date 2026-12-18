/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Entry.h>
#include <View.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "FlowMusic.h"
#include "FlowPictures.h"
#include "FlowSound.h"
#include "FlowScene.h"

class BBitmap;
class BMessageRunner;

namespace sen {
namespace flow {

/** to the view: the next frame */
static const uint32 kFlowTick = 'FLtk';

/** to the window: the full screen on or off */
static const uint32 kFlowFullScreen = 'FLfs';

/** What the command line asks for. */
struct FlowOptions {
	uint32_t	seed = 0;			///< 0: a different journey every time
	bool		stats = false;		///< print the time of the frames
	std::string	dump;				///< write a picture of the frame into files that begin with this (a test)
	int			dumpCount = 0;
	float		dumpEvery = 5;		///< seconds of the journey between two pictures
	int			theme = 0;
	bool		sound = true;		///< --no-sound switches the music off
};

/**
 * The picture of Flow: a frame is drawn into a bitmap of its own (FlowRaster.h for the nodes and the lines, the labels with the fonts of the system) and shown with
 * one unscaled DrawBitmap(). A timer asks for the next frame about 30 times a second; the clock, not the number of frames, says how far the flight has gone.
 * Keys: Space pauses, T changes the theme, F (or Esc) the full screen, Enter opens the node in focus.
 */
class FlowView : public BView {
public:
					FlowView(const FlowOptions& options);
	virtual			~FlowView();

	/** the graph to fly through: the view takes the snapshot and the files of its nodes */
	void			SetGraph(const graph::Graph& graph, const std::map<std::string, entry_ref>& files);
	void			SetMessage(const char* text);

	virtual void	AttachedToWindow();
	virtual void	DetachedFromWindow();
	virtual void	FrameResized(float width, float height);
	virtual void	Draw(BRect updateRect);
	virtual void	KeyDown(const char* bytes, int32 numBytes);
	virtual void	MessageReceived(BMessage* message);

private:
	void			_NewBitmap();
	void			_Frame();
	void			_Labels(const std::vector<Projected>& nodes, float seconds);
	void			_OpenFocused();
	void			_Hint(const std::string& text, float seconds);
	void			_Dump();
	std::string		_TypeName(const std::string& type);

	FlowOptions		fOptions;
	Snapshot		fSnapshot;
	std::unique_ptr<Scene>	fScene;
	std::map<std::string, entry_ref>	fFiles;
	PictureCache	fPictures;
	Composer		fComposer;
	FlowSound		fSound;
	bool			fStatusShown;
	std::map<int, float>	fLabelAlpha;	///< how visible the label of a node is: it fades in and out, it never jumps
	double			fClock;			///< seconds since the start, goes on while the flight is paused
	std::string		fHint;			///< a line at the bottom for a moment (what a key did)
	bigtime_t		fHintUntil;
	int				fNotes;			///< the notes of the interval of the statistics
	BBitmap*		fBitmap;
	std::vector<uint8_t>	fBackdrop;		///< the backdrop of the theme at the size of the bitmap, made once
	int				fBackdropTheme;
	BView*			fOffscreen;
	BMessageRunner*	fRunner;
	std::string		fMessage;
	std::map<std::string, std::string>	fTypeNames;
	bigtime_t		fLast;
	int				fFocused;		///< the node that is most in focus, -1 none
	int				fDumped;
	float			fNextDump;
	// the time of the frames
	bigtime_t		fStatsSince;
	int				fStatsFrames;
	bigtime_t		fStatsWork;
	bigtime_t		fStatsWorst;
	bigtime_t		fStatsParts[3];	///< backdrop, nodes and lines, labels
};

}	// namespace flow
}	// namespace sen
