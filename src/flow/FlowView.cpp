/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowView.h"

#include "FlowFilm.h"
#include "FlowSettings.h"
#include "FlowRaster.h"
#include "FlowScope.h"
#include "FlowWave.h"

#include <sen/SenContexts.h>

#include <Application.h>
#include <Bitmap.h>
#include <Cursor.h>
#include <BitmapStream.h>
#include <File.h>
#include <FindDirectory.h>
#include <IconUtils.h>
#include <Resources.h>
#include <Roster.h>
#include <Path.h>
#include <Font.h>
#include <String.h>
#include <Message.h>
#include <MessageQueue.h>
#include <MessageRunner.h>
#include <Notification.h>
#include <MimeType.h>
#include <Node.h>
#include <MediaDefs.h>
#include <MediaFile.h>
#include <MediaFormats.h>
#include <MediaTrack.h>
#include <Messenger.h>
#include <TranslatorRoster.h>
#include <TranslatorFormats.h>
#include <Window.h>

#include <sen/SenAccess.h>
#include <sen/SenMessages.h>

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>

#include <algorithm>
#include <cmath>
#include <set>

#include <sen/Sen.h>
#include <sen/SenMimeTypes.h>

namespace sen {
namespace flow {

static const bigtime_t kFrameTime = 33333;

FlowView::FlowView(const FlowOptions& options)
	:
	BView("flow", B_WILL_DRAW | B_FRAME_EVENTS | B_FULL_UPDATE_ON_RESIZE | B_NAVIGABLE),
	fOptions(options),
	fBitmap(NULL),
	fTileColumns(0),
	fTileRows(0),
	fAllDirty(true),
	fBitmapDirty(true),
	fBitmapMade(0),
	fInfo(options.info),
	fMovie(NULL),
	fTrack(NULL),
	fAudioFrames(0),
	fRenderBitmap(NULL),
	fRenderPaint(NULL),
	fRenderFrame(0),
	fRenderTries(0),
	fRenderStarted(false),
	fFixedStep(options.render.empty() || options.renderFps <= 0 ? 0.0f : 1.0f / options.renderFps),
	fHelp(options.keys),
	fCycle(options.cycle),
	fCycleContext(-1),
	fInfoSince(0),
	fInfoFrames(0),
	fInfoWork(0),
	fInfoDraw(0),
	fBlend(1.0f),
	fBarFrom(0),
	fBarUntil(0),
	fStatusShown(false),
	fClock(0),
	fHintUntil(0),
	fNotes(0),
	fBackdropTheme(-1),
	fRunner(NULL),
	fLast(0),
	fFocused(-1),
	fMouseIn(false),
	fHovered(-1),
	fHoverGlow(0),
	fSelected(-1),
	fHandCursor(false),
	fDumped(0),
	fNextDump(options.dumpEvery),
	fStatsSince(0),
	fStatsFrames(0),
	fStatsWork(0),
	fStatsWorst(0),
	fStatsDraw(0),
	fFrameTime(0)
{
	fStatsParts[0] = fStatsParts[1] = fStatsParts[2] = 0;
	SetViewColor(B_TRANSPARENT_COLOR);
	SetExplicitMinSize(BSize(320, 200));
	SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));	// (the window can be made larger and smaller, as the graph can)
	SetExplicitPreferredSize(BSize(960, 560));
	fLook = fLookFrom = ThemeAt(options.theme);
	fInfoParts[0] = fInfoParts[1] = fInfoParts[2] = 0;
	fMessage = "Loading objects" B_UTF8_ELLIPSIS;
	// the fonts of the text over the picture
	for (int i = 0; i < TextOp::kFontCount; i++)
		fFonts[i] = *be_plain_font;
	fFonts[TextOp::kInfo] = *be_fixed_font;
	fFonts[TextOp::kInfo].SetSize(be_plain_font->Size() * 0.95f);
	fFonts[TextOp::kName].SetSize(be_plain_font->Size() * 1.15f);
	fFonts[TextOp::kName].SetFace(B_BOLD_FACE);
	fFonts[TextOp::kKind].SetSize(be_plain_font->Size() * 0.95f);
	fFonts[TextOp::kHint].SetSize(be_plain_font->Size() * 1.1f);
	fFonts[TextOp::kBar].SetSize(be_plain_font->Size() * 1.1f);
	fFonts[TextOp::kBarSelected].SetSize(be_plain_font->Size() * 1.1f);
	fFonts[TextOp::kBarSelected].SetFace(B_BOLD_FACE);
	fFonts[TextOp::kName].GetHeight(&fNameHeight);
}


FlowView::~FlowView()
{
	delete fRunner;
	_FinishMovie();
	delete fBitmap;
}


/** the ids of the Context objects of these contexts (a context that nothing was ever associated with has none) */
static std::set<std::string>
ContextIds(const std::vector<std::string>& names)
{
	std::set<std::string> ids;
	BPath settings;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &settings) != B_OK || settings.Append("sen") != B_OK || settings.Append(sen::config::kContextsDir) != B_OK)
		return ids;
	for (const std::string& name : names) {
		const BPath path(settings.Path(), name.c_str());
		BNode node(path.Path());
		BString id;
		if (node.InitCheck() == B_OK && node.ReadAttrString(sen::attr::kId, &id) == B_OK && !id.IsEmpty())
			ids.insert(id.String());
	}
	return ids;
}


void
FlowView::SetGraph(const graph::Graph& graph, const std::map<std::string, entry_ref>& files)
{
	// (the flight on the screen has the private things too while the current context is private; a movie is passed on: public only unless asked)
	const unsigned flight = sen::contexts::ShowsPrivate() ? access::kAllLevels : kFlightLevels;
	const unsigned levels = fOptions.levels != 0 ? fOptions.levels : fOptions.render.empty() ? flight : 1u << access::kPublic;
	if (fOptions.contexts.empty())
		fSnapshot = Snapshot(graph, levels);
	else
		fSnapshot = Snapshot(ScopeToContexts(graph, ContextIds(fOptions.contexts)), levels);
	if (fOptions.stats)
		fprintf(stderr, "flow: graph with %d nodes (%d in the snapshot), %d files\n", static_cast<int>(graph.Nodes().size()), fSnapshot.Count(), static_cast<int>(files.size()));
	if (fOptions.stats) {
		// (what the flight is made of: the number of items in each layer, and the types that make a Node of the graph)
		int layers[6] = {0, 0, 0, 0, 0, 0};
		std::map<std::string, int> types;
		for (int i = 0; i < fSnapshot.Count(); i++) {
			layers[static_cast<int>(fSnapshot.At(i).layer)]++;
			types[fSnapshot.At(i).type]++;
		}
		fprintf(stderr, "flow: layers: Context %d, Topic %d, Concept %d, Label %d, Tag %d, Node %d\n", layers[0], layers[1], layers[2], layers[3], layers[4], layers[5]);
		for (const auto& type : types) {
			if (type.second >= 3)
				fprintf(stderr, "flow:   %5d  %s\n", type.second, type.first.c_str());
		}
	}
	fFiles = files;
	fPictures.SetFiles(files);
	uint32_t seed = fOptions.seed;
	if (seed == 0)
		seed = static_cast<uint32_t>(system_time() & 0x7fffffff) | 1;
	fSeedUsed = seed;
	SceneParams params;
	params.tour = fOptions.renderTour && !fOptions.render.empty();
	params.turnEvery = fOptions.render.empty() ? 0.0f : static_cast<float>(std::max(0, fOptions.turnSeconds));
	fScene.reset(new Scene(&fSnapshot, seed, params));
	fScene->SetTheme(fOptions.theme);
	fComposer.SetTheme(fOptions.theme);
	fLabelAlpha.clear();
	fMessage = fSnapshot.Count() == 0 ? "There are no related objects to fly through yet." : "";
	fLook = fLookFrom = ThemeAt(fOptions.theme);
	fBlend = 1.0f;
	_ShowThemes(7.0f);		// (the themes that there are, the one that plays in white: they can be changed with T)
	fLast = 0;
	Invalidate();
	// (without this the movie would wait for objects that never come)
	if (fSnapshot.Count() == 0 && !fOptions.render.empty())
		FilmFailed(fOptions.contexts.empty() ? "Nothing to render: no related objects match the selected access levels."
			: "Nothing to render: no objects in the selected contexts match the selected access levels.");
}


void
FlowView::SetMessage(const char* text)
{
	fMessage = text;
	Invalidate();
}


void
FlowView::AttachedToWindow()
{
	BView::AttachedToWindow();
	MakeFocus(true);
	fBitmapDirty = true;
	// (the synthesiser starts while the graph is read)
	if (fOptions.sound) {
		fSound.Start(fOptions.theme);
		if (fOptions.render.empty() && !fOptions.background && !GetFlowBool("sound", true))
			fSound.SetMuted(true);		// (it was switched off with M the last time)
	}
	fRunner = new BMessageRunner(BMessenger(this), new BMessage(kFlowTick), kFrameTime);
}


void
FlowView::DetachedFromWindow()
{
	delete fRunner;
	fRunner = NULL;
	BView::DetachedFromWindow();
}


void
FlowView::FrameResized(float width, float height)
{
	BView::FrameResized(width, height);
	fBitmapDirty = true;	// (made with the next frame; until then the picture that there is is stretched, which is what makes dragging the edge of the window smooth)
}


void
FlowView::_NewBitmap()
{
	const BRect bounds = Bounds();
	if (bounds.Width() < 16 || bounds.Height() < 16)
		return;
	fBitmapDirty = false;
	fBitmapMade = system_time();
	// The picture is exactly the size of the view: it is drawn as it is and only where it changed (a stretched bitmap is drawn whole and without a filter, see
	// sento/docs/haiku-issues.md: app_server crashed in its bilinear scaler with parts of one).
	const int width = std::max(16, bounds.IntegerWidth() + 1);
	const int height = std::max(16, bounds.IntegerHeight() + 1);
	if (fBitmap != NULL && fBitmap->Bounds().IntegerWidth() == width - 1 && fBitmap->Bounds().IntegerHeight() == height - 1)
		return;
	// (no view in it: the text is drawn by the view over the stretched picture, in the resolution of the screen)
	BBitmap* made = new BBitmap(BRect(0, 0, width - 1, height - 1), B_RGB32);
	if (!made->IsValid()) {
		delete made;
		return;
	}
	delete fBitmap;
	fBitmap = made;
	fBackdropTheme = -1;
	fAllDirty = true;
	fTileColumns = (width + kTileSize - 1) / kTileSize;
	fTileRows = (height + kTileSize - 1) / kTileSize;
	fTilesNow.assign(static_cast<size_t>(fTileColumns) * fTileRows, 0);
	fTilesBefore.assign(fTilesNow.size(), 0);
}


/** the tiles that a rectangle of the picture touches are going to change */
void
FlowView::_MarkTiles(float left, float top, float right, float bottom)
{
	const int first = std::max(0, static_cast<int>(std::floor(left / kTileSize)));
	const int last = std::min(fTileColumns - 1, static_cast<int>(std::floor(right / kTileSize)));
	const int above = std::max(0, static_cast<int>(std::floor(top / kTileSize)));
	const int below = std::min(fTileRows - 1, static_cast<int>(std::floor(bottom / kTileSize)));
	for (int row = above; row <= below; row++) {
		for (int column = first; column <= last; column++)
			fTilesNow[static_cast<size_t>(row) * fTileColumns + column] = 1;
	}
}


std::string
FlowView::_TypeName(const std::string& type)
{
	const auto found = fTypeNames.find(type);
	if (found != fTypeNames.end())
		return found->second;
	char name[B_MIME_TYPE_LENGTH];
	std::string text;
	if (!type.empty() && BMimeType(type.c_str()).GetShortDescription(name) == B_OK)
		text = name;
	fTypeNames[type] = text;
	return text;
}


void
FlowView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kFlowTick:
		{
			if (!fOptions.render.empty()) {
				_RenderTick();
				break;
			}
			// (one frame at a time: when one took long, the ticks that piled up are dropped)
			if (BMessageQueue* queue = Window()->MessageQueue()) {
				BMessage* more;
				while (queue->Lock() && (more = queue->FindMessage(kFlowTick, 0)) != NULL) {
					queue->RemoveMessage(more);
					queue->Unlock();
					delete more;
				}
				queue->Unlock();
			}
			_Frame();
			const bigtime_t drawStart = system_time();
			if (fFadeSeconds > 0)
				fAllDirty = true;		// (a fade darkens the whole picture, every frame)
			if (fAllDirty || fBitmap == NULL || fBitmap->Bounds().IntegerWidth() != Bounds().IntegerWidth()
				|| fBitmap->Bounds().IntegerHeight() != Bounds().IntegerHeight()) {
				Invalidate();
				fAllDirty = false;
			} else {
				for (const BRect& rect : fInvalid)
					Invalidate(rect);
			}
			if (Window() != NULL)
				Window()->UpdateIfNeeded();
			const bigtime_t drawn = system_time() - drawStart;
			fStatsDraw += drawn;
			fInfoDraw += drawn;
			break;
		}
		default:
			BView::MessageReceived(message);
	}
}


void
FlowView::_Frame()
{
	if (fOptions.stats && fStatsFrames == 0)
		fprintf(stderr, "flow: frame, bitmap %p scene %p\n", (void*) fBitmap, (void*) fScene.get());
	if (!fScene)
		return;
	// the size of the picture follows the view, not more often than five times a second
	if (fBitmapDirty && (fBitmap == NULL || system_time() - fBitmapMade > 200000))
		_NewBitmap();
	if (fBitmap == NULL)
		return;
	const bigtime_t start = system_time();
	// The motion uses a smoothed step, not the time of each frame: frames come at uneven times (drawing, the machine), and a node that is near flies several
	// pixels in a frame, so every difference in the step shows as a jitter. The smoothed step follows the average, so the flight keeps its pace; a long stop is not caught up.
	const float raw = fFixedStep > 0 ? 0.0f : fLast == 0 ? 0.0f : std::min(0.25f, static_cast<float>(start - fLast) / 1000000.0f);
	fLast = start;
	if (raw > 0)
		fFrameTime = fFrameTime <= 0 ? raw : fFrameTime + (raw - fFrameTime) * 0.08f;
	const float seconds = fFixedStep > 0 ? fFixedStep : (raw > 0 ? fFrameTime : 0.0f);

	std::vector<FocusEvent> events;
	fScene->Step(seconds, &events);
	if (fCycle) {
		// the theme goes on to the next one when the flight enters a Context that is not the one it began with
		for (const FocusEvent& event : events) {
			if (event.layer != Layer::Context || event.item == fCycleContext)
				continue;
			if (fCycleContext >= 0)
				_NextTheme();
			fCycleContext = event.item;
		}
	}

	// the music: what passed the focal band, and the notes that are due
	if (fOptions.sound || fAudio) {
		std::vector<NoteEvent> notes;
		fClock += seconds;
		fComposer.Compose(events, fSnapshot, fClock, &notes);
		fNotes += static_cast<int>(notes.size());
		if (fAudio)
			fAudio->Play(notes);		// (the movie: they are played by the synthesiser of the movie, when the frame is written)
		else {
			fSound.Play(notes);
			fSound.Tick();
		}
		if (fOptions.sound && !fStatusShown && fSound.Ready()) {
			fStatusShown = true;
			if (fOptions.stats)
				fprintf(stderr, "flow: sound: %s\n", fSound.Status().c_str());
			if (!fSound.Working())
				_Hint("No sound: " + fSound.Status() + "   (H: help)", 9);
			else if (fSound.Muted())
				_Hint("Sound muted   (M: sound on, H: help)", 4);		// (switched off the last time: it would be silent without a word)
			else
				_Hint(fSound.Status() + "   (H: help)", 4);
		}
	}

	const float width = fBitmap->Bounds().Width() + 1, height = fBitmap->Bounds().Height() + 1;
	std::vector<Projected> nodes;
	std::vector<EdgeLine> lines;
	fScene->Project(width, height, &nodes, &lines);

	// The node that is most in focus (Enter opens it) is found before anything is lit by hand: then the node under the mouse comes up in a glow, and the one that was clicked stays lit.
	fFocused = -1;
	float best = 0.3f;
	for (const Projected& node : nodes) {
		if (node.focus > best && node.alpha > 0.5f) {
			best = node.focus;
			fFocused = node.item;
		}
	}
	fNodes = nodes;
	const int hovered = fMouseIn && fMessage.empty() && !(fFilmFraction >= 0 && _FilmBar().Contains(fMouse)) ? _NodeAt(fMouse) : -1;
	if (hovered != fHovered) {
		fHovered = hovered;
		fHoverGlow = 0;
	}
	if (fHovered >= 0)
		fHoverGlow = std::min(0.9f, fHoverGlow + (seconds > 0 ? seconds : 0.033f) * 5.0f);
	bool selectedThere = false;
	for (const Projected& node : nodes)
		selectedThere = selectedThere || (node.item == fSelected && node.alpha > 0.05f);
	if (!selectedThere)
		fSelected = -1;
	for (Projected& node : nodes) {
		if (node.item == fHovered)
			node.focus = std::max(node.focus, fHoverGlow);
		if (node.item == fSelected)
			node.focus = std::max(node.focus, 1.0f);
	}
	if ((fHovered >= 0) != fHandCursor) {
		fHandCursor = fHovered >= 0;
		BCursor cursor(fHandCursor ? B_CURSOR_ID_FOLLOW_LINK : B_CURSOR_ID_SYSTEM_DEFAULT);
		SetViewCursor(&cursor);
	}

	Canvas canvas;
	canvas.bits = static_cast<uint8_t*>(fBitmap->Bits());
	canvas.width = static_cast<int>(width);
	canvas.height = static_cast<int>(height);
	canvas.stride = fBitmap->BytesPerRow();

	// the colours: after T they change over a second and a half (the speed and the sway of the scene are eased by the scene itself)
	if (fBlend < 1.0f) {
		fBlend = std::min(1.0f, fBlend + seconds / 1.5f);
		const float eased = fBlend * fBlend * (3 - 2 * fBlend);
		fLook = BlendThemes(fLookFrom, ThemeAt(fScene->ThemeIndex()), eased);
	}
	const Theme& theme = fLook;

	// the backdrop does not change: it is made once for a theme and a size, then copied (while the colours change it is made again with every frame)
	const bigtime_t partStart = system_time();
	const size_t rowBytes = static_cast<size_t>(canvas.width) * 4;
	if (fBlend < 1.0f || fBackdropTheme != fScene->ThemeIndex() || fBackdrop.size() != rowBytes * canvas.height) {
		fAllDirty = true;		// (another backdrop: everything is drawn again)
		Canvas own;
		fBackdrop.resize(rowBytes * canvas.height);
		own.bits = fBackdrop.data();
		own.width = canvas.width;
		own.height = canvas.height;
		own.stride = static_cast<int>(rowBytes);
		DrawBackdrop(own, theme);
		fBackdropTheme = fBlend < 1.0f ? -1 : fScene->ThemeIndex();
	}
	// the tiles that change: what is drawn now (nodes with their glow, the lines) and what was drawn in the frame before, which has to go
	const bool everything = fAllDirty;
	std::fill(fTilesNow.begin(), fTilesNow.end(), 0);
	if (everything)
		std::fill(fTilesNow.begin(), fTilesNow.end(), 1);
	else {
		for (const Projected& node : nodes) {
			const float reach = NodeReach(node, fSnapshot.At(node.item).layer) + 1;
			_MarkTiles(node.x - reach, node.y - reach, node.x + reach, node.y + reach);
		}
		for (const EdgeLine& line : lines) {
			float ax = nodes[line.a].x, ay = nodes[line.a].y, bx = nodes[line.b].x, by = nodes[line.b].y;
			if (!ClipLine(canvas.width, canvas.height, &ax, &ay, &bx, &by))
				continue;
			// (every pixel that the line draws is within 2 pixels of a sample: a spacing of a half tile missed the corners that a line cuts)
			const int steps = std::max(1, static_cast<int>(std::ceil(std::hypot(bx - ax, by - ay) / 3.0f)));
			for (int i = 0; i <= steps; i++) {
				const float t = static_cast<float>(i) / steps;
				const float x = ax + (bx - ax) * t, y = ay + (by - ay) * t;
				_MarkTiles(x - 2, y - 2, x + 2, y + 2);
			}
		}
	}
	fInvalid.clear();
	const float toViewX = (Bounds().Width() + 1) / canvas.width, toViewY = (Bounds().Height() + 1) / canvas.height;
	for (int row = 0; row < fTileRows; row++) {
		int column = 0;
		while (column < fTileColumns) {
			const size_t at = static_cast<size_t>(row) * fTileColumns + column;
			if (!fTilesNow[at] && !fTilesBefore[at]) {
				column++;
				continue;
			}
			int end = column;
			while (end < fTileColumns && (fTilesNow[static_cast<size_t>(row) * fTileColumns + end] || fTilesBefore[static_cast<size_t>(row) * fTileColumns + end]))
				end++;
			// a run of tiles in a row: the backdrop is put back there
			const int x0 = column * kTileSize, x1 = std::min(end * kTileSize, canvas.width);
			const int y0 = row * kTileSize, y1 = std::min(y0 + kTileSize, canvas.height);
			for (int y = y0; y < y1; y++)
				memcpy(canvas.bits + static_cast<size_t>(y) * canvas.stride + static_cast<size_t>(x0) * 4, fBackdrop.data() + y * rowBytes + static_cast<size_t>(x0) * 4, static_cast<size_t>(x1 - x0) * 4);
			fInvalid.push_back(BRect(std::floor(x0 * toViewX), std::floor(y0 * toViewY), std::ceil(x1 * toViewX) - 1, std::ceil(y1 * toViewY) - 1));
			column = end;
		}
	}
	const bigtime_t partNodes = system_time();
	for (const EdgeLine& line : lines) {
		const Projected &a = nodes[line.a], &b = nodes[line.b];
		const bool lit = std::max(a.focus, b.focus) > 0.2f;
		DrawLine(canvas, a.x, a.y, b.x, b.y, lit ? theme.accent : theme.accentSoft, line.strength * 0.8f);
	}
	for (const Projected& node : nodes) {
		const Item& item = fSnapshot.At(node.item);
		Picture picture;
		bool has = false;
		if (node.radius >= 5 && node.alpha > 0.05f) {
			fPictures.Want(node.item, item.id);
			has = fPictures.Get(node.item, &picture);
		}
		// (the credits of a movie are for the pictures that are in it: behind them, none comes that was not there before)
		if (has && fTrack != NULL) {
			if (fRenderFrame < _FlightFrames())
				fShownPictures.insert(item.id);
			else if (fOptions.credits == "-" && fShownPictures.count(item.id) == 0)
				has = false;
		}
		DrawNode(canvas, node, item.layer, theme, has ? &picture : NULL);
	}
	const bigtime_t partLabels = system_time();
	_PlanText(nodes, seconds);
	// the text: its place now and in the frame before is shown again (the picture under it is unchanged)
	fTextRectsBefore.swap(fTextRects);
	fTextRects.clear();
	for (const TextOp& op : fText) {
		const float width = fFonts[op.font].StringWidth(op.text.c_str());
		font_height height;
		fFonts[op.font].GetHeight(&height);
		fTextRects.push_back(BRect(std::floor(op.x) - 3, std::floor(op.y - height.ascent) - 3, std::ceil(op.x + width) + 3, std::ceil(op.y + height.descent) + 3));
	}
	fInvalid.insert(fInvalid.end(), fTextRects.begin(), fTextRects.end());
	fInvalid.insert(fInvalid.end(), fTextRectsBefore.begin(), fTextRectsBefore.end());
	fTilesBefore.swap(fTilesNow);
	fStatsParts[0] += partNodes - partStart;
	fStatsParts[1] += partLabels - partNodes;
	fStatsParts[2] += system_time() - partLabels;
	fInfoParts[0] += partNodes - partStart;
	fInfoParts[1] += partLabels - partNodes;
	fInfoParts[2] += system_time() - partLabels;

	// the time that a frame takes, for the tests
	const bigtime_t work = system_time() - start;
	fStatsFrames++;
	fInfoFrames++;
	fInfoWork += work;
	_UpdateInfo(start, static_cast<int>(nodes.size()), static_cast<int>(lines.size()), canvas.width, canvas.height);
	fStatsWork += work;
	fStatsWorst = std::max(fStatsWorst, work);
	if (fStatsSince == 0)
		fStatsSince = start;
	if (fOptions.stats && start - fStatsSince >= 5000000) {
		printf("flow: %d frames in %.1f s, %.1f ms a frame at the average (backdrop %.1f, nodes %.1f, text %.1f) and %.1f ms to draw it, %.1f ms at the most, %d nodes, %d lines, %d notes, picture %dx%d for a view of %dx%d\n", fStatsFrames,
			(start - fStatsSince) / 1e6, fStatsWork / 1000.0 / fStatsFrames, fStatsParts[0] / 1000.0 / fStatsFrames, fStatsParts[1] / 1000.0 / fStatsFrames,
			fStatsParts[2] / 1000.0 / fStatsFrames, fStatsDraw / 1000.0 / fStatsFrames, fStatsWorst / 1000.0, static_cast<int>(nodes.size()), static_cast<int>(lines.size()), fNotes, canvas.width, canvas.height,
			static_cast<int>(Bounds().Width()) + 1, static_cast<int>(Bounds().Height()) + 1);
		fflush(stdout);
		fStatsSince = start;
		fStatsFrames = 0;
		fStatsWork = fStatsWorst = 0;
		fNotes = 0;
		fStatsParts[0] = fStatsParts[1] = fStatsParts[2] = 0;
		fStatsDraw = 0;
	}
	if (!fOptions.dump.empty() && fScene->Time() >= fNextDump) {
		_Dump();
		fNextDump += fOptions.dumpEvery;
	}
}


/**
 * The text of the frame, planned in pixels of the view (the picture may be smaller than the view): the names of the nodes in the focal band, the line of the themes and what a key did.
 * Which names are shown is decided with some stickiness, and how visible one is changes smoothly: a name fades in when its node comes into the focal band, and dissolves when the
 * node leaves it, goes to the edge or is crowded out by another; nothing appears or disappears from one frame to the next.
 */
void
FlowView::_PlanText(const std::vector<Projected>& nodes, float seconds)
{
	fText.clear();
	if (fBitmap == NULL)
		return;
	const Theme& theme = fLook;
	const float width = Bounds().Width() + 1, height = Bounds().Height() + 1;
	const float sx = width / (fBitmap->Bounds().Width() + 1);
	const float sy = height / (fBitmap->Bounds().Height() + 1);
	// the names go with the size of the picture, so that a movie looks the same at every size; in the window they are never larger than the text of the system
	float nameSize = std::max(10.0f, std::floor(height / 50.0f + 0.5f));
	if (fOptions.render.empty())
		nameSize = std::min(nameSize, be_plain_font->Size());
	if (fFonts[TextOp::kName].Size() != nameSize) {
		fFonts[TextOp::kName].SetSize(nameSize);
		fFonts[TextOp::kKind].SetSize(std::max(9.0f, nameSize * 0.83f));
		fFonts[TextOp::kName].GetHeight(&fNameHeight);
	}
	const BFont& name = fFonts[TextOp::kName];
	const BFont& kind = fFonts[TextOp::kKind];
	const float lineHeight = fNameHeight.ascent + fNameHeight.descent;
	const float margin = 0.09f * std::min(width, height);
	struct Candidate {
		const Projected*	node;
		float				target;		// 0..1, what the position and the focus ask for
		float				current;
		BRect				area;
		bool				context = false;
		bool				crowded = false;
		float				x, y;
		std::string			text, type;
	};
	std::vector<Candidate> candidates;
	std::set<uint32_t> present;
	for (const Projected& node : nodes) {
		present.insert(node.serial);
		const auto known = fLabelAlpha.find(node.serial);
		const float current = known == fLabelAlpha.end() ? 0.0f : known->second;
		const Item& item = fSnapshot.At(node.item);
		// a Context is named whenever it is in the picture and clear enough (it is the key of the music, and the place that the flight is in), not only in the focus
		const bool context = item.layer == Layer::Context && node.alpha > 0.3f && node.radius * sx >= 6;
		if (node.focus <= 0.2f && current <= 0.01f && !context)
			continue;
		Candidate c;
		c.context = context;
		c.node = &node;
		c.current = current;
		c.text = graph::ShownName(item.label);
		c.type = _TypeName(item.type);
		c.x = node.x * sx;
		c.y = node.y * sy + std::max(node.radius * sx, 4.0f) + 8 + fNameHeight.ascent;
		const float w = std::max(name.StringWidth(c.text.c_str()), c.type.empty() ? 0.0f : kind.StringWidth(c.type.c_str()));
		c.area = BRect(c.x - w / 2 - 6, c.y - fNameHeight.ascent - 4, c.x + w / 2 + 6, c.y + lineHeight * 2 + 6);
		// the way to the edge: the name dissolves before it would be cut off
		const float room = std::min(std::min(c.area.left, width - c.area.right), std::min(c.area.top, height - c.area.bottom));
		const float edge = std::max(0.0f, std::min(1.0f, room / margin));
		float inFocus = std::min(1.0f, std::max(0.0f, (node.focus - 0.2f) / 0.5f));
		if (context)
			inFocus = std::max(inFocus, std::min(1.0f, (node.alpha - 0.3f) / 0.4f));
		c.target = inFocus * node.alpha * (edge * edge * (3 - 2 * edge));
		candidates.push_back(c);
	}
	// the ones that are visible already keep their place, then the best in focus; a name never lies over another, nor is one there twice (at most three that are
	// asked for). One that has to make room is gone quickly, and it starts to before the two touch
	std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
		const float ka = (a.current > 0.1f ? 2.0f + a.current : a.target) + (a.context ? 4.0f : 0.0f);
		const float kb = (b.current > 0.1f ? 2.0f + b.current : b.target) + (b.context ? 4.0f : 0.0f);
		return ka > kb;
	});
	std::vector<BRect> placed;
	std::set<int> named;
	const float clearance = 0.012f * height;
	int asked = 0;
	for (Candidate& c : candidates) {
		bool free = named.count(c.node->item) == 0;
		const BRect around = c.area.InsetByCopy(-clearance, -clearance);
		for (const BRect& other : placed)
			free = free && !around.Intersects(other);
		c.crowded = !free;
		if (!free || asked >= 3)
			c.target = 0;
		else if (c.target > 0.02f && !c.context)
			asked++;
		if (free && (c.current > 0.02f || c.target > 0.02f)) {
			placed.push_back(c.area);
			named.insert(c.node->item);
		}
	}
	// the new values: quick enough to be there when the node is, slow to go (about a second)
	const float dt = std::max(0.0f, std::min(seconds, 0.2f));
	for (auto it = fLabelAlpha.begin(); it != fLabelAlpha.end();) {
		if (present.find(it->first) == present.end())
			it = fLabelAlpha.erase(it);
		else
			++it;
	}
	for (Candidate& c : candidates) {
		const float tau = c.crowded ? 0.12f : c.target > c.current ? 0.35f : 0.9f;
		const float alpha = c.current + (c.target - c.current) * (1.0f - std::exp(-dt / tau));
		if (alpha < 0.01f && c.target <= 0.0f) {
			fLabelAlpha.erase(c.node->serial);
			continue;
		}
		fLabelAlpha[c.node->serial] = alpha;
		if (alpha < 0.02f)
			continue;
		TextOp op;
		op.text = c.text;
		op.x = c.x - name.StringWidth(c.text.c_str()) / 2;
		op.y = c.y;
		op.font = TextOp::kName;
		op.color = {232, 240, 242};
		op.alpha = static_cast<uint8_t>(255 * alpha);
		fText.push_back(op);
		if (!c.type.empty()) {
			op.text = c.type;
			op.x = c.x - kind.StringWidth(c.type.c_str()) / 2;
			op.y = c.y + lineHeight + 2;
			op.font = TextOp::kKind;
			op.color = theme.accentSoft;
			op.alpha = static_cast<uint8_t>(220 * alpha);
			fText.push_back(op);
		}
	}

	const bigtime_t now = system_time();
	font_height hintHeight;
	fFonts[TextOp::kHint].GetHeight(&hintHeight);
	// the themes, at the bottom: the one that plays in white, the others in a transparent grey, so that it can be seen that there is a choice (T)
	const bigtime_t barLeft = fBarUntil - now;
	if (barLeft > 0) {
		const float alpha = std::min(1.0f, static_cast<float>(barLeft) / 1000000.0f) * std::min(1.0f, static_cast<float>(now - fBarFrom) / 500000.0f);
		float widths[kThemeCount], names = 0;
		for (int i = 0; i < kThemeCount; i++) {
			widths[i] = fFonts[i == fScene->ThemeIndex() ? TextOp::kBarSelected : TextOp::kBar].StringWidth(("1 " + std::string(ThemeAt(i).name)).c_str());
			names += widths[i];
		}
		// (four letters between them, less where the window is narrow: none of the themes is cut off)
		const float gap = std::max(6.0f, std::min(fFonts[TextOp::kBar].StringWidth("MMMM"), (width - 32 - names) / (kThemeCount - 1)));
		float x = (width - names - gap * (kThemeCount - 1)) / 2;
		for (int i = 0; i < kThemeCount; i++) {
			const bool selected = i == fScene->ThemeIndex();
			TextOp op;
			op.text = std::to_string(i + 1) + " " + ThemeAt(i).name;		// (the number is the key that chooses it)
			op.x = x;
			op.y = height - 30 - hintHeight.descent;
			op.font = selected ? TextOp::kBarSelected : TextOp::kBar;
			op.color = selected ? Rgb{240, 246, 248} : Rgb{176, 192, 196};
			op.alpha = static_cast<uint8_t>((selected ? 235 : 85) * alpha);
			fText.push_back(op);
			x += widths[i] + gap;
		}
	}
	// the technical information (I): top left, in a fixed font
	if (fInfo) {
		font_height infoHeight;
		fFonts[TextOp::kInfo].GetHeight(&infoHeight);
		const float step = infoHeight.ascent + infoHeight.descent + infoHeight.leading + 1;
		for (int i = 0; i < 3; i++) {
			if (fInfoLines[i].empty())
				continue;
			TextOp op;
			op.text = fInfoLines[i];
			op.x = 14;
			op.y = 22 + infoHeight.ascent + i * step;
			op.font = TextOp::kInfo;
			op.color = {190, 214, 220};
			op.alpha = 215;
			fText.push_back(op);
		}
	}
	// what a key did, above it, and fading out
	const bigtime_t left = fHintUntil - now;
	if (left > 0 && !fHint.empty()) {
		const float alpha = std::min(1.0f, static_cast<float>(left) / 600000.0f);
		BFont hint(fFonts[TextOp::kHint]);
		std::string shown = fHint;
		const float room = width - 40;
		if (hint.StringWidth(shown.c_str()) > room) {
			BString truncated(shown.c_str());
			hint.TruncateString(&truncated, B_TRUNCATE_END, room);
			shown = truncated.String();
		}
		TextOp op;
		op.text = shown;
		op.x = (width - hint.StringWidth(shown.c_str())) / 2;
		op.y = height - 62 - hintHeight.descent;
		op.font = TextOp::kHint;
		op.color = {200, 220, 224};
		op.alpha = static_cast<uint8_t>(200 * alpha);
		fText.push_back(op);
	}
}


/** the planned text over the picture, with the blending of the font engine (the view of the window, or the one of the bitmap of a test) */
void
FlowView::_DrawText(BView* target)
{
	target->SetDrawingMode(B_OP_ALPHA);
	target->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
	for (const TextOp& op : fText) {
		target->SetFont(&fFonts[op.font]);
		if (op.font == TextOp::kName || op.font == TextOp::kKind) {
			// (a soft shadow close around the letters of a name, nothing else is painted over: it stays readable on a light picture. Four strings more, a pixel
			// to each side: each one costs as much as the name itself)
			const float step = std::max(1.0f, std::floor(fFonts[op.font].Size() / 12.0f + 0.5f));
			const float sides[][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
			target->SetHighColor(2, 8, 18, static_cast<uint8>(op.alpha * 100 / 255));
			for (const auto& side : sides)
				target->DrawString(op.text.c_str(), BPoint(op.x + side[0] * step, op.y + side[1] * step));
		}
		target->SetHighColor(op.color.r, op.color.g, op.color.b, op.alpha);
		target->DrawString(op.text.c_str(), BPoint(op.x, op.y));
	}
	target->SetDrawingMode(B_OP_COPY);
}


/** the next theme: the colours, the speed and the music change over (the bass of the new theme comes in at once, the old note rings out) */
void
FlowView::_NextTheme()
{
	if (fScene)
		_SwitchTheme(fScene->ThemeIndex() + 1);
}


/** a number key chooses a theme, and Flow keeps it for the next start (the movie programs and the like do not) */
void
FlowView::_ChooseTheme(int theme)
{
	if (!fScene || theme < 0 || theme >= kThemeCount)
		return;
	_SwitchTheme(theme);
	if (fOptions.render.empty() && !fOptions.background) {
		SetFlowInt("theme", theme);
		_Hint(std::string(ThemeAt(theme).name) + ": theme saved for next launch", 3.0f);
	}
}


void
FlowView::_SwitchTheme(int theme)
{
	if (!fScene)
		return;
	fScene->SetTheme(theme);
	fComposer.SetTheme(fScene->ThemeIndex());
	fSound.ApplyTheme(fScene->ThemeIndex());
	if (fAudio)
		fAudio->ApplyTheme(fScene->ThemeIndex());
	fComposer.Restart();
	if (fOptions.stats)
		fprintf(stderr, "flow: theme %s\n", ThemeAt(fScene->ThemeIndex()).name);
	fLookFrom = fLook;			// (the colours go over from what they are now)
	fBlend = 0;
	_ShowThemes(4.0f);
}


/** the keys, on a panel over the picture (the view draws it, a window cannot be translucent) */
void
FlowView::_DrawHelp(BView* target)
{
	static const char* const kLines[][2] = {
		{"Space", "pause or resume flight"},
		{"T", "next theme (colors, speed, and music)"},
		{"1 - 7", "choose your own theme (saved for next launch)"},
		{"A", "toggle a new theme for each Context"},
		{"M", "toggle sound"},
		{"I", "technical stats (frames, timings, size)"},
		{"F", "toggle full screen"},
		{"Esc", "exit full screen"},
		{"S", "save a screenshot to the Desktop"},
		{"R", "turn gently toward another dense area of the graph"},
		{"V", "render a movie of a flight with its music"},
		{"Click", "open the glowing node under the pointer"},
		{"Enter", "open the last clicked or focused node"},
		{"H", "this help"},
	};
	const int count = sizeof(kLines) / sizeof(kLines[0]);
	const BFont& text = fFonts[TextOp::kBar];
	const BFont& title = fFonts[TextOp::kBarSelected];
	font_height height;
	text.GetHeight(&height);
	const float line = height.ascent + height.descent + height.leading + 6;
	float keyWidth = 0, textWidth = title.StringWidth("SEN Flow");
	for (int i = 0; i < count; i++) {
		keyWidth = std::max(keyWidth, title.StringWidth(kLines[i][0]));
		textWidth = std::max(textWidth, text.StringWidth(kLines[i][1]));
	}
	const float pad = 18, gap = 18;
	const float width = pad * 2 + keyWidth + gap + textWidth, panelHeight = pad * 2 + line * (count + 1);
	const BRect bounds = Bounds();
	const float left = floorf((bounds.Width() - width) / 2), top = floorf((bounds.Height() - panelHeight) / 2);
	const BRect box(left, top, left + width, top + panelHeight);
	if (!box.Intersects(target->Bounds()))
		return;
	target->PushState();
	target->SetDrawingMode(B_OP_ALPHA);
	target->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
	target->SetHighColor(4, 12, 16, 195);
	target->FillRoundRect(box, 10, 10);
	target->SetHighColor(150, 190, 198, 90);
	target->StrokeRoundRect(box, 10, 10);
	float y = box.top + pad + height.ascent;
	target->SetFont(&title);
	target->SetHighColor(240, 246, 248, 240);
	target->DrawString("SEN Flow", BPoint(box.left + pad, y));
	y += line;
	for (int i = 0; i < count; i++) {
		target->SetFont(&title);
		target->SetHighColor(fLook.accent.r, fLook.accent.g, fLook.accent.b, 245);
		target->DrawString(kLines[i][0], BPoint(box.left + pad, y));
		target->SetFont(&text);
		target->SetHighColor(214, 226, 230, 240);
		target->DrawString(kLines[i][1], BPoint(box.left + pad + keyWidth + gap, y));
		y += line;
	}
	target->PopState();
}


/** the line of the themes is shown for a while (it also says what T does) */
void
FlowView::_ShowThemes(float seconds)
{
	if (!fOptions.render.empty())
		return;		// (the video has no line of themes: it would last as long as the machine takes, not as the movie)
	fBarFrom = system_time();
	fBarUntil = fBarFrom + static_cast<bigtime_t>(seconds * 1000000.0f);
}


void
FlowView::FadeOut(float seconds)
{
	fFadeFrom = system_time();
	fFadeSeconds = seconds;
	fSound.FadeOut(seconds);
}


void
FlowView::Rest()
{
	delete fRunner;
	fRunner = NULL;
	fMutedBeforeRest = fSound.Muted();
	fSound.SetMuted(true);
}


void
FlowView::Wake()
{
	fFadeSeconds = 0;
	fSound.Unfade();
	fSound.SetMuted(fMutedBeforeRest);
	fLast = 0;
	fAllDirty = true;
	if (fRunner == NULL)
		fRunner = new BMessageRunner(BMessenger(this), new BMessage(kFlowTick), kFrameTime);
	Invalidate();
}


void
FlowView::_Hint(const std::string& text, float seconds)
{
	fHint = text;
	fHintUntil = system_time() + static_cast<bigtime_t>(seconds * 1000000.0f);
}


void
FlowView::Draw(BRect updateRect)
{
	if (fOptions.stats)
		fprintf(stderr, "flow: draw, message '%s' bitmap %p\n", fMessage.c_str(), (void*) fBitmap);
	if (fBitmap != NULL && fScene && fMessage.empty()) {
		const BRect bitmap = fBitmap->Bounds(), view = Bounds();
		if (bitmap.IntegerWidth() == view.IntegerWidth() && bitmap.IntegerHeight() == view.IntegerHeight()) {
			// the same size: only what is to be shown again
			const BRect part = updateRect & view;
			if (part.IsValid())
				DrawBitmap(fBitmap, part, part);
		} else {
			// the window has just been resized (the picture follows within a moment): the whole picture, stretched, without a filter (app_server crashed in its
			// bilinear scaler with parts of a scaled bitmap, see sento/docs/haiku-issues.md)
			DrawBitmap(fBitmap, bitmap, view);
		}
		_DrawText(this);
		if (fHelp)
			_DrawHelp(this);
		if (!fOptions.render.empty() && fRenderStarted && fTrack != NULL) {
			// how far the movie is: a blue bar with the percentage along the bottom edge, drawn on the screen only (the movie is made from its own bitmap, without it)
			const float done = _Progress();
			char text[16];
			snprintf(text, sizeof(text), "%d %%", static_cast<int>(100 * done));
			_DrawProgressBar(this, BRect(Bounds().left + 23, Bounds().bottom - 34, Bounds().right - 23, Bounds().bottom - 18), done, text);
		}
		if (fFilmFraction >= 0)
			_DrawProgressBar(this, _FilmBar(), fFilmFraction, fFilmText.c_str());
		if (fFadeSeconds > 0) {
			// the end: the picture goes dark (the music goes down with it)
			const float t = std::min(1.0f, static_cast<float>(system_time() - fFadeFrom) / (fFadeSeconds * 1000000.0f));
			PushState();
			SetDrawingMode(B_OP_ALPHA);
			SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
			SetHighColor(0, 0, 0, static_cast<uint8>(255 * t * t * (3 - 2 * t)));
			FillRect(Bounds());
			PopState();
		}
		return;
	}
	// (nothing to fly through yet)
	const Theme& theme = ThemeAt(fOptions.theme);
	SetHighColor(theme.backdropTop.r, theme.backdropTop.g, theme.backdropTop.b);
	FillRect(Bounds());
	SetHighColor(200, 220, 224);
	font_height height;
	be_plain_font->GetHeight(&height);
	const char* text = fMessage.c_str();
	DrawString(text, BPoint((Bounds().Width() - be_plain_font->StringWidth(text)) / 2, Bounds().Height() / 2 + height.ascent / 2));
}


void
FlowView::KeyDown(const char* bytes, int32 numBytes)
{
	if (numBytes < 1) {
		BView::KeyDown(bytes, numBytes);
		return;
	}
	switch (bytes[0]) {
		case ' ':
			if (fScene)
				fScene->SetPaused(!fScene->Paused());
			break;
		case 't':
		case 'T':
			_NextTheme();
			break;
		case '1': case '2': case '3': case '4': case '5': case '6': case '7':
			_ChooseTheme(bytes[0] - '1');
			break;
		case 'a':
		case 'A':
			fCycle = !fCycle;
			fCycleContext = -1;
			if (fOptions.render.empty() && !fOptions.background)
				SetFlowBool("cycle", fCycle);
			_Hint(fCycle ? "Switch theme with each new Context" : "Keep current theme", 2.5f);
			break;
		case 'h':
		case 'H':
			fHelp = !fHelp;
			Invalidate();
			break;
		case 'i':
		case 'I':
			fInfo = !fInfo;
			fInfoSince = 0;
			fInfoLines[0] = fInfoLines[1] = fInfoLines[2] = "";
			break;
		case 'r':
		case 'R':
			if (fScene && fOptions.render.empty())
				fScene->Turn();
			break;
		case 'v':
		case 'V':
			if (Window() != NULL && fOptions.render.empty())
				Window()->PostMessage(kFlowFilmDialog);
			break;
		case 'm':
		case 'M':
			fSound.SetMuted(!fSound.Muted());
			if (fOptions.render.empty() && !fOptions.background)
				SetFlowBool("sound", !fSound.Muted());
			if (!fSound.Muted())
				fComposer.Restart();
			_Hint(fSound.Muted() ? "Sound off" : (fSound.Working() || !fSound.Ready() ? "Sound on" : "Sound on (no synthesizer available)"), 2.5f);
			break;
		case 'f':
		case 'F':
			if (Window() != NULL)
				Window()->PostMessage(kFlowFullScreen);
			break;
		case B_ESCAPE:
			if (Window() != NULL)
				Window()->PostMessage(kFlowLeaveFullScreen);
			break;
		case 's':
		case 'S':
			_Screenshot();
			break;
		case B_ENTER:
			_OpenFocused();
			break;
		default:
			BView::KeyDown(bytes, numBytes);
	}
}


/** the lines of the technical information, made from the frames of the last half second */
void
FlowView::_UpdateInfo(bigtime_t now, int nodes, int lines, int width, int height)
{
	if (!fInfo)
		return;
	if (fInfoSince == 0) {
		fInfoSince = now;
		fInfoFrames = 0;
		fInfoWork = fInfoDraw = 0;
		fInfoParts[0] = fInfoParts[1] = fInfoParts[2] = 0;
		return;
	}
	if (now - fInfoSince < 500000 || fInfoFrames == 0)
		return;
	const double seconds = (now - fInfoSince) / 1e6, frames = fInfoFrames;
	char text[160];
	snprintf(text, sizeof(text), "%.0f fps   %.1f ms/frame (%.1f ms server draw)", frames / seconds, fInfoWork / 1000.0 / frames, fInfoDraw / 1000.0 / frames);
	fInfoLines[0] = text;
	snprintf(text, sizeof(text), "backdrop %.1f, nodes %.1f, text %.1f ms", fInfoParts[0] / 1000.0 / frames, fInfoParts[1] / 1000.0 / frames, fInfoParts[2] / 1000.0 / frames);
	fInfoLines[1] = text;
	snprintf(text, sizeof(text), "frame %d×%d, %d nodes, %d edges", width, height, nodes, lines);
	fInfoLines[2] = text;
	fInfoSince = now;
	fInfoFrames = 0;
	fInfoWork = fInfoDraw = 0;
	fInfoParts[0] = fInfoParts[1] = fInfoParts[2] = 0;
}


/** the node that was clicked, or else the one in focus, is opened */
void
FlowView::_OpenFocused()
{
	_OpenItem(fSelected >= 0 ? fSelected : fFocused);
}


/** a node is opened as the file manager opens it (Akita opens an object with the program of its type) */
void
FlowView::_OpenItem(int item)
{
	if (item < 0 || item >= fSnapshot.Count())
		return;
	if (fFullScreen) {
		// (the file manager and Shoji open behind the full screen window, out of sight)
		_Hint("Can't open a node in full-screen mode (press F or Esc to exit).", 3.5f);
		return;
	}
	const auto found = fFiles.find(fSnapshot.At(item).id);
	if (found == fFiles.end()) {
		_Hint("There's no file associated with this node.", 2.5f);
		return;
	}
	BMessage open(B_REFS_RECEIVED);
	open.AddRef("refs", &found->second);
	BMessenger("application/x-vnd.Be-TRAK").SendMessage(&open);
}


/** a bar with a text in it, on a panel that is as see-through as the help (the same dark glass, the same rim): the bar is blue, the text white */
void
FlowView::_DrawProgressBar(BView* target, BRect bar, float fraction, const char* text)
{
	target->PushState();
	target->SetDrawingMode(B_OP_ALPHA);
	target->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
	// glass all through: the dark panel of the help, but lighter, the track a veil and the blue a tint, so that the flight shows through every part (nothing solid, no hard rim)
	const BRect panel = bar.InsetByCopy(-12, -10);
	target->SetHighColor(4, 12, 16, 150);
	target->FillRoundRect(panel, 10, 10);
	target->SetHighColor(150, 190, 198, 40);
	target->StrokeRoundRect(panel, 10, 10);
	target->SetHighColor(200, 225, 255, 30);
	target->FillRoundRect(bar, 4, 4);
	const BRect done(bar.left, bar.top, bar.left + std::max(8.0f, bar.Width() * std::min(1.0f, fraction)), bar.bottom);
	target->SetHighColor(70, 150, 255, 105);
	target->FillRoundRect(done, 4, 4);
	target->SetHighColor(190, 225, 255, 70);
	target->StrokeLine(BPoint(done.left + 3, done.top + 1), BPoint(done.right - 3, done.top + 1));
	target->SetHighColor(240, 246, 248, 250);
	font_height metrics;
	target->GetFontHeight(&metrics);
	BString label(text);
	target->TruncateString(&label, B_TRUNCATE_END, bar.Width() - 12);
	target->DrawString(label.String(), BPoint((bar.left + bar.right - target->StringWidth(label.String())) / 2, bar.top + (bar.Height() + metrics.ascent - metrics.descent) / 2));
	target->PopState();
}


/** where the bar of a movie that is being made is: along the bottom, in the middle */
BRect
FlowView::_FilmBar() const
{
	const BRect all = Bounds();
	const float width = std::min(520.0f, all.Width() - 40);
	const float middle = (all.left + all.right) / 2;
	return BRect(middle - width / 2, all.bottom - 40, middle + width / 2, all.bottom - 20);
}


void
FlowView::SetFilmProgress(float fraction, const char* text)
{
	const bool was = fFilmFraction >= 0;
	fFilmFraction = fraction;
	fFilmText = text != NULL ? text : "";
	if (was || fraction >= 0)
		Invalidate(_FilmBar().InsetByCopy(-14, -12));
	// (no bar any more, but something to say: the movie is made)
	if (fraction < 0 && !fFilmText.empty())
		_Hint(fFilmText, 5.0f);
}


int
FlowView::_NodeAt(BPoint where) const
{
	if (fBitmap == NULL)
		return -1;
	// (the view and the picture may differ a little in size: the point is in pixels of the picture)
	const float sx = (fBitmap->Bounds().Width() + 1) / (Bounds().Width() + 1), sy = (fBitmap->Bounds().Height() + 1) / (Bounds().Height() + 1);
	const float x = where.x * sx, y = where.y * sy;
	int found = -1;
	float nearest = 0;
	for (const Projected& node : fNodes) {
		if (node.alpha < 0.35f)
			continue;
		// (a small node far away is hard to hit: it has a margin of a few pixels)
		const float reach = std::max(node.radius, 7.0f) + 4.0f;
		if (std::hypot(node.x - x, node.y - y) > reach)
			continue;
		if (found < 0 || node.depth < nearest) {
			found = node.item;
			nearest = node.depth;
		}
	}
	return found;
}


void
FlowView::MouseMoved(BPoint where, uint32 transit, const BMessage* dragMessage)
{
	fMouse = where;
	fMouseIn = transit != B_EXITED_VIEW;
	if (Window() != NULL)
		Window()->PostMessage(kFlowMouseMoved);
	BView::MouseMoved(where, transit, dragMessage);
}


void
FlowView::MouseDown(BPoint where)
{
	MakeFocus(true);
	BMessage* current = Window() != NULL ? Window()->CurrentMessage() : NULL;
	int32 buttons = 0, clicks = 1;
	if (current != NULL) {
		current->FindInt32("buttons", &buttons);
		current->FindInt32("clicks", &clicks);
	}
	if ((buttons & B_PRIMARY_MOUSE_BUTTON) == 0)
		return;
	if (fFilmFraction >= 0 && _FilmBar().InsetByCopy(-12, -10).Contains(where)) {
		Window()->PostMessage(kFlowFilmStop);		// (the bar of the movie is a button: it stops it)
		return;
	}
	fMouse = where;
	fMouseIn = true;
	const int item = _NodeAt(where);
	if (item < 0) {
		fSelected = -1;
		return;
	}
	// a click opens the node (a double click is the same click twice: it opens nothing more); the node stays lit, as an answer
	fSelected = item;
	if (clicks < 2)
		_OpenItem(item);
}


/** a picture of the frame (a test: no screenshot is needed, and the screen blanker does not matter) */
void
FlowView::_Dump()
{
	if (fBitmap == NULL)
		return;
	char name[1024];
	snprintf(name, sizeof(name), "%s-%03d.png", fOptions.dump.c_str(), fDumped);
	_SavePicture(name);
	if (++fDumped >= fOptions.dumpCount && fOptions.dumpCount > 0)
		be_app->PostMessage(B_QUIT_REQUESTED);
}


// #pragma mark - the video (a prototype)


/** the file format of the extension of the file, and the encoder that suits it (MPEG-4 video for AVI, Matroska and MPEG, Theora for Ogg), then the track and the header of the file */
bool
FlowView::_StartMovie()
{
	const std::string& path = fOptions.render;
	const size_t dot = path.rfind('.');
	const std::string extension = dot == std::string::npos ? "" : path.substr(dot + 1);
	// (before any file is made: a credits file that cannot be read leaves no movie behind)
	// (from what the movie shows, this is all it could show: what it did show is known when the flight is over)
	std::string problem;
	if (!fOptions.credits.empty() && !_PlanCredits(fBitmap->Bounds().IntegerWidth() + 1, fBitmap->Bounds().IntegerHeight() + 1, &problem)) {
		_FilmFailed(problem);
		return false;
	}
	media_format raw;
	memset(&raw, 0, sizeof(raw));
	raw.type = B_MEDIA_RAW_VIDEO;
	raw.u.raw_video = media_raw_video_format::wildcard;
	raw.u.raw_video.display.format = B_RGB32;
	raw.u.raw_video.display.line_width = fBitmap->Bounds().IntegerWidth() + 1;
	raw.u.raw_video.display.line_count = fBitmap->Bounds().IntegerHeight() + 1;
	raw.u.raw_video.display.bytes_per_row = fBitmap->BytesPerRow();
	raw.u.raw_video.field_rate = static_cast<float>(fOptions.renderFps);
	raw.u.raw_video.orientation = B_VIDEO_TOP_LEFT_RIGHT;
	raw.u.raw_video.pixel_width_aspect = 1;
	raw.u.raw_video.pixel_height_aspect = 1;
	raw.u.raw_video.last_active = raw.u.raw_video.display.line_count - 1;

	int32 cookie = 0;
	media_file_format format;
	bool found = false;
	while (get_next_file_format(&cookie, &format) == B_OK) {
		if ((format.capabilities & media_file_format::B_WRITABLE) != 0 && (format.capabilities & media_file_format::B_KNOWS_ENCODED_VIDEO) != 0
			&& extension == format.file_extension) {
			found = true;
			break;
		}
	}
	if (!found) {
		_FilmFailed("No video format supports ." + extension + " (try .mkv, .avi, or .ogv).");
		return false;
	}
	const char* wanted = extension == "ogv" ? "theora" : "mpeg4";
	media_codec_info codec;
	bool haveCodec = false;
	int32 encoders = 0;
	media_format out, acceptedIn, acceptedOut;
	memset(&out, 0, sizeof(out));
	out.type = B_MEDIA_ENCODED_VIDEO;
	media_codec_info candidate;
	while (get_next_encoder(&encoders, &format, &raw, &out, &candidate, &acceptedIn, &acceptedOut) == B_OK) {
		if (!haveCodec || strcmp(candidate.short_name, wanted) == 0) {
			codec = candidate;
			haveCodec = true;
		}
		if (strcmp(candidate.short_name, wanted) == 0)
			break;
	}
	if (!haveCodec) {
		_FilmFailed(std::string("No video encoder available for ") + format.pretty_name + ".");
		return false;
	}
	BEntry entry(path.c_str());
	entry_ref ref;
	if (entry.GetRef(&ref) != B_OK) {
		// (a file that does not exist yet has no ref: make it)
		BFile(path.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
		entry.SetTo(path.c_str());
		if (entry.GetRef(&ref) != B_OK)
			return false;
	}
	fMovie = new BMediaFile(&ref, &format);
	if (fMovie->InitCheck() != B_OK) {
		_FilmFailed("Can't write file " + path + ": " + strerror(fMovie->InitCheck()));
		return false;
	}
	media_format input = raw;
	fTrack = fMovie->CreateTrack(&input, &codec);
	if (fTrack == NULL) {
		_FilmFailed(std::string("Couldn't create a video track with ") + codec.pretty_name + ".");
		return false;
	}
	fTrack->SetQuality(0.9f);

	// the music goes into a WAV file beside the movie (the ffmpeg plugin cannot write an audio track, see OfflineSynth): movie.mkv -> movie.wav
	if (fOptions.renderSound) {
		std::unique_ptr<OfflineSynth> audio(new OfflineSynth());
		const int rate = 44100;
		const size_t dot = path.rfind('.');
		const std::string wavePath = (dot == std::string::npos ? path : path.substr(0, dot)) + ".wav";
		std::unique_ptr<WaveWriter> wave(new WaveWriter());
		if (!audio->Load("", rate))
			fprintf(stderr, "flow: no music: %s\n", audio->Error().c_str());
		else if (!wave->Open(wavePath, rate))
			fprintf(stderr, "flow: no music: cannot write %s\n", wavePath.c_str());
		else {
			fAudio = std::move(audio);
			fWave = std::move(wave);
			fAudio->ApplyTheme(fScene->ThemeIndex());
			fprintf(stderr, "flow: music: %s with the SoundFont %s\n", wavePath.c_str(), fAudio->SoundFont().c_str());
		}
	}
	if (fMovie->CommitHeader() != B_OK) {
		_FilmFailed("Couldn't write the file header.");
		return false;
	}
	fprintf(stderr, "flow: video %s, %s in %s, %d" "\xc3\x97" "%d, %d a second, %s\n", path.c_str(), codec.pretty_name, format.pretty_name,
		static_cast<int>(raw.u.raw_video.display.line_width), static_cast<int>(raw.u.raw_video.display.line_count), fOptions.renderFps,
		fOptions.renderTour ? "all Contexts" : (std::to_string(fOptions.renderSeconds) + " seconds").c_str());
	// (the frame with its text: a bitmap with a view of its own, the text is drawn over a copy of the picture)
	fRenderBitmap = new BBitmap(fBitmap->Bounds(), B_RGB32, true);
	fRenderPaint = new BView(fRenderBitmap->Bounds(), "render", B_FOLLOW_NONE, B_WILL_DRAW);
	fRenderBitmap->AddChild(fRenderPaint);
	return fRenderBitmap->IsValid();
}


void
FlowView::_FilmFailed(const std::string& text)
{
	fFilmError = text;
	fprintf(stderr, "flow: %s\n", text.c_str());
}


void
FlowView::FilmFailed(const std::string& text)
{
	_FilmFailed(text);
	_FilmReport("failed", text.c_str());
	be_app->PostMessage(B_QUIT_REQUESTED);
}


void
FlowView::_FilmReport(const char* state, const char* text)
{
	BMessage report(kFlowFilmProgress);
	report.AddString("state", state);
	report.AddInt32("frames", fRenderFrame);
	report.AddInt32("of", _ExpectedFrames());	// (0: how long it takes is not known)
	report.AddFloat("fraction", _Progress());
	report.AddInt32("fps", std::max(1, fOptions.renderFps));
	report.AddString("path", fOptions.render.c_str());
	if (text != NULL)
		report.AddString("text", text);
	BMessenger flight(kFlowSignature);
	flight.SendMessage(&report);
	// (no Flow is there to say it: the system does)
	const bool done = strcmp(state, "done") == 0;
	if (fOptions.background && !flight.IsValid() && (done || strcmp(state, "failed") == 0)) {
		BNotification notification(done ? B_INFORMATION_NOTIFICATION : B_ERROR_NOTIFICATION);
		notification.SetGroup("SEN Flow");
		notification.SetTitle(done ? "Movie rendered" : "Couldn't render movie");
		const BPath movie(fOptions.render.c_str());
		notification.SetContent(done && movie.InitCheck() == B_OK ? movie.Leaf() : (text != NULL ? text : ""));
		entry_ref ref;
		if (done && get_ref_for_path(fOptions.render.c_str(), &ref) == B_OK)
			notification.SetOnClickFile(&ref);		// (a click opens the movie)
		notification.SetMessageID("sen-flow-movie");
		notification.Send();
	}
}


void
FlowView::_FinishMovie()
{
	if (fWave) {
		// (the music is made as loud as the sound of the MIDI Kit is asked for, which is quiet in a file: the loudest sample goes to 0.9)
		const float peak = fAudio ? fAudio->Peak() : 0.0f;
		const float gain = peak > 0.002f ? std::min(16.0f, 0.9f / peak) : 1.0f;
		if (!fWave->Close(gain))
			fprintf(stderr, "flow: the music file could not be written\n");
		fWave.reset();
	}
	if (fTrack != NULL) {
		fTrack->Flush();
		fMovie->ReleaseTrack(fTrack);
		fTrack = NULL;
	}
	if (fMovie != NULL) {
		fMovie->CloseFile();
		delete fMovie;
		fMovie = NULL;
	}
	delete fRenderBitmap;		// (with its view)
	fRenderBitmap = NULL;
	fRenderPaint = NULL;
}


/** one frame of the video: the flight goes on by 1 / fps, the picture and its text are written, and the next one is asked for at once */
void
FlowView::_RenderTick()
{
	if (fRenderStarted && fTrack == NULL)
		return;		// (the video is finished or failed: a frame that was still asked for is dropped)
	if (!fScene || !fMessage.empty())
		return;		// (the objects are still being read: the timer asks again)
	if (!fRenderStarted) {
		_Frame();		// (makes the picture of the size of the view)
		if (fBitmap == NULL)
			return;
		const int width = fBitmap->Bounds().IntegerWidth() + 1, height = fBitmap->Bounds().IntegerHeight() + 1;
		if (width != fOptions.renderWidth || height != fOptions.renderHeight) {
			if (++fRenderTries < 100)
				return;		// (the window is not of the size yet)
			char text[160];
			snprintf(text, sizeof(text), "The movie window is %d×%d instead of %d×%d (does this resolution fit on your screen?).", width, height, fOptions.renderWidth, fOptions.renderHeight);
			_FilmFailed(text);
			_FilmReport("failed", fFilmError.c_str());
			be_app->PostMessage(B_QUIT_REQUESTED);
			return;
		}
		fRenderStarted = true;
		if (!_StartMovie()) {
			_FinishMovie();
			_FilmReport("failed", fFilmError.empty() ? "Couldn't start rendering the movie." : fFilmError.c_str());
			be_app->PostMessage(B_QUIT_REQUESTED);
			return;
		}
		// (how long a tour takes would be known only at its end: it is flown once ahead, so that the progress and the length are right from the start)
		if (fOptions.renderTour) {
			fTourEstimate = _CountTourFrames();
			// (now the length of the flight is known: the credits that follow it are fitted to it)
			std::string problem;
			if (!fOptions.credits.empty() && !_PlanCredits(fBitmap->Bounds().IntegerWidth() + 1, fBitmap->Bounds().IntegerHeight() + 1, &problem))
				fprintf(stderr, "flow: credits: %s\n", problem.c_str());
		}
		// (from here on the frames come as fast as they are made, not by the timer)
		delete fRunner;
		fRunner = NULL;
	}
	_Frame();
	memcpy(fRenderBitmap->Bits(), fBitmap->Bits(), std::min(fRenderBitmap->BitsLength(), fBitmap->BitsLength()));
	// a tour is over: a few seconds more, in which the music goes down
	if (fOptions.renderTour && fTourFrames == kNoEnd && fScene->Finished()) {
		fTourFrames = fRenderFrame + 3 * std::max(1, fOptions.renderFps);
		fprintf(stderr, "flow: the flight ends at frame %d (counted ahead: %d)\n", fTourFrames, fTourEstimate);
	}
	// (the flight is over: now the credits are made from the pictures that it did show; if that fails, the first list stays, which has them all)
	if (fOptions.credits == "-" && fRenderFrame == _FlightFrames()) {
		std::string problem;
		if (!_PlanCredits(fBitmap->Bounds().IntegerWidth() + 1, fBitmap->Bounds().IntegerHeight() + 1, &problem))
			fprintf(stderr, "flow: credits: %s\n", problem.c_str());
	}
	if (fRenderBitmap->Lock()) {
		_DrawText(fRenderPaint);
		fRenderPaint->Sync();
		const int credits = fRenderFrame - _FlightFrames();
		if (fCreditsFrames > 0 && credits >= 0)
			_DrawCredits(credits);
		// (the movie ends in black)
		const int fadeFrames = static_cast<int>(kFadeSeconds * fOptions.renderFps + 0.5f);
		const int after = _TotalFrames() - 1 - fRenderFrame;
		if (after < fadeFrames) {
			const int keep = 256 * std::max(0, after) / std::max(1, fadeFrames);
			uint8* bits = static_cast<uint8*>(fRenderBitmap->Bits());
			for (int32 i = 0; i + 3 < fRenderBitmap->BitsLength(); i += 4) {
				bits[i] = static_cast<uint8>(bits[i] * keep >> 8);
				bits[i + 1] = static_cast<uint8>(bits[i + 1] * keep >> 8);
				bits[i + 2] = static_cast<uint8>(bits[i + 2] * keep >> 8);
			}
		}
		fRenderBitmap->Unlock();
	}
	if (fTrack->WriteFrames(fRenderBitmap->Bits(), 1) != B_OK) {
		_FilmFailed("Couldn't write a frame (is the disk full?).");
		_FinishMovie();
		_FilmReport("failed", fFilmError.c_str());
		be_app->PostMessage(B_QUIT_REQUESTED);
		return;
	}
	if (fAudio && fWave) {
		// (the sound of this frame: as many sample frames as bring the music to the end of the frame, so that the rounding does not drift)
		const long long wanted = static_cast<long long>(fRenderFrame + 1) * fAudio->SampleRate() / fOptions.renderFps;
		const int frames = static_cast<int>(wanted - fAudioFrames);
		std::vector<int16_t> samples;
		fAudio->Advance(fFixedStep, frames, &samples);
		fAudioFrames = wanted;
		// (the music goes down over the last three seconds of the movie; of a tour that could not be counted ahead the end is known only when it is near)
		const float left = static_cast<float>(_TotalFrames() - fRenderFrame) / (3.0f * fOptions.renderFps);
		if (left < 1.0f) {
			const float step = 1.0f / (3.0f * fOptions.renderFps * std::max(1, frames));
			for (size_t i = 0; i < samples.size(); i++)
				samples[i] = static_cast<int16_t>(samples[i] * std::max(0.0f, left - step * static_cast<float>(i / 2)));
		}
		if (!fWave->Write(samples.data(), frames)) {
			_FilmFailed("Couldn't write the audio file (is the disk full?).");
			_FinishMovie();
			_FilmReport("failed", fFilmError.c_str());
			be_app->PostMessage(B_QUIT_REQUESTED);
			return;
		}
	}
	fRenderFrame++;
	if (fRenderFrame % fOptions.renderFps == 0) {
		if (_ExpectedFrames() == 0)
			fprintf(stderr, "flow: %d seconds, %d of %d objects\n", fRenderFrame / fOptions.renderFps, fScene->Shown(), fScene->TourSize());
		else
			fprintf(stderr, "flow: %d of %d seconds\n", fRenderFrame / fOptions.renderFps, _ExpectedFrames() / fOptions.renderFps);
	}
	// (the dialog that asked for the movie hears of it twice a second, not once for a second of movie: that takes ten seconds on a slow machine)
	if (system_time() - fLastReport >= 500000) {
		fLastReport = system_time();
		_FilmReport("running");
		// (the percentage is in the title of the window, which is not part of the picture of the movie)
		if (Window() != NULL) {
			char title[64];
			snprintf(title, sizeof(title), "SEN Flow %s rendering movie (%d %%)", "\xe2\x80\x93", static_cast<int>(100 * _Progress()));
			Window()->SetTitle(title);
		}
	}
	if (!fOptions.background && fRenderFrame % std::max(1, fOptions.renderFps / 2) == 0)
		Invalidate();		// (a look at what is being made, with the bar of how far it is)
	if (fRenderFrame >= _TotalFrames()) {
		if (fAudio)
			fprintf(stderr, "flow: loudest sample %.2f\n", fAudio->Peak());
		_FinishMovie();
		fprintf(stderr, "flow: done, %s\n", fOptions.render.c_str());
		_FilmReport("done");
		be_app->PostMessage(B_QUIT_REQUESTED);
		return;
	}
	BMessenger(this).SendMessage(kFlowTick);
}

int
FlowView::_FlightFrames() const
{
	return fOptions.renderTour ? fTourFrames : fOptions.renderSeconds * std::max(1, fOptions.renderFps);
}


int
FlowView::_TotalFrames() const
{
	return _FlightFrames() + fCreditsFrames;
}


int
FlowView::_CountTourFrames() const
{
	const int fps = std::max(1, fOptions.renderFps);
	Scene ahead = *fScene;
	// (what changes the flight on the way: with Auto-Cycle every new Context brings the next theme, and with it another pace)
	int context = fCycleContext;
	std::vector<FocusEvent> events;
	for (int frame = 0; frame < 4 * 60 * 60 * fps; frame++) {
		events.clear();
		ahead.Step(fFixedStep, &events);
		for (const FocusEvent& event : events) {
			if (!fCycle || event.layer != Layer::Context || event.item == context)
				continue;
			if (context >= 0)
				ahead.SetTheme(ahead.ThemeIndex() + 1);
			context = event.item;
		}
		if (ahead.Finished()) {
			const Walker& walk = ahead.GetWalker();
			fprintf(stderr, "flow: tour: %d items, %d relations (%d of them in a second pass), %d not shown\n", walk.TourSize(), walk.Relations(), std::max(0, walk.LeftByFirstPass()), walk.UnseenRelations());
			return frame + 3 * fps;
		}
	}
	return 0;
}


int
FlowView::_ExpectedFrames() const
{
	const int flight = _FlightFrames() != kNoEnd ? _FlightFrames() : fTourEstimate;
	return flight > 0 ? flight + fCreditsFrames : 0;
}


float
FlowView::_Progress() const
{
	const int expected = _ExpectedFrames();
	if (expected > 0)
		return std::min(1.0f, static_cast<float>(fRenderFrame) / expected);
	return fScene ? 0.9f * fScene->Shown() / std::max(1, fScene->TourSize()) : 0.0f;
}


bool
FlowView::_CreditsMarkdown(std::string* markdown, std::string* problem)
{
	const std::string& source = fOptions.credits;
	const bool fromMovie = source == "-";
	if (!fromMovie && !IsExportFile(source)) {
		BFile file(source.c_str(), B_READ_ONLY);
		off_t size = 0;
		if (file.InitCheck() != B_OK || file.GetSize(&size) != B_OK || size > 256 * 1024) {
			*problem = "Couldn't read the credits file (or it exceeds 256 KB): " + source;
			return false;
		}
		markdown->assign(static_cast<size_t>(size), '\0');
		if (size > 0 && file.Read(&(*markdown)[0], markdown->size()) != static_cast<ssize_t>(size)) {
			*problem = "Couldn't read the credits file: " + source;
			return false;
		}
		return true;
	}

	// (the server reads exports and writes their credits: it is asked, with the scripting suite that everyone may use)
	BMessage request(B_GET_PROPERTY);
	request.AddSpecifier("Attributions");
	if (fromMovie) {
		int32 count = 0;
		for (int i = 0; i < fSnapshot.Count(); i++) {
			const auto found = fFiles.find(fSnapshot.At(i).id);
			if (found != fFiles.end()) {
				request.AddRef("ref", &found->second);
				count++;
			}
		}
		if (count == 0) {
			markdown->clear();
			return true;
		}
		// (after the flight: pictures for those that were in it)
		if (fRenderStarted && fRenderFrame >= _FlightFrames()) {
			request.AddBool("onlyPictured", true);
			for (const std::string& id : fShownPictures)
				request.AddString("pictured", id.c_str());
		}
	} else {
		entry_ref ref;
		if (get_ref_for_path(source.c_str(), &ref) != B_OK) {
			*problem = "Couldn't read the export: " + source;
			return false;
		}
		request.AddRef("file", &ref);
	}

	BMessenger server(sen::kServerSignature);
	if (!server.IsValid()) {
		be_roster->Launch(sen::kServerSignature);
		server = BMessenger(sen::kServerSignature);
	}
	BMessage reply;
	const char* text = NULL;
	status_t status = server.SendMessage(&request, &reply, 10000000, 120000000);
	if (status != B_OK || reply.FindString("result", &text) != B_OK) {
		const char* message = reply.GetString("message", status != B_OK ? strerror(status) : "is your SEN installation up to date?");
		*problem = std::string("The SEN server couldn't collect the credits: ") + message;
		return false;
	}
	*markdown = text;
	return true;
}


bool
FlowView::_PlanCredits(int width, int height, std::string* problem)
{
	std::string markdown;
	if (!_CreditsMarkdown(&markdown, problem))
		return false;
	const std::vector<CreditLine> lines = ParseCredits(markdown);
	// (with nothing to say of the movie itself there is still "Made with SEN")
	if (lines.empty() && fOptions.credits != "-") {
		*problem = "The credits file has nothing to display: " + fOptions.credits;
		return false;
	}

	// (the sizes follow the height of the picture, so that the credits look the same at every size)
	const float base = std::max(14.0f, height / 30.0f);
	enum { kTitleFont, kHeadingFont, kBoldFont, kPlainFont };
	const float sizes[4] = {base * 1.8f, base * 1.2f, base, base * 0.9f};
	for (int i = 0; i < 4; i++) {
		fCreditFonts[i] = i == kPlainFont ? *be_plain_font : *be_bold_font;
		fCreditFonts[i].SetSize(sizes[i]);
	}
	const Theme& theme = ThemeAt(fScene->ThemeIndex());
	const Rgb white = {240, 246, 248}, soft = {170, 192, 198};

	fCreditRows.clear();
	fCreditPages.clear();
	const float room = width * 0.82f;
	int section = -1;
	bool afterHeading = false;
	float y = 0;
	for (const CreditLine& line : lines) {
		if (line.style == CreditLine::kGap) {
			y += base * 0.9f;
			continue;
		}
		const int font = line.style == CreditLine::kTitle ? kTitleFont : line.style == CreditLine::kHeading ? kHeadingFont
			: line.style == CreditLine::kName ? kBoldFont : kPlainFont;
		const Rgb color = line.style == CreditLine::kHeading ? theme.accent : line.style == CreditLine::kDetail ? soft : white;
		if (line.style == CreditLine::kHeading)
			y += base;
		// (words to the next line when the line is full; a word that is wider than the picture is cut)
		std::vector<std::string> wrapped;
		std::string current;
		size_t start = 0;
		while (start <= line.text.size()) {
			size_t end = line.text.find(' ', start);
			if (end == std::string::npos)
				end = line.text.size();
			const std::string word = line.text.substr(start, end - start);
			start = end + 1;
			if (word.empty())
				continue;
			const std::string longer = current.empty() ? word : current + " " + word;
			if (!current.empty() && fCreditFonts[font].StringWidth(longer.c_str()) > room) {
				wrapped.push_back(current);
				current = word;
			} else
				current = longer;
		}
		if (!current.empty())
			wrapped.push_back(current);
		if (line.style == CreditLine::kHeading)
			section = static_cast<int>(fCreditRows.size());
		// (a page begins with an entry, a title or a heading: never between a name and its credit, nor between a heading and its first entry)
		bool mayStart = line.style != CreditLine::kDetail && !afterHeading;
		afterHeading = line.style == CreditLine::kHeading;
		for (const std::string& text : wrapped) {
			BString shown(text.c_str());
			fCreditFonts[font].TruncateString(&shown, B_TRUNCATE_END, room);
			y += sizes[font] * 1.4f;
			fCreditRows.push_back({shown.String(), (width - fCreditFonts[font].StringWidth(shown.String())) / 2, y, font, color, mayStart, section});
			mayStart = false;
		}
		if (line.style == CreditLine::kDetail)
			y += base * 0.45f;		// (an entry, then the next one)
	}
	fCreditsHeight = y + base;
	_PreparePlug(base);
	const float fps = static_cast<float>(std::max(1, fOptions.renderFps));
	// (left to the text, they are at most a fifth of the movie: 0 = a tour that was not counted yet, its credits are planned again when it was)
	const int flightFrames = _FlightFrames() != kNoEnd ? _FlightFrames() : fTourEstimate;
	const float flightSeconds = flightFrames / fps;

	if (fOptions.creditsRolling) {
		// (the roll begins below the picture and ends with "Made with SEN" in the middle of it, where it stays for a moment; a whole picture lies between the last
		// credit and that, so that it comes in as the last line leaves, and from there on, alone, it slows down until it stands)
		fRollTop = fCreditsHeight - base + height;
		fRollTravel = height / 2.0f + fRollTop + fPlugHeight / 2;
		fRollEase = (height + fPlugHeight) / 2.0f;
		float hold = 2.5f, rolling = CreditsSeconds(fRollTravel + fRollEase - height, static_cast<float>(height));
		if (fOptions.creditsSeconds > 0) {
			hold = std::min(hold, fOptions.creditsSeconds / 4.0f);
			rolling = fOptions.creditsSeconds - hold;
		}
		float speed = (fRollTravel + fRollEase) / std::max(1.0f, rolling * fps);
		if (fOptions.creditsSeconds <= 0) {
			const float capped = CappedCreditsSeconds(rolling, flightSeconds, hold + kFadeSeconds);
			const bool limited = capped < rolling;
			speed = WholeRollSpeed((fRollTravel + fRollEase) / std::max(1.0f, capped * fps), limited);
		}
		fRollFrames = std::max(1.0f, (fRollTravel + fRollEase) / speed);
		fCreditsFrames = static_cast<int>(std::ceil(fRollFrames - 0.001f)) + static_cast<int>(hold * fps + 0.5f) + static_cast<int>(kFadeSeconds * fps + 0.5f);
		fprintf(stderr, "flow: credits: %zu lines from %s, rolling, %.0f seconds\n", fCreditRows.size(), fOptions.credits == "-" ? "the movie" : fOptions.credits.c_str(), fCreditsFrames / fps);
		return true;
	}

	// still pages: as many rows as go on the picture, and room for the heading that is said again where its section goes on
	std::vector<CreditSpan> spans;
	for (const CreditRow& row : fCreditRows)
		spans.push_back({row.y - sizes[row.font] * 1.4f, row.y + sizes[row.font] * 0.3f, row.mayStart});
	const float headingLine = sizes[kHeadingFont] * 1.8f;
	const float pageRoom = height * 0.84f - headingLine;
	const std::vector<size_t> starts = CreditsPages(spans, pageRoom);
	std::vector<float> needed;
	float total = 0;
	for (size_t page = 0; page < starts.size(); page++) {
		const size_t first = starts[page], last = page + 1 < starts.size() ? starts[page + 1] : fCreditRows.size();
		const int under = fCreditRows[first].section;
		const float extra = under >= 0 && static_cast<size_t>(under) < first ? headingLine : 0;
		const float pageHeight = spans[last - 1].bottom - spans[first].top + extra;
		const float topY = (height - pageHeight) / 2;
		fCreditPages.push_back({first, last, topY + extra - spans[first].top, extra > 0 ? topY + sizes[kHeadingFont] * 1.2f : 0, 0, 0});
		needed.push_back(CreditsPageSeconds(pageHeight, static_cast<float>(height)));
		total += needed.back();
	}
	// ("Made with SEN" is the end card: a page of its own)
	fCreditPages.push_back({fCreditRows.size(), fCreditRows.size(), 0, 0, (height - fPlugHeight) / 2, 0});
	needed.push_back(CreditsPageSeconds(fPlugHeight, static_cast<float>(height)));
	total += needed.back();
	// (a time that was asked for is shared among the pages as they need it)
	float share = fOptions.creditsSeconds > 0 ? fOptions.creditsSeconds / total : 1.0f, cardShare = share;
	// (left to the text, the pages before the end card go faster where all would be more than a fifth of the movie)
	const float card = needed.back();
	if (fOptions.creditsSeconds <= 0 && total > card) {
		share = CappedCreditsSeconds(total - card, flightSeconds, card + kFadeSeconds) / (total - card);
		cardShare = 1.0f;
	}
	fCreditsFrames = 0;
	for (size_t page = 0; page < fCreditPages.size(); page++) {
		const float each = page + 1 < fCreditPages.size() ? share : cardShare;
		fCreditPages[page].frames = std::max(1, static_cast<int>(needed[page] * each * fps + 0.5f));
		fCreditsFrames += fCreditPages[page].frames;
	}
	// (the end card stays while the movie goes to black)
	fCreditPages.back().frames += static_cast<int>(kFadeSeconds * fps + 0.5f);
	fCreditsFrames += static_cast<int>(kFadeSeconds * fps + 0.5f);
	fprintf(stderr, "flow: credits: %zu lines from %s, %zu pages, %.0f seconds\n", fCreditRows.size(), fOptions.credits == "-" ? "the movie" : fOptions.credits.c_str(), fCreditPages.size(), fCreditsFrames / fps);
	return true;
}


/** (the render bitmap is locked, and the frame with the labels of its nodes is in it) */
void
FlowView::_DrawCredits(int frame)
{
	const float fps = static_cast<float>(std::max(1, fOptions.renderFps));
	// the flight goes on behind, and goes dark in a moment: the pixels are dimmed here, the text is drawn over them
	const float dark = std::min(1.0f, frame / (1.2f * fps));
	const int keep = static_cast<int>(256 * (1.0f - 0.8f * dark));
	uint8* bits = static_cast<uint8*>(fRenderBitmap->Bits());
	for (int32 i = 0; i + 3 < fRenderBitmap->BitsLength(); i += 4) {
		bits[i] = static_cast<uint8>(bits[i] * keep >> 8);
		bits[i + 1] = static_cast<uint8>(bits[i + 1] * keep >> 8);
		bits[i + 2] = static_cast<uint8>(bits[i + 2] * keep >> 8);
	}
	const float height = fRenderBitmap->Bounds().Height() + 1;
	if (!fOptions.creditsRolling) {
		// (the page of this frame: it comes and goes softly, the last one stays to the end)
		size_t page = 0;
		int local = frame;
		while (page + 1 < fCreditPages.size() && local >= fCreditPages[page].frames)
			local -= fCreditPages[page++].frames;
		const CreditPage& shown = fCreditPages[page];
		float strength = std::min(1.0f, (local + 1) / (0.4f * fps));
		if (page + 1 < fCreditPages.size())
			strength = std::min(strength, (shown.frames - local) / (0.4f * fps));
		const uint8 alpha = static_cast<uint8>(255 * std::max(0.0f, strength));
		fRenderPaint->SetDrawingMode(B_OP_ALPHA);
		fRenderPaint->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
		const auto draw = [&](const CreditRow& row, float x, float y) {
			fRenderPaint->SetFont(&fCreditFonts[row.font]);
			fRenderPaint->SetHighColor(row.color.r, row.color.g, row.color.b, alpha);
			fRenderPaint->DrawString(row.text.c_str(), BPoint(x, y));
		};
		if (shown.headingY > 0) {
			const CreditRow& heading = fCreditRows[fCreditRows[shown.first].section];
			draw(heading, heading.x, shown.headingY);
		}
		for (size_t i = shown.first; i < shown.last; i++)
			draw(fCreditRows[i], fCreditRows[i].x, shown.offset + fCreditRows[i].y);
		if (shown.plugTop > 0)
			_DrawPlug(fRenderPaint, shown.plugTop, alpha);
		fRenderPaint->SetDrawingMode(B_OP_COPY);
		fRenderPaint->Sync();
		return;
	}
	const RollPosition roll = CreditsRoll(static_cast<float>(frame + 1), fRollFrames, fRollTravel, fRollEase);
	// (the roll in whole pixels and the rest of one in 256ths: the text is drawn at whole pixels on black, where every line moves as the others do, and then
	// laid over the picture that rest higher)
	const int32 fine = static_cast<int32>(roll.offset * 256.0f + 0.5f);
	const float top = height - (fine >> 8);
	const int width = fRenderBitmap->Bounds().IntegerWidth() + 1;
	if (!fRollLayer || fRollLayer->Bounds().IntegerWidth() + 1 != width || fRollLayer->Bounds().IntegerHeight() != static_cast<int>(height)) {
		fRollLayer.reset(new BBitmap(BRect(0, 0, width - 1, height), B_RGB32, true));
		fRollPaint = new BView(fRollLayer->Bounds(), "roll", B_FOLLOW_NONE, B_WILL_DRAW);
		fRollLayer->AddChild(fRollPaint);
	}
	if (!fRollLayer->IsValid() || !fRollLayer->Lock())
		return;
	fRollPaint->SetDrawingMode(B_OP_COPY);
	fRollPaint->SetHighColor(0, 0, 0);
	fRollPaint->SetLowColor(0, 0, 0);
	fRollPaint->FillRect(fRollPaint->Bounds());
	fRollPaint->SetDrawingMode(B_OP_ALPHA);
	fRollPaint->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
	for (const CreditRow& row : fCreditRows) {
		const float y = top + row.y;
		const float size = fCreditFonts[row.font].Size();
		if (y < -size || y > height + 1 + size)
			continue;
		fRollPaint->SetFont(&fCreditFonts[row.font]);
		fRollPaint->SetHighColor(row.color.r, row.color.g, row.color.b, 255);
		fRollPaint->DrawString(row.text.c_str(), BPoint(row.x, y));
	}
	if (top + fRollTop < height + 1)
		_DrawPlug(fRollPaint, top + fRollTop, 255);
	fRollPaint->Sync();
	BlendShifted(static_cast<uint8*>(fRenderBitmap->Bits()), fRenderBitmap->BytesPerRow(), static_cast<const uint8*>(fRollLayer->Bits()),
		fRollLayer->BytesPerRow(), width, static_cast<int>(height), fine & 255);
	fRollLayer->Unlock();
}


void
FlowView::_PreparePlug(float base)
{
	const int size = static_cast<int>(base * 3.6f);
	fPlugFont = *be_bold_font;
	fPlugFont.SetSize(base * 1.2f);
	fPlugSmallFont = *be_plain_font;
	fPlugSmallFont.SetSize(base);
	fPlugGap = base * 0.6f;
	fKnot.reset();
	fKnotFaded.reset();
	size_t length = 0;
	const void* data = be_app->AppResources()->LoadResource(B_VECTOR_ICON_TYPE, "sen-knot", &length);
	if (data != NULL) {
		std::unique_ptr<BBitmap> knot(new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32));
		if (knot->InitCheck() == B_OK && BIconUtils::GetVectorIcon(static_cast<const uint8*>(data), length, knot.get()) == B_OK) {
			fKnot = std::move(knot);
			fKnotFaded.reset(new BBitmap(fKnot->Bounds(), B_RGBA32));
		}
	}
	fPlugHeight = (fKnot ? size + fPlugGap : 0) + fPlugFont.Size() * 1.4f + 2 * fPlugSmallFont.Size() * 1.5f;
}


/** (the render bitmap is locked, and the drawing mode is the one for text with alpha) */
void
FlowView::_DrawPlug(BView* paint, float top, uint8 alpha)
{
	const float width = fRenderBitmap->Bounds().Width() + 1;
	float y = top;
	if (fKnot) {
		// (the knot fades as the text does: its own alpha is scaled, a copy for this frame)
		const uint8* from = static_cast<const uint8*>(fKnot->Bits());
		uint8* to = static_cast<uint8*>(fKnotFaded->Bits());
		for (int32 i = 0; i + 3 < fKnot->BitsLength(); i += 4) {
			to[i] = from[i];
			to[i + 1] = from[i + 1];
			to[i + 2] = from[i + 2];
			to[i + 3] = static_cast<uint8>(from[i + 3] * alpha / 255);
		}
		const float size = fKnot->Bounds().Width() + 1;
		paint->DrawBitmap(fKnotFaded.get(), BPoint((width - size) / 2, y));
		paint->Sync();
		y += size + fPlugGap;
	}
	// the name, the claim and the address in the colours of SEN: Wild Sand, Blue and Scooter
	const auto line = [&](const BFont& font, const char* text, Rgb color, float leading) {
		y += font.Size() * leading;
		paint->SetFont(&font);
		paint->SetHighColor(color.r, color.g, color.b, alpha);
		paint->DrawString(text, BPoint((width - font.StringWidth(text)) / 2, y));
	};
	line(fPlugFont, "Made with SEN", {0xf4, 0xf4, 0xf4}, 1.1f);
	line(fPlugSmallFont, "a /home for your thoughts", {0x78, 0xb4, 0xff}, 1.6f);
	line(fPlugSmallFont, "https://sen-labs.org", {0x2e, 0xbf, 0xd4}, 1.5f);
}


/** the frame as it is, with its text, as a PNG file (a copy with a view of its own: the picture of the window has none) */
bool
FlowView::_SavePicture(const char* path)
{
	if (fBitmap == NULL)
		return false;
	BFile file(path, B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	BBitmap copy(fBitmap->Bounds(), B_RGB32, true);
	if (file.InitCheck() != B_OK || !copy.IsValid())
		return false;
	memcpy(copy.Bits(), fBitmap->Bits(), std::min(copy.BitsLength(), fBitmap->BitsLength()));
	BView* paint = new BView(copy.Bounds(), "dump", B_FOLLOW_NONE, B_WILL_DRAW);
	copy.AddChild(paint);
	if (copy.Lock()) {
		_DrawText(paint);
		paint->Sync();
		copy.Unlock();
	}
	BBitmapStream stream(&copy);
	const status_t result = BTranslatorRoster::Default()->Translate(&stream, NULL, NULL, &file, B_PNG_FORMAT);
	BBitmap* back = NULL;
	stream.DetachBitmap(&back);	// (it is the copy on the stack: it stays)
	return result == B_OK;
}


/** S: a picture of what is on the screen, in a file on the Desktop that is named by the time */
void
FlowView::_Screenshot()
{
	BPath desktop;
	if (find_directory(B_DESKTOP_DIRECTORY, &desktop) != B_OK) {
		_Hint("Couldn't save screenshot: no Desktop folder found", 3.0f);
		return;
	}
	const time_t now = time(NULL);
	struct tm local;
	localtime_r(&now, &local);
	char name[64];
	strftime(name, sizeof(name), "SEN Flow %Y-%m-%d %H.%M.%S.png", &local);
	BPath path(desktop.Path(), name);
	if (_SavePicture(path.Path()))
		_Hint(std::string("Screenshot saved to Desktop: ") + name, 3.0f);
	else
		_Hint("Couldn't save the screenshot", 3.0f);
}

}	// namespace flow
}	// namespace sen
