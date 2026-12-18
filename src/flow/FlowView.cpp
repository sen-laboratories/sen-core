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
	fStatusShown(false),
	fClock(0),
	fHintUntil(0),
	fNotes(0),
	fBackdropTheme(-1),
	fOffscreen(NULL),
	fRunner(NULL),
	fLast(0),
	fFocused(-1),
	fDumped(0),
	fNextDump(options.dumpEvery),
	fStatsSince(0),
	fStatsFrames(0),
	fStatsWork(0),
	fStatsWorst(0)
{
	fStatsParts[0] = fStatsParts[1] = fStatsParts[2] = 0;
	SetViewColor(B_TRANSPARENT_COLOR);
	SetExplicitMinSize(BSize(320, 200));
	SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));	// (the window can be made larger and smaller, as the graph can)
	SetExplicitPreferredSize(BSize(960, 560));
	const Theme& theme = ThemeAt(options.theme);
	fMessage = "Reading the objects" B_UTF8_ELLIPSIS;
	(void) theme;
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
	_NewBitmap();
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
	_NewBitmap();
}


void
FlowView::_NewBitmap()
{
	const BRect bounds = Bounds();
	if (bounds.Width() < 16 || bounds.Height() < 16)
		return;
	if (fBitmap != NULL && fBitmap->Bounds().IntegerWidth() == bounds.IntegerWidth() && fBitmap->Bounds().IntegerHeight() == bounds.IntegerHeight())
		return;
	delete fBitmap;	// (its view goes with it)
	fBitmap = new BBitmap(BRect(0, 0, bounds.IntegerWidth(), bounds.IntegerHeight()), B_RGB32, true);
	if (!fBitmap->IsValid()) {
		delete fBitmap;
		fBitmap = NULL;
		fOffscreen = NULL;
		return;
	}
	fBackdropTheme = -1;
	fOffscreen = new BView(fBitmap->Bounds(), "flow offscreen", B_FOLLOW_NONE, B_WILL_DRAW);
	fBitmap->AddChild(fOffscreen);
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
			Invalidate();
			if (Window() != NULL)
				Window()->UpdateIfNeeded();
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
	if (fBitmap == NULL || !fScene)
		return;
	const bigtime_t start = system_time();
	const float seconds = fLast == 0 ? 0.0f : static_cast<float>(start - fLast) / 1000000.0f;
	fLast = start;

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
	const Theme& theme = ThemeAt(fScene->ThemeIndex());

	fBitmap->Lock();
	// the backdrop does not change: it is made once for a theme and a size, then copied
	const bigtime_t partStart = system_time();
	const size_t rowBytes = static_cast<size_t>(canvas.width) * 4;
	if (fBackdropTheme != fScene->ThemeIndex() || fBackdrop.size() != rowBytes * canvas.height) {
		Canvas own;
		fBackdrop.assign(rowBytes * canvas.height, 0);
		own.bits = fBackdrop.data();
		own.width = canvas.width;
		own.height = canvas.height;
		own.stride = static_cast<int>(rowBytes);
		DrawBackdrop(own, theme);
		fBackdropTheme = fScene->ThemeIndex();
	}
	for (int y = 0; y < canvas.height; y++)
		memcpy(canvas.bits + static_cast<size_t>(y) * canvas.stride, fBackdrop.data() + y * rowBytes, rowBytes);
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
	_Labels(nodes, seconds);
	fBitmap->Unlock();
	fStatsParts[0] += partNodes - partStart;
	fStatsParts[1] += partLabels - partNodes;
	fStatsParts[2] += system_time() - partLabels;

	// the time that a frame takes, for the tests
	const bigtime_t work = system_time() - start;
	fStatsFrames++;
	fStatsWork += work;
	fStatsWorst = std::max(fStatsWorst, work);
	if (fStatsSince == 0)
		fStatsSince = start;
	if (fOptions.stats && start - fStatsSince >= 5000000) {
		printf("flow: %d frames in %.1f s, %.1f ms a frame at the average (backdrop %.1f, nodes %.1f, labels %.1f), %.1f ms at the most, %d nodes, %d lines, %d notes\n", fStatsFrames,
			(start - fStatsSince) / 1e6, fStatsWork / 1000.0 / fStatsFrames, fStatsParts[0] / 1000.0 / fStatsFrames, fStatsParts[1] / 1000.0 / fStatsFrames,
			fStatsParts[2] / 1000.0 / fStatsFrames, fStatsWorst / 1000.0, static_cast<int>(nodes.size()), static_cast<int>(lines.size()), fNotes);
		fflush(stdout);
		fStatsSince = start;
		fStatsFrames = 0;
		fStatsWork = fStatsWorst = 0;
		fNotes = 0;
		fStatsParts[0] = fStatsParts[1] = fStatsParts[2] = 0;
	}
	if (!fOptions.dump.empty() && fScene->Time() >= fNextDump) {
		_Dump();
		fNextDump += fOptions.dumpEvery;
	}
}


/** the names of the nodes in the focal band fade in: the name, and what kind of thing it is */
void
FlowView::_Labels(const std::vector<Projected>& nodes, float seconds)
{
	if (fOffscreen == NULL)
		return;
	const Theme& theme = ThemeAt(fScene->ThemeIndex());
	fOffscreen->Sync();	// (what was written into the pixels is there before the text is drawn over it)
	fOffscreen->SetDrawingMode(B_OP_ALPHA);
	fOffscreen->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
	BFont name(be_plain_font), kind(be_plain_font);
	name.SetSize(be_plain_font->Size() * 1.15f);
	name.SetFace(B_BOLD_FACE);
	kind.SetSize(be_plain_font->Size() * 0.95f);
	font_height nameHeight;
	name.GetHeight(&nameHeight);
	// Which names are shown is decided with some stickiness, and how visible one is changes smoothly: a name fades in when its node comes into the focal band,
	// and dissolves when the node leaves it, goes to the edge or is crowded out by another; nothing appears or disappears from one frame to the next.
	const float width = fBitmap->Bounds().Width() + 1, height = fBitmap->Bounds().Height() + 1;
	const float lineHeight = nameHeight.ascent + nameHeight.descent;
	const float margin = 0.09f * std::min(width, height);
	struct Candidate {
		const Projected*	node;
		float				target;		// 0..1, what the position and the focus ask for
		float				current;
		BRect				area;
		float				y;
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
		c.y = node.y + std::max(node.radius, 4.0f) + 8 + nameHeight.ascent;
		const float w = std::max(name.StringWidth(c.text.c_str()), c.type.empty() ? 0.0f : kind.StringWidth(c.type.c_str()));
		c.area = BRect(node.x - w / 2 - 6, c.y - nameHeight.ascent - 4, node.x + w / 2 + 6, c.y + lineHeight * 2 + 6);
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
		if (free && c.current > 0.02f)
			placed.push_back(c.area);
		else if (free && c.target > 0.02f)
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
	std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.current < b.current; });
	for (Candidate& c : candidates) {
		const float tau = c.target > c.current ? 0.35f : 0.9f;
		float alpha = c.current + (c.target - c.current) * (1.0f - std::exp(-dt / tau));
		if (alpha < 0.01f && c.target <= 0.0f) {
			fLabelAlpha.erase(c.node->item);
			continue;
		}
		fLabelAlpha[c.node->item] = alpha;
		if (alpha < 0.02f)
			continue;
		const Projected& node = *c.node;
		fOffscreen->SetFont(&name);
		fOffscreen->SetHighColor(232, 240, 242, static_cast<uint8>(255 * alpha));
		fOffscreen->DrawString(c.text.c_str(), BPoint(node.x - name.StringWidth(c.text.c_str()) / 2, c.y));
		if (!c.type.empty()) {
			fOffscreen->SetFont(&kind);
			fOffscreen->SetHighColor(theme.accentSoft.r, theme.accentSoft.g, theme.accentSoft.b, static_cast<uint8>(220 * alpha));
			fOffscreen->DrawString(c.type.c_str(), BPoint(node.x - kind.StringWidth(c.type.c_str()) / 2, c.y + lineHeight + 2));
		}
	}
	// what a key did, at the bottom, and fading out
	const bigtime_t left = fHintUntil - system_time();
	if (left > 0 && !fHint.empty()) {
		const float alpha = std::min(1.0f, static_cast<float>(left) / 600000.0f);
		BFont hint(be_plain_font);
		hint.SetSize(be_plain_font->Size() * 1.1f);
		font_height hintHeight;
		hint.GetHeight(&hintHeight);
		fOffscreen->SetFont(&hint);
		fOffscreen->SetHighColor(200, 220, 224, static_cast<uint8>(200 * alpha));
		std::string shown = fHint;
		const float room = fBitmap->Bounds().Width() - 40;
		if (hint.StringWidth(shown.c_str()) > room) {
			BString truncated(shown.c_str());
			hint.TruncateString(&truncated, B_TRUNCATE_END, room);
			shown = truncated.String();
		}
		fOffscreen->DrawString(shown.c_str(), BPoint((fBitmap->Bounds().Width() - hint.StringWidth(shown.c_str())) / 2, fBitmap->Bounds().Height() - 28 - hintHeight.descent));
	}
	fOffscreen->Sync();
}


void
FlowView::_Hint(const std::string& text, float seconds)
{
	fHint = text;
	fHintUntil = system_time() + static_cast<bigtime_t>(seconds * 1000000.0f);
}


void
FlowView::Draw(BRect)
{
	if (fOptions.stats)
		fprintf(stderr, "flow: draw, message '%s' bitmap %p\n", fMessage.c_str(), (void*) fBitmap);
	if (fBitmap != NULL && fScene && fMessage.empty()) {
		DrawBitmap(fBitmap, BPoint(0, 0));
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
				_Hint(SoundThemeAt(fScene->ThemeIndex()).name, 2.5f);
			}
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
	BBitmap copy(fBitmap->Bounds(), B_RGB32);
	if (file.InitCheck() == B_OK && copy.IsValid()) {
		memcpy(copy.Bits(), fBitmap->Bits(), std::min(copy.BitsLength(), fBitmap->BitsLength()));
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
