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
		fComposer.Compose(events, fSnapshot, fScene->Time(), &notes);
		fNotes += static_cast<int>(notes.size());
		fSound.Play(notes);
		fSound.Tick();
		if (!fStatusShown && fSound.Ready()) {
			fStatusShown = true;
			if (fOptions.stats)
				fprintf(stderr, "flow: sound: %s\n", fSound.Status().c_str());
			if (!fSound.Working())
				_Hint("No sound: " + fSound.Status(), 9);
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
	_Labels(nodes);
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
FlowView::_Labels(const std::vector<Projected>& nodes)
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
	// the best in focus first; a name that would lie over one that is drawn is left out (at most three at a time)
	std::vector<const Projected*> order;
	for (const Projected& node : nodes) {
		if (node.focus > 0.25f && node.alpha > 0.05f)
			order.push_back(&node);
	}
	std::sort(order.begin(), order.end(), [](const Projected* a, const Projected* b) { return a->focus * a->alpha > b->focus * b->alpha; });
	std::vector<BRect> placed;
	for (const Projected* shown : order) {
		if (placed.size() >= 3)
			break;
		const Projected& node = *shown;
		const float alpha = std::min(1.0f, std::max(0.0f, (node.focus - 0.2f) / 0.5f)) * node.alpha;
		if (alpha < 0.03f)
			continue;
		const Item& item = fSnapshot.At(node.item);
		const std::string text = graph::ShownName(item.label);
		const std::string type = _TypeName(item.type);
		const float lineHeight = nameHeight.ascent + nameHeight.descent;
		const float y = node.y + std::max(node.radius, 4.0f) + 8 + nameHeight.ascent;
		const float width = std::max(name.StringWidth(text.c_str()), type.empty() ? 0.0f : kind.StringWidth(type.c_str()));
		const BRect area(node.x - width / 2 - 6, y - nameHeight.ascent - 4, node.x + width / 2 + 6, y + lineHeight * 2 + 6);
		bool free = true;
		for (const BRect& other : placed)
			free = free && !area.Intersects(other);
		if (!free)
			continue;
		placed.push_back(area);
		fOffscreen->SetFont(&name);
		fOffscreen->SetHighColor(232, 240, 242, static_cast<uint8>(255 * alpha));
		fOffscreen->DrawString(text.c_str(), BPoint(node.x - name.StringWidth(text.c_str()) / 2, y));
		if (!type.empty()) {
			fOffscreen->SetFont(&kind);
			fOffscreen->SetHighColor(theme.accentSoft.r, theme.accentSoft.g, theme.accentSoft.b, static_cast<uint8>(220 * alpha));
			fOffscreen->DrawString(type.c_str(), BPoint(node.x - kind.StringWidth(type.c_str()) / 2, y + lineHeight + 2));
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
				_Hint(SoundThemeAt(fScene->ThemeIndex()).name, 2.5f);
			}
			break;
		case 'm':
		case 'M':
			fSound.SetMuted(!fSound.Muted());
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
