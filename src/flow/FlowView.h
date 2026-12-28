/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <OS.h>

#include <Entry.h>
#include <Font.h>
#include <View.h>

#include <map>
#include <memory>
#include <string>
#include <set>
#include <vector>

#include "FlowMusic.h"
#include "FlowPictures.h"
#include "FlowAudio.h"
#include "FlowCredits.h"
#include "FlowWave.h"
#include "FlowSound.h"
#include "FlowScene.h"

class BBitmap;
class BMediaFile;
class BMediaTrack;
class BMessageRunner;

namespace sen {
namespace flow {

/** to the view: the next frame */
static const uint32 kFlowTick = 'FLtk';

/** to the window: the full screen on or off */
static const uint32 kFlowFullScreen = 'FLfs';

/** to the window: leave the full screen (Esc does nothing in a window) */
static const uint32 kFlowLeaveFullScreen = 'FLlf';

/** to the window: the mouse moved (in the full screen the pointer is shown again for a while) */
static const uint32 kFlowMouseMoved = 'FLmm';

/** What the command line asks for. */
struct FlowOptions {
	uint32_t	seed = 0;			///< 0: a different journey every time
	bool		stats = false;		///< print the time of the frames
	bool		info = false;		///< --info: start with the technical information shown (key I)
	bool		keys = false;		///< --keys: start with the list of the keys shown (key H)
	bool		cycle = false;		///< --cycle: start with a new theme for every new Context (key A)
	std::string	render;				///< --render <file> <seconds> [<width>x<height> [<fps>]]: no window to look at, a video file (a prototype)
	int			renderSeconds = 0;
	std::vector<std::string>	contexts;	///< --context <name> (again for each): only what is associated with these contexts, empty = everything
	bool		renderTour = false;		///< --render <file> all: not a length, but until every Context was visited and its nodes shown (a tour, see Walker)
	int			renderWidth = 0, renderHeight = 0;
	int			renderFps = 30;
	time_t		since = 0;			///< --since <seconds since 1970>: only what changed from then on (and what it is related to) is flown through, 0 = everything (a review)
	int			turnSeconds = 0;	///< --turns <seconds>: in a movie, the flight turns this often (as with the key R); 0 = it does not
	bool		background = false;	///< --background: the movie is made in a window that is put away (the movie program that the dialog Render movie starts)
	bool		renderSound = true;	///< the music is made offline and goes into a WAV file beside the movie (--no-sound: the picture only)
	std::string	credits;			///< --credits <file> <seconds>: a credits file (Markdown) that is shown after the flight of a movie, over the flight as it goes on in the dark
	int			creditsSeconds = 0;	///< how long the credits are shown, 0 = as long as it takes to read them
	bool		creditsRolling = true;	///< they roll from the bottom to the top (--still-credits: still pages, one after the other)
	unsigned	levels = 0;			///< --access public,restricted,private: the access levels of what is shown (bits); 0: not said, then a flight shows public and restricted, a movie only public
	std::string	dump;				///< write a picture of the frame into files that begin with this (a test)
	int			dumpCount = 0;
	float		dumpEvery = 5;		///< seconds of the journey between two pictures
	int			theme = 0;
	bool		sound = true;		///< --no-sound switches the music off
};

/**
 * The picture of Flow: a frame is drawn into a bitmap of its own (FlowRaster.h for the nodes and the lines, the labels with the fonts of the system) and shown with
 * one unscaled DrawBitmap(). A timer asks for the next frame about 30 times a second; the clock, not the number of frames, says how far the flight has gone.
 * Keys: Space pauses, T changes the theme, A changes it with every new Context, M the sound, I the technical information, F the full screen (Esc leaves it), S a picture on the Desktop, Enter opens the node in
 * focus, H shows the keys.
 */
class FlowView : public BView {
public:
					FlowView(const FlowOptions& options);
	virtual			~FlowView();

	/** how far a movie is that the dialog has asked for (0 .. 1; less than 0: none): drawn as a blue bar over the flight, a click on it stops the movie */
	void			SetFilmProgress(float fraction, const char* text);
	/** the picture goes dark and the music down over @p seconds (the program is quitting) */
	void			FadeOut(float seconds);
	/** the window covers the screen: a click on a node opens nothing, Shoji would be hidden behind it */
	void			SetFullScreen(bool on) { fFullScreen = on; }
	/** the sound is stopped at once (the program is quitting) */
	void			Silence() { fSound.SetMuted(true); }
	/** the window of the flight is put away, the program stays (the dialog Render movie is open): nothing is drawn and nothing sounds until Wake() */
	void			Rest();
	void			Wake();

	/** the theme that plays now, and the seed of the journey (what a movie is offered as its beginning) */
	int				ThemeIndex() const { return fScene ? fScene->ThemeIndex() : fOptions.theme; }
	bool			Cycles() const { return fCycle; }	///< a new theme with every new Context (key A)
	uint32_t		Seed() const { return fSeedUsed; }

	/** the graph to fly through: the view takes the snapshot and the files of its nodes */
	void			SetGraph(const graph::Graph& graph, const std::map<std::string, entry_ref>& files);
	void			SetMessage(const char* text);

	virtual void	AttachedToWindow();
	virtual void	DetachedFromWindow();
	virtual void	FrameResized(float width, float height);
	virtual void	Draw(BRect updateRect);
	virtual void	KeyDown(const char* bytes, int32 numBytes);
	virtual void	MouseMoved(BPoint where, uint32 transit, const BMessage* dragMessage);
	virtual void	MouseDown(BPoint where);
	virtual void	MessageReceived(BMessage* message);

private:
	/** a piece of text of the frame, in pixels of the view; they are drawn over the picture with the fonts of the system */
	struct TextOp {
		enum Font { kName, kKind, kHint, kBar, kBarSelected, kInfo, kFontCount };
		std::string	text;
		float		x, y;		///< the left end and the baseline
		int			font;
		Rgb			color;
		uint8_t		alpha;
	};

	void			_NewBitmap();
	void			_Frame();
	void			_PlanText(const std::vector<Projected>& nodes, float seconds);
	void			_DrawText(BView* target);
	void			_MarkTiles(float left, float top, float right, float bottom);
	void			_ShowThemes(float seconds);
	void			_NextTheme();
	/** a theme that is chosen with a number key: it is kept for the next start */
	void			_ChooseTheme(int theme);
	void			_SwitchTheme(int theme);
	void			_DrawHelp(BView* target);
	void			_DrawProgressBar(BView* target, BRect area, float fraction, const char* text);
	BRect			_FilmBar() const;
	void			_OpenFocused();
	void			_OpenItem(int item);
	/** the node under a point of the view (the item, -1 for none): the nearest one that the point is on, in the nodes of the last frame */
	int				_NodeAt(BPoint where) const;
	void			_Hint(const std::string& text, float seconds);
	void			_Dump();
	bool			_SavePicture(const char* path);
	void			_Screenshot();
	void			_RenderTick();
	bool			_StartMovie();
	/** reads the credits file and lays its lines out for a picture of this size; false (and the reason) if there is nothing to show */
	bool			_PlanCredits(int width, int height, std::string* problem);
	/** the picture of the movie goes dark and the credits are drawn over it, @p frame counts from their beginning */
	void			_DrawCredits(int frame);
	/** the frames of the movie: the flight, then the credits */
	int				_TotalFrames() const;
	void			_FinishMovie();
	void			_FilmFailed(const std::string& text);
public:
	/** a movie that cannot be made (nothing to fly through): it is told to the dialog, and the program ends */
	void			FilmFailed(const std::string& text);
private:
	/** tells the Flow that asked for the movie how far it is (state: running, done or failed) */
	void			_FilmReport(const char* state, const char* text = NULL);
	void			_UpdateInfo(bigtime_t now, int nodes, int lines, int width, int height);
	std::string		_TypeName(const std::string& type);

	FlowOptions		fOptions;
	Snapshot		fSnapshot;
	std::unique_ptr<Scene>	fScene;
	std::map<std::string, entry_ref>	fFiles;
	PictureCache	fPictures;
	Composer		fComposer;
	FlowSound		fSound;
	std::unique_ptr<OfflineSynth>	fAudio;		///< the music of a video (--render)
	std::unique_ptr<WaveWriter>	fWave;		///< the music of the movie, a file beside it
	long long		fAudioFrames;		///< sample frames written so far
	bool			fStatusShown;
	std::map<uint32_t, float>	fLabelAlpha;	///< how visible the label of a node (by Projected::serial) is: it fades in and out, it never jumps
	double			fClock;			///< seconds since the start, goes on while the flight is paused
	std::string		fHint;			///< a line at the bottom for a moment (what a key did)
	bigtime_t		fHintUntil;
	int				fNotes;			///< the notes of the interval of the statistics
	BBitmap*		fBitmap;			///< the picture: the size of the view
	bool			fBitmapDirty;		///< the size of the view changed: a new bitmap with the next frame
	bigtime_t		fBitmapMade;
	bool			fInfo;				///< the technical information is shown (key I)
	// the video (--render): a media file with one track, the frames are made one after the other with a fixed step, as fast as the machine can
	BMediaFile*		fMovie;
	BMediaTrack*	fTrack;
	BBitmap*		fRenderBitmap;		///< the frame with its text, the one that is written
	BView*			fRenderPaint;
	int				fRenderFrame;
	static const int kNoEnd = 0x1fffffff;
	int				fTourFrames = kNoEnd;	///< a tour: the frames of the flight, known when it comes to its end
	/** the frames of the flight (without the credits); a tour that goes on has kNoEnd */
	int				_FlightFrames() const;
	int				fTourEstimate = 0;	///< a tour: the frames of the flight as counted ahead (with the seconds after it), 0 if not counted
	/** flies a tour to its end without drawing, as the movie will fly it, and says how many frames that is; 0 if it does not end */
	int				_CountTourFrames() const;
	/** the frames of the whole movie as far as they are known, 0 if they are not */
	int				_ExpectedFrames() const;
	/** how far the movie is, 0 .. 1: by its frames (of a tour that could not be counted ahead: by what it has shown) */
	float			_Progress() const;
	/** a line of the credits as it is drawn: where it is in the roll (from its top), and in which font and colour */
	struct CreditRow {
		std::string	text;
		float		x, y;
		int			font;
		Rgb			color;
		bool		mayStart;	///< a still page may begin with it
		int			section;	///< the row of the heading it is under, -1: none
	};
	/** a still page of the credits: its rows, where they are drawn (added to their place in the roll), and how long it stays */
	struct CreditPage {
		size_t		first, last;	///< (the last one is not part of it)
		float		offset;
		float		headingY;		///< where the heading of a section that goes on is said again, 0: nowhere
		float		plugTop;		///< where "Made with SEN" is on this page, 0: not on it
		int			frames;
	};
	std::vector<CreditPage>	fCreditPages;
	/** the credits as Markdown: read from the file that was chosen, else made by the SEN server (from an export, or from what the movie shows) */
	bool			_CreditsMarkdown(std::string* markdown, std::string* problem);
	std::set<std::string>	fShownPictures;		///< the objects whose picture was in the flight so far
	/** the end of the credits: the knot of SEN, "Made with SEN", the claim and the address */
	void			_PreparePlug(float base);
	void			_DrawPlug(BView* paint, float top, uint8 alpha);
	std::unique_ptr<BBitmap>	fKnot, fKnotFaded;
	BFont			fPlugFont, fPlugSmallFont;
	float			fPlugHeight = 0, fPlugGap = 0;
	float			fRollTop = 0;			///< where "Made with SEN" is in the roll, from its top
	float			fRollTravel = 0;		///< how far the roll goes until that stands in the middle
	float			fRollEase = 0;			///< over how much of the end of that it slows down
	float			fRollFrames = 0;	///< how long the roll moves
	std::unique_ptr<BBitmap>	fRollLayer;	///< the text of one frame of the roll on black, a row higher than the picture
	BView*			fRollPaint = NULL;
	std::vector<CreditRow>	fCreditRows;
	BFont			fCreditFonts[4];
	float			fCreditsHeight = 0;
	int				fCreditsFrames = 0;		///< 0: a movie without credits
	int				fRenderTries;
	bool			fRenderStarted;
	std::string		fFilmError;		///< why the movie failed, for the report
	uint32_t		fSeedUsed = 0;
	bigtime_t		fLastReport = 0;
	bool			fFullScreen = false;
	bigtime_t		fFadeFrom = 0;		///< the picture fades out from this time ...
	float			fFadeSeconds = 0;	///< ... for this long (0: not)
	bool			fMutedBeforeRest = false;
	float			fFilmFraction = -1;	///< the movie that is being made: how far it is, less than 0 none
	std::string		fFilmText;
	float			fFixedStep;			///< seconds that a frame advances the flight, 0 = by the clock
	bool			fHelp;				///< the list of the keys is shown (key H)
	bool			fCycle;				///< the theme changes with every new Context (key A)
	int				fCycleContext;		///< the Context of the flight (an item of the snapshot) that the theme was last changed for
	bigtime_t		fInfoSince;
	int				fInfoFrames;
	bigtime_t		fInfoWork, fInfoDraw, fInfoParts[3];
	std::string		fInfoLines[3];
	std::vector<uint8_t>	fBackdrop;		///< the backdrop of the theme at the size of the bitmap, made once
	int				fBackdropTheme;
	Theme			fLook;				///< the colours now: between two themes for a moment after T
	Theme			fLookFrom;
	float			fBlend;				///< 0 .. 1, how far the look has gone from fLookFrom to the theme
	std::vector<TextOp>	fText;
	// What changes from frame to frame is a small part of a large window: the picture is made in tiles of kTileSize pixels, and only the tiles that held something in the frame before
	// or hold something now are restored from the backdrop and drawn again, and only these are shown again by the server (the time of the server is about the area it draws).
	static const int kTileSize = 32;
	int				fTileColumns, fTileRows;
	std::vector<uint8_t>	fTilesNow, fTilesBefore;
	std::vector<BRect>	fTextRects, fTextRectsBefore;		///< where the text of the frame is, in pixels of the view
	std::vector<BRect>	fInvalid;			///< what the next Draw has to show again, in pixels of the view
	bool				fAllDirty;			///< everything is new (a new bitmap, another colour of the backdrop)
	BFont			fFonts[TextOp::kFontCount];
	font_height		fNameHeight;
	bigtime_t		fBarFrom, fBarUntil;	///< the line of the themes is shown
	BMessageRunner*	fRunner;
	std::string		fMessage;
	std::map<std::string, std::string>	fTypeNames;
	bigtime_t		fLast;
	int				fFocused;		///< the node that is most in focus, -1 none
	std::vector<Projected>	fNodes;		///< the nodes of the last frame (pixels of the picture): what the mouse can point at
	BPoint			fMouse;
	bool			fMouseIn;
	int				fHovered;		///< the node under the mouse, -1 none; it glows
	float			fHoverGlow;		///< 0 .. 1, the glow of the node under the mouse comes up in a moment
	int				fSelected;		///< the node that was clicked, -1 none; Enter or a double click opens it
	bool			fHandCursor;
	int				fDumped;
	float			fNextDump;
	// the time of the frames
	bigtime_t		fStatsSince;
	int				fStatsFrames;
	bigtime_t		fStatsWork;
	bigtime_t		fStatsWorst;
	bigtime_t		fStatsDraw;		///< the time to draw the frame (the view's Draw, with the picture stretched and the text)
	float			fFrameTime;		///< the step of the motion in seconds: the time of the frames, smoothed
	bigtime_t		fStatsParts[3];	///< backdrop, nodes and lines, labels
};

}	// namespace flow
}	// namespace sen
