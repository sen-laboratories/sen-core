/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowView.h"

#include "FlowRaster.h"

#include <Application.h>
#include <Bitmap.h>
#include <BitmapStream.h>
#include <File.h>
#include <Font.h>
#include <String.h>
#include <Message.h>
#include <MessageQueue.h>
#include <MessageRunner.h>
#include <MimeType.h>
#include <Messenger.h>
#include <TranslatorRoster.h>
#include <TranslatorFormats.h>
#include <Window.h>

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <algorithm>
#include <cmath>
#include <set>

#include <sen/Sen.h>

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
	fPixel(1),
	fInfo(options.info),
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
	if (options.scale > 0) {
		// --scale 2 or 4: the pixels of the picture are that large; 0.5 and 0.25 say the same as a part of the window
		const float asked = options.scale >= 1 ? options.scale : 1.0f / options.scale;
		fPixel = std::max(1, std::min(16, static_cast<int>(std::lround(asked))));
	}
	fInfoParts[0] = fInfoParts[1] = fInfoParts[2] = 0;
	fMessage = "Reading the objects" B_UTF8_ELLIPSIS;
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
	delete fBitmap;
}


void
FlowView::SetGraph(const graph::Graph& graph, const std::map<std::string, entry_ref>& files)
{
	fSnapshot = Snapshot(graph);
	if (fOptions.stats)
		fprintf(stderr, "flow: graph with %d nodes (%d in the snapshot), %d files\n", static_cast<int>(graph.Nodes().size()), fSnapshot.Count(), static_cast<int>(files.size()));
	fFiles = files;
	fPictures.SetFiles(files);
	uint32_t seed = fOptions.seed;
	if (seed == 0)
		seed = static_cast<uint32_t>(system_time() & 0x7fffffff) | 1;
	fScene.reset(new Scene(&fSnapshot, seed));
	fScene->SetTheme(fOptions.theme);
	fComposer.SetTheme(fOptions.theme);
	fLabelAlpha.clear();
	fMessage = fSnapshot.Count() == 0 ? "There are no objects with relations to fly through." : "";
	fLook = fLookFrom = ThemeAt(fOptions.theme);
	fBlend = 1.0f;
	_ShowThemes(7.0f);		// (the themes that there are, the one that plays in white: they can be changed with T)
	fLast = 0;
	Invalidate();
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
	if (fOptions.sound)
		fSound.Start(fOptions.theme);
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
	// The picture is the size of the view divided by the size of a pixel (rounded up, so that it covers the view). At 1 it is exactly the size of the view: it is drawn as it is
	// and only where it changed. A larger pixel is enlarged by the server with whole pixels (no bilinear scaler: app_server crashed in it, see sento/docs/haiku-issues.md).
	const int pixel = fOptions.dump.empty() ? fPixel : 1;
	const int width = std::max(16, (bounds.IntegerWidth() + pixel) / pixel);
	const int height = std::max(16, (bounds.IntegerHeight() + pixel) / pixel);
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
			if (fAllDirty || fBitmap == NULL || fPixel != 1 || fBitmap->Bounds().IntegerWidth() != Bounds().IntegerWidth()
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
	const float raw = fLast == 0 ? 0.0f : std::min(0.25f, static_cast<float>(start - fLast) / 1000000.0f);
	fLast = start;
	if (raw > 0)
		fFrameTime = fFrameTime <= 0 ? raw : fFrameTime + (raw - fFrameTime) * 0.08f;
	const float seconds = raw > 0 ? fFrameTime : 0.0f;

	std::vector<FocusEvent> events;
	fScene->Step(seconds, &events);

	// the music: what passed the focal band, and the notes that are due
	if (fOptions.sound) {
		std::vector<NoteEvent> notes;
		fClock += seconds;
		fComposer.Compose(events, fSnapshot, fClock, &notes);
		fNotes += static_cast<int>(notes.size());
		fSound.Play(notes);
		fSound.Tick();
		if (!fStatusShown && fSound.Ready()) {
			fStatusShown = true;
			if (fOptions.stats)
				fprintf(stderr, "flow: sound: %s\n", fSound.Status().c_str());
			if (!fSound.Working())
				_Hint("No sound: " + fSound.Status(), 9);
			else
				_Hint(fSound.Status(), 4);
		}
	}

	const float width = fBitmap->Bounds().Width() + 1, height = fBitmap->Bounds().Height() + 1;
	std::vector<Projected> nodes;
	std::vector<EdgeLine> lines;
	fScene->Project(width, height, &nodes, &lines);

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
	fFocused = -1;
	float best = 0.3f;
	for (const Projected& node : nodes) {
		const Item& item = fSnapshot.At(node.item);
		Picture picture;
		bool has = false;
		if (node.radius >= 5 && node.alpha > 0.05f) {
			fPictures.Want(node.item, item.id);
			has = fPictures.Get(node.item, &picture);
		}
		DrawNode(canvas, node, item.layer, theme, has ? &picture : NULL);
		if (node.focus > best && node.alpha > 0.5f) {
			best = node.focus;
			fFocused = node.item;
		}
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
	const float sx = fPixel > 1 ? static_cast<float>(fPixel) : width / (fBitmap->Bounds().Width() + 1);
	const float sy = fPixel > 1 ? static_cast<float>(fPixel) : height / (fBitmap->Bounds().Height() + 1);
	const BFont& name = fFonts[TextOp::kName];
	const BFont& kind = fFonts[TextOp::kKind];
	const float lineHeight = fNameHeight.ascent + fNameHeight.descent;
	const float margin = 0.09f * std::min(width, height);
	struct Candidate {
		const Projected*	node;
		float				target;		// 0..1, what the position and the focus ask for
		float				current;
		BRect				area;
		float				x, y;
		std::string			text, type;
	};
	std::vector<Candidate> candidates;
	std::set<int> present;
	for (const Projected& node : nodes) {
		present.insert(node.item);
		const auto known = fLabelAlpha.find(node.item);
		const float current = known == fLabelAlpha.end() ? 0.0f : known->second;
		if (node.focus <= 0.2f && current <= 0.01f)
			continue;
		const Item& item = fSnapshot.At(node.item);
		Candidate c;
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
		const float inFocus = std::min(1.0f, std::max(0.0f, (node.focus - 0.2f) / 0.5f));
		c.target = inFocus * node.alpha * (edge * edge * (3 - 2 * edge));
		candidates.push_back(c);
	}
	// the ones that are visible already keep their place, then the best in focus; a name never lies over another (at most three that are asked for)
	std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
		const float ka = a.current > 0.1f ? 2.0f + a.current : a.target, kb = b.current > 0.1f ? 2.0f + b.current : b.target;
		return ka > kb;
	});
	std::vector<BRect> placed;
	int asked = 0;
	for (Candidate& c : candidates) {
		bool free = true;
		for (const BRect& other : placed)
			free = free && !c.area.Intersects(other);
		if (!free || asked >= 3)
			c.target = 0;
		else if (c.target > 0.02f)
			asked++;
		if (free && (c.current > 0.02f || c.target > 0.02f))
			placed.push_back(c.area);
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
		const float tau = c.target > c.current ? 0.35f : 0.9f;
		const float alpha = c.current + (c.target - c.current) * (1.0f - std::exp(-dt / tau));
		if (alpha < 0.01f && c.target <= 0.0f) {
			fLabelAlpha.erase(c.node->item);
			continue;
		}
		fLabelAlpha[c.node->item] = alpha;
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
		const float gap = fFonts[TextOp::kBar].StringWidth("MMMM");
		float widths[kThemeCount], total = 0;
		for (int i = 0; i < kThemeCount; i++) {
			widths[i] = fFonts[i == fScene->ThemeIndex() ? TextOp::kBarSelected : TextOp::kBar].StringWidth(ThemeAt(i).name);
			total += widths[i] + (i > 0 ? gap : 0);
		}
		float x = (width - total) / 2;
		for (int i = 0; i < kThemeCount; i++) {
			const bool selected = i == fScene->ThemeIndex();
			TextOp op;
			op.text = ThemeAt(i).name;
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
		target->SetHighColor(op.color.r, op.color.g, op.color.b, op.alpha);
		target->DrawString(op.text.c_str(), BPoint(op.x, op.y));
	}
	target->SetDrawingMode(B_OP_COPY);
}


/** the line of the themes is shown for a while (it also says what T does) */
void
FlowView::_ShowThemes(float seconds)
{
	fBarFrom = system_time();
	fBarUntil = fBarFrom + static_cast<bigtime_t>(seconds * 1000000.0f);
}


/**
 * A large window may be more than a machine can draw 30 times a second with software rendering: the picture is then made smaller (down to 40 %) and stretched into the window,
 * and made larger again when there is time to spare. The text stays sharp, it is drawn by the view in the resolution of the screen.
 */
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
			// Larger pixels: the whole picture, enlarged with whole pixels (no filter: app_server crashed in its bilinear scaler with parts of a scaled bitmap, see
			// sento/docs/haiku-issues.md); the picture is not smaller than the view, so the part that is too much falls outside of it.
			const BRect to = fPixel > 1 ? BRect(0, 0, (bitmap.IntegerWidth() + 1) * fPixel - 1, (bitmap.IntegerHeight() + 1) * fPixel - 1) : view;
			DrawBitmap(fBitmap, bitmap, to);
		}
		_DrawText(this);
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
			if (fScene) {
				fScene->SetTheme(fScene->ThemeIndex() + 1);
				fComposer.SetTheme(fScene->ThemeIndex());
				fSound.ApplyTheme(fScene->ThemeIndex());
				fComposer.Restart();		// (the bass of the new theme comes in at once, the old one rings out)
				fLookFrom = fLook;			// (the colours go over from what they are now)
				fBlend = 0;
				_ShowThemes(4.0f);
			}
			break;
		case 's':
		case 'S':
			_SetPixel(fPixel >= 16 ? 1 : fPixel * 2);		// 1, 2, 4, 8, 16 and round again
			break;
		case '+':
		case '=':
			_SetPixel(std::min(16, fPixel * 2));
			break;
		case '-':
			_SetPixel(std::max(1, fPixel / 2));
			break;
		case '1':
		case '2':
		case '4':
		case '8':
			_SetPixel(bytes[0] - '0');
			break;
		case 'i':
		case 'I':
			fInfo = !fInfo;
			fInfoSince = 0;
			fInfoLines[0] = fInfoLines[1] = fInfoLines[2] = "";
			break;
		case 'm':
		case 'M':
			fSound.SetMuted(!fSound.Muted());
			if (!fSound.Muted())
				fComposer.Restart();
			_Hint(fSound.Muted() ? "Sound off" : (fSound.Working() || !fSound.Ready() ? "Sound on" : "Sound on, but there is no synthesiser"), 2.5f);
			break;
		case 'f':
		case 'F':
		case B_ESCAPE:
			if (Window() != NULL)
				Window()->PostMessage(kFlowFullScreen);
			break;
		case B_ENTER:
			_OpenFocused();
			break;
		default:
			BView::KeyDown(bytes, numBytes);
	}
}


/** the size of the pixels of the picture (1, 2, 4): a larger one is cheaper to make and looks coarser; the picture is made again at once */
void
FlowView::_SetPixel(int pixel)
{
	if (pixel == fPixel)
		return;
	fPixel = pixel;
	fBitmapDirty = true;
	fBitmapMade = 0;
	fAllDirty = true;
	char text[64];
	snprintf(text, sizeof(text), "Pixels %d" "\xc3\x97", pixel);
	_Hint(text, 2.5f);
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
	snprintf(text, sizeof(text), "%.0f fps   %.1f ms a frame, %.1f ms of it drawn by the server", frames / seconds, fInfoWork / 1000.0 / frames, fInfoDraw / 1000.0 / frames);
	fInfoLines[0] = text;
	snprintf(text, sizeof(text), "backdrop %.1f, nodes %.1f, text %.1f ms", fInfoParts[0] / 1000.0 / frames, fInfoParts[1] / 1000.0 / frames, fInfoParts[2] / 1000.0 / frames);
	fInfoLines[1] = text;
	snprintf(text, sizeof(text), "picture %d" "\xc3\x97" "%d, pixels %d" "\xc3\x97" ", view %d" "\xc3\x97" "%d, %d nodes, %d lines", width, height, fPixel,
		static_cast<int>(Bounds().Width()) + 1, static_cast<int>(Bounds().Height()) + 1, nodes, lines);
	fInfoLines[2] = text;
	fInfoSince = now;
	fInfoFrames = 0;
	fInfoWork = fInfoDraw = 0;
	fInfoParts[0] = fInfoParts[1] = fInfoParts[2] = 0;
}


/** the node in focus is opened as the file manager opens it (Akita opens an object with the program of its type) */
void
FlowView::_OpenFocused()
{
	if (fFocused < 0 || fFocused >= fSnapshot.Count())
		return;
	const auto found = fFiles.find(fSnapshot.At(fFocused).id);
	if (found == fFiles.end())
		return;
	BMessage open(B_REFS_RECEIVED);
	open.AddRef("refs", &found->second);
	BMessenger("application/x-vnd.Be-TRAK").SendMessage(&open);
}


/** a picture of the frame (a test: no screenshot is needed, and the screen blanker does not matter) */
void
FlowView::_Dump()
{
	if (fBitmap == NULL)
		return;
	char name[1024];
	snprintf(name, sizeof(name), "%s-%03d.png", fOptions.dump.c_str(), fDumped);
	BFile file(name, B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	// (a copy with a view of its own, to put the text over the picture: the picture of the window has none)
	BBitmap copy(fBitmap->Bounds(), B_RGB32, true);
	if (file.InitCheck() == B_OK && copy.IsValid()) {
		memcpy(copy.Bits(), fBitmap->Bits(), std::min(copy.BitsLength(), fBitmap->BitsLength()));
		BView* paint = new BView(copy.Bounds(), "dump", B_FOLLOW_NONE, B_WILL_DRAW);
		copy.AddChild(paint);
		if (copy.Lock()) {
			_DrawText(paint);
			paint->Sync();
			copy.Unlock();
		}
		BBitmapStream stream(&copy);
		BTranslatorRoster::Default()->Translate(&stream, NULL, NULL, &file, B_PNG_FORMAT);
		BBitmap* back = NULL;
		stream.DetachBitmap(&back);	// (it is the copy on the stack: it stays)
	}
	if (++fDumped >= fOptions.dumpCount && fOptions.dumpCount > 0)
		be_app->PostMessage(B_QUIT_REQUESTED);
}

}	// namespace flow
}	// namespace sen
