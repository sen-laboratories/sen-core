/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "MetadataWindow.h"

#include <AppFileInfo.h>
#include <Application.h>
#include <Button.h>
#include <ControlLook.h>
#include <File.h>
#include <IconUtils.h>
#include <LayoutBuilder.h>
#include <NodeInfo.h>
#include <SpaceLayoutItem.h>
#include <StatusBar.h>
#include <TextView.h>
#include <TranslationUtils.h>

#include <algorithm>
#include <map>

#include <sen/Sen.h>
#include <sen/Sensei.h>
#include <sen/SenAccess.h>
#include <sen/SenContexts.h>
#include <sen/SenProvenance.h>
#include <sen/SenTrash.h>

#include <spdlog/spdlog.h>

#include "../config/SenConfigHandler.h"
#include "../relations/QueryUtil.h"
#include "../relations/RelationHandler.h"
#include "../server/Enrichment.h"
#include "../server/LookupQuestion.h"

namespace sen {
namespace ui {

static const uint32 kChecked = 'MWcd';
static const uint32 kEnrich = 'MWen';
static const uint32 kIgnore = 'MWig';
static const uint32 kClose = 'MWcl';
static const uint32 kActivate = 'MWac';		// (from SenUi: one window of a kind)

/** with more files than this the window says that it may take a while */
static const size_t kManyFiles = 100;
/** more files of a type than this go in several requests: the progress shows, and Stop takes effect */
static const size_t kBatchSize = 50;
/** the height of the picture on the stripe, as of the logo in the About window */
static const float kLogoSize = 128;


/** The picture of SENricherr (a resource of the program), scaled to the height that the stripe shows it in; NULL if there is none. */
static BBitmap*
Logo()
{
	BBitmap* logo = BTranslationUtils::GetBitmap("senricherr-logo");
	BBitmap* scaled = sen::ScaleDown(logo, kLogoSize);
	delete logo;
	return scaled;
}


/** The icon of a plugin, as large as the picture of SENricherr; NULL if it has none of its own. */
static BBitmap*
IconOfPlugin(const entry_ref& plugin)
{
	BFile file(&plugin, B_READ_ONLY);
	BAppFileInfo info(&file);
	uint8* data = NULL;
	size_t size = 0;
	if (file.InitCheck() != B_OK || info.InitCheck() != B_OK || info.GetIcon(&data, &size) != B_OK)
		return NULL;
	BBitmap* icon = new BBitmap(BRect(0, 0, kLogoSize - 1, kLogoSize - 1), B_RGBA32);
	if (BIconUtils::GetVectorIcon(data, size, icon) != B_OK) {
		delete icon;
		icon = NULL;
	}
	delete[] data;
	return icon;
}


/** the names of files for a tool tip, a line each, not all of very many */
static void
ListNames(BString& text, const char* heading, const std::vector<BString>& names)
{
	if (names.empty())
		return;
	if (!text.IsEmpty())
		text << "\n\n";
	text << heading;
	const size_t listed = std::min(names.size(), static_cast<size_t>(12));
	for (size_t i = 0; i < listed; i++)
		text << "\n" << names[i];
	if (names.size() > listed)
		text << "\nand " << static_cast<int32>(names.size() - listed) << " more";
}


/** the width of the text of the window, in widths of an "M" of the plain font (the About windows have 34) */
static float
TextWidth()
{
	return ceilf(be_plain_font->StringWidth("M") * 30);
}


/** a paragraph of the window: its words are wrapped at the width of the text */
static BTextView*
Paragraph(const char* name)
{
	const BRect rect(0, 0, TextWidth(), 0);
	BTextView* view = new BTextView(rect, name, rect, B_FOLLOW_NONE, B_WILL_DRAW);
	view->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	view->SetLowUIColor(B_PANEL_BACKGROUND_COLOR);
	view->SetWordWrap(true);
	view->MakeEditable(false);
	view->MakeSelectable(false);
	view->SetExplicitAlignment(BAlignment(B_ALIGN_LEFT, B_ALIGN_TOP));
	return view;
}


/** shows a text in a paragraph, which gets as high as that needs; an empty one takes no room */
static void
Say(BTextView* view, const BString& text, const BFont& font)
{
	view->SetText(text.String());
	const rgb_color color = ui_color(B_PANEL_TEXT_COLOR);
	view->SetFontAndColor(&font, B_FONT_ALL, &color);
	// (the width is that of the paragraphs, not what the view reports: that follows the text that it had before)
	view->SetTextRect(BRect(0, 0, TextWidth(), 0));
	const BSize size(TextWidth(), text.IsEmpty() ? 0 : ceilf(view->TextHeight(0, view->CountLines() - 1)));
	view->SetExplicitMinSize(size);
	view->SetExplicitMaxSize(size);
	if (text.IsEmpty() && !view->IsHidden(view))
		view->Hide();
	else if (!text.IsEmpty() && view->IsHidden(view))
		view->Show();
}


static BString
Counted(int32 count)
{
	BString text;
	text << count << (count == 1 ? " file" : " files");
	return text;
}


/** what is associated with a context; the default one is everything that SEN knows */
static status_t
MembersOf(SenConfigHandler* config, RelationHandler* relations, const std::string& context, std::vector<entry_ref>* members)
{
	if (context == sen::config::kContextDefault)
		return sen::QueryAllVolumes((BString(sen::attr::kId) << "==*").String(), members);
	entry_ref contextRef;
	status_t result = config->GetContextDir(context.c_str(), &contextRef);
	if (result == B_OK)
		result = relations->AssociatedWith(contextRef, members);
	return result;
}


typedef std::pair<dev_t, ino_t> NodeId;


/** which of the contexts in view each file is in, the current one first */
static std::map<NodeId, std::vector<std::string>>
Memberships(SenConfigHandler* config, RelationHandler* relations, const std::vector<std::string>& contexts, const std::string& current)
{
	std::vector<std::string> names;
	std::string unused;
	sen::contexts::List(&names, &unused);
	// (with the default context everything is in view: every context that there is)
	if (std::find(contexts.begin(), contexts.end(), std::string(sen::config::kContextDefault)) == contexts.end())
		names = contexts;
	std::stable_partition(names.begin(), names.end(), [&current](const std::string& name) { return name == current; });

	std::map<NodeId, std::vector<std::string>> memberships;
	for (const std::string& context : names) {
		std::vector<entry_ref> members;
		if (context == sen::config::kContextDefault || MembersOf(config, relations, context, &members) != B_OK)
			continue;
		std::set<NodeId> counted;
		for (const entry_ref& member : members) {
			node_ref id;
			if (BNode(&member).GetNodeRef(&id) == B_OK && counted.insert({id.device, id.node}).second)
				memberships[{id.device, id.node}].push_back(context);
		}
	}
	return memberships;
}


/**
 * The files of the contexts that a plugin has not described, with the type that decides the plugin and the contexts that what is made of them goes into (with @p menu the current
 * one, else those in view that the file is in, or the default one). Runs in the worker.
 */
static BMessage*
FindMissing(SenConfigHandler* config, RelationHandler* relations, std::vector<std::string> contexts, std::string current, bool menu, uint32 levels, int32 serial)
{
	BMessage* result = new BMessage(kChecked);
	result->AddInt32("serial", serial);

	// (the default context is everything that SEN knows: with it the others add nothing)
	if (std::find(contexts.begin(), contexts.end(), std::string(sen::config::kContextDefault)) != contexts.end())
		contexts.assign(1, sen::config::kContextDefault);

	std::map<NodeId, std::vector<std::string>> memberships;
	if (!menu)
		memberships = Memberships(config, relations, contexts, current);

	std::set<NodeId> seen;
	for (const std::string& context : contexts) {
		std::vector<entry_ref> members;
		const status_t found = MembersOf(config, relations, context, &members);
		if (found != B_OK) {
			spdlog::warn("metadata: could not read the context {}: {}", context, strerror(found));
			continue;
		}

		for (const entry_ref& member : members) {
			BNode node(&member);
			node_ref id;
			if (node.InitCheck() != B_OK || node.IsDirectory() || node.GetNodeRef(&id) != B_OK || !seen.insert({id.device, id.node}).second)
				continue;
			if (sen::trash::IsInTrash(member))
				continue;
			char type[B_MIME_TYPE_LENGTH] = "";
			if (BNodeInfo(&node).GetType(type) != B_OK)
				type[0] = '\0';
			BString semantic;
			if (node.ReadAttrString(sen::attr::kType, &semantic) != B_OK)
				semantic = "";
			// (classifications and relations are not described by a plugin, and the files of the ontologies are no data)
			const BString technical(type);
			if (technical.StartsWith(sen::mime::kClassificationPrefix) || semantic.StartsWith(sen::mime::kClassificationPrefix)
				|| technical.StartsWith("relation/") || semantic.StartsWith("relation/")
				|| technical.ICompare(sen::mime::kOntology) == 0)
				continue;
			BString rights;
			node.ReadAttrString(sen::access::kAttribute, &rights);
			if (!sen::access::Allowed(levels, sen::access::Parse(rights.String())))
				continue;
			// (an entity says what it is by its file type, anything else by the semantic type; without either nothing has described it)
			const bool identified = !semantic.IsEmpty() || technical.StartsWith(sen::mime::kEntityPrefix);
			if (identified && sen::provenance::HasMetadataOfAPlugin(node))
				continue;
			BMessage file;
			file.AddRef("ref", &member);
			file.AddString("type", semantic.IsEmpty() ? technical : semantic);
			if (menu) {
				file.AddString("context", current.c_str());
			} else {
				for (const std::string& of : memberships[{id.device, id.node}])
					file.AddString("context", of.c_str());
				if (!file.HasString("context"))
					file.AddString("context", sen::config::kContextDefault);
			}
			result->AddMessage("file", &file);
		}
	}
	return result;
}


MetadataWindow::MetadataWindow(SenConfigHandler* config, RelationHandler* relations, const BMessage& request)
	:
	StripeDialog("SENricherr", Logo(), false, B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fConfig(config),
	fRelations(relations),
	fWorker(new Worker("find missing metadata")),
	fLevels(static_cast<uint32>(request.GetInt32(sen::key::kAccessLevels, sen::access::kAllLevels)))
{
	request.FindMessenger(sensei::key::kReplyTo, &fCaller);
	const char* context;
	for (int32 i = 0; request.FindString(sen::key::kContext, i, &context) == B_OK; i++)
		fContexts.push_back(context);

	// (a caller that names no context has everything in view; the menu looks at the current context, see _Check)
	if (fContexts.empty())
		fContexts.push_back(sen::config::kContextDefault);

	fStatus = Paragraph("status");
	fNote = Paragraph("note");
	fHint = Paragraph("hint");
	fBar = new BStatusBar("progress");
	// (as wide as the text: a long file name is cut short, it does not widen the window)
	fBar->SetExplicitMinSize(BSize(TextWidth(), B_SIZE_UNSET));
	fBar->SetExplicitPreferredSize(BSize(TextWidth(), B_SIZE_UNSET));
	fTally = Paragraph("tally");
	fClose = new BButton("close", "Close", new BMessage(kClose));
	fAction = new BButton("enrich", "Enrich now", new BMessage(kEnrich));
	if (fCaller.IsValid())
		fIgnore = new BButton("ignore", "Ignore", new BMessage(kIgnore));

	fAction->MakeDefault(true);

	// (the stripe dialog has the spacing and the insets of its content)
	// The message is centred in the space above the buttons, which is at least as high as the picture (the strut beside it), and the picture is centred on the same space.
	const float frame = kLogoSize + 4;
	BLayoutBuilder::Group<> builder(ContentLayout());
	builder.AddGroup(B_HORIZONTAL, 0)
		.Add(new BSpaceLayoutItem(BSize(0, frame), BSize(0, B_SIZE_UNLIMITED), BSize(0, frame), BAlignment(B_ALIGN_LEFT, B_ALIGN_TOP)))
		.AddGroup(B_VERTICAL, B_USE_DEFAULT_SPACING)
			.AddGlue()
			.Add(fStatus)
			.Add(fNote)
			.Add(fHint)
			.Add(fBar)
			.Add(fTally)
			.AddGlue()
		.End()
	.End();
	BLayoutBuilder::Group<>::GroupBuilder buttons = builder.AddGroup(B_HORIZONTAL);
	buttons.Add(fClose).AddGlue();
	if (fIgnore != NULL)
		buttons.Add(fIgnore);
	buttons.Add(fAction).End();
	Stripe()->CenterAbove(fAction->PreferredSize().height + be_control_look->DefaultItemSpacing());

	fBar->Hide();
	CenterOnScreen();
	_Check();
}


MetadataWindow::~MetadataWindow()
{
	fWorker->Finish();
}


bool
MetadataWindow::QuitRequested()
{
	// (closing is not going on)
	_Tell(false);
	return true;
}


void
MetadataWindow::MessageReceived(BMessage* message)
{
	// the server's answer to the request of a batch: the files that it found a plugin for
	if (message->IsReply()) {
		if (fState != kEnriching || fAnswered)
			return;
		fAnswered = true;
		entry_ref ref;
		for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; i++) {
			fHandled.push_back(ref);
			for (Item& item : fBatch) {
				if (item.ref == ref && !item.handled) {
					item.handled = message->FindRef("plugin", i, &item.plugin) == B_OK;
					break;
				}
			}
		}
		// (the others are skipped: no plugin enriches them)
		for (Item& item : fBatch) {
			if (item.counted || std::find(fHandled.begin(), fHandled.end(), item.ref) != fHandled.end())
				continue;
			item.counted = item.reported = true;
			fSkippedNames.push_back(item.ref.name);
			fBar->Update(1);
		}
		_UpdateTally();
		_ShowCurrent();
		_CountBatch();
		return;
	}

	switch (message->what) {
		case kActivate:
			// (another context may be current by now)
			Activate(true);
			if (fState != kEnriching)
				_Check();
			break;
		case kChecked:
			if (message->GetInt32("serial", 0) == fSerial)
				_Found(message);
			break;
		case kEnrich:
			if (fState == kFound) {
				// (from the menu, another context became current since the check: look again, what was counted is not what would be enriched)
				if (!fCaller.IsValid() && _CurrentContext() != fCurrent)
					_Check();
				else
					_Enrich();
			}
			else if (fState == kDone) {
				// (the button says Continue now)
				_Tell(true);
				Quit();
			}
			break;
		case kIgnore:
			_Tell(true);
			Quit();
			break;
		case kClose:
			if (fState == kEnriching) {
				// (Stop: what the plugin is at work on it finishes by itself)
				fStopped = true;
				for (Item& item : fBatch) {
					if (!item.counted && sen::provenance::HasMetadataOfAPlugin(item.node))
						fEnriched++;
				}
				fBatch.clear();
				_Finish();
			} else {
				_Tell(false);
				Quit();
			}
			break;

		case sensei::cmd::kResult:
		{
			if (fState != kEnriching)
				break;
			entry_ref ref;
			if (message->GetBool(sen::key::kEnrichDone, false)) {
				for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; i++)
					fEnded.push_back(ref);
				_CountBatch();
			} else if (message->FindRef("refs", &ref) == B_OK) {
				for (Item& item : fBatch) {
					if (item.ref == ref && !item.reported) {
						item.reported = true;
						_Count(item);
						BString trailing;
						trailing << static_cast<int32>(fBar->CurrentValue() + 1) << " of " << static_cast<int32>(fFiles.size());
						fBar->Update(1, NULL, trailing.String());
						_UpdateTally();
						_ShowCurrent();
						break;
					}
				}
			}
			break;
		}

		default:
			BWindow::MessageReceived(message);
	}
}


std::string
MetadataWindow::_CurrentContext()
{
	std::vector<std::string> names;
	std::string current;
	sen::contexts::List(&names, &current);
	return current;
}


void
MetadataWindow::_Check()
{
	fState = kChecking;
	fSerial++;
	fFiles.clear();
	fCurrent = _CurrentContext();
	if (!fCaller.IsValid())
		fContexts.assign(1, fCurrent);
	_Update();
	SenConfigHandler* config = fConfig;
	RelationHandler* relations = fRelations;
	const std::vector<std::string> contexts = fContexts;
	const std::string current = fCurrent;
	const bool menu = !fCaller.IsValid();
	const uint32 levels = fLevels;
	const int32 serial = fSerial;
	fWorker->Post([config, relations, contexts, current, menu, levels, serial]() {
		return FindMissing(config, relations, contexts, current, menu, levels, serial);
	}, BMessenger(this));
}


void
MetadataWindow::_Found(const BMessage* result)
{
	BMessage file;
	for (int32 i = 0; result->FindMessage("file", i, &file) == B_OK; i++) {
		Missing missing;
		if (file.FindRef("ref", &missing.ref) != B_OK)
			continue;
		missing.type = file.GetString("type", "");
		const char* context;
		for (int32 j = 0; file.FindString("context", j, &context) == B_OK; j++)
			missing.contexts.push_back(context);
		fFiles.push_back(missing);
	}
	// (the files of a type and of the same contexts one after the other: they go to their plugin together)
	std::stable_sort(fFiles.begin(), fFiles.end(), [](const Missing& a, const Missing& b) {
		const int byType = a.type.Compare(b.type);
		if (byType != 0)
			return byType < 0;
		if (a.contexts != b.contexts)
			return a.contexts < b.contexts;
		return strcasecmp(a.ref.name, b.ref.name) < 0;
	});
	fState = kFound;

	if (fCaller.IsValid()) {
		// (nothing to say: the caller goes on, and no window is seen)
		if (fFiles.empty()) {
			_Tell(true);
			Quit();
			return;
		}
		if (IsHidden())
			Show();
		Activate(true);
	}
	_Update();
}


void
MetadataWindow::_Enrich()
{
	fState = kEnriching;
	fStopped = false;
	fNext = 0;
	fEnriched = 0;
	fFailed = 0;
	fSkippedNames.clear();
	fFailedNames.clear();
	fHeldNames.clear();
	fAllowed = false;
	// restricted and private files are only looked up with a yes: one question for all of them, before anything starts
	std::vector<entry_ref> held;
	for (const Missing& missing : fFiles) {
		if (sen::enrich::IsHeldBack(missing.ref))
			held.push_back(missing.ref);
	}
	if (!held.empty()) {
		fAllowed = sen::consent::Ask(sen::consent::Question(held));
		if (!fAllowed) {
			fFiles.erase(std::remove_if(fFiles.begin(), fFiles.end(), [this, &held](const Missing& missing) {
				if (std::find(held.begin(), held.end(), missing.ref) == held.end())
					return false;
				fHeldNames.push_back(missing.ref.name);
				return true;
			}), fFiles.end());
		}
	}
	fBar->Reset();
	fBar->SetMaxValue(fFiles.size());
	_UpdateTally();
	_Update();
	_SendNextBatch();
}


void
MetadataWindow::_SendNextBatch()
{
	fBatch.clear();
	fHandled.clear();
	fEnded.clear();
	fAnswered = false;
	if (fNext >= fFiles.size()) {
		_Finish();
		return;
	}
	BMessage request(sen::cmd::kEnrichRefs);
	const BString type = fFiles[fNext].type;
	const std::vector<std::string> contexts = fFiles[fNext].contexts;
	while (fNext < fFiles.size() && fFiles[fNext].type == type && fFiles[fNext].contexts == contexts && fBatch.size() < kBatchSize) {
		const entry_ref& ref = fFiles[fNext].ref;
		Item item;
		item.ref = ref;
		item.node.SetTo(&ref);
		fBatch.push_back(item);
		request.AddRef("refs", &ref);
		fNext++;
	}
	for (const std::string& context : contexts)
		request.AddString(sen::key::kContext, context.c_str());
	// (what a file has is not overwritten, nothing is asked and nothing is told on the screen; each plugin keeps to the limits of its services)
	request.AddBool("wipe", false);
	request.AddBool("auto", true);
	request.AddBool(sen::key::kQuiet, true);
	if (fAllowed)
		request.AddBool(sen::key::kLookupAllowed, true);
	request.AddMessenger(sensei::key::kReplyTo, BMessenger(this));

	BString trailing;
	trailing << static_cast<int32>(fBar->CurrentValue()) << " of " << static_cast<int32>(fFiles.size());
	fBar->Update(0, fBatch.front().ref.name, trailing.String());

	const status_t sent = BMessenger(be_app).SendMessage(&request, BMessenger(this));
	if (sent != B_OK) {
		spdlog::error("metadata: could not ask for the enrichment: {}", strerror(sent));
		fStopped = true;
		_Finish();
	}
}


/** Counts the batch when the plugins of all of its files have ended, then the next goes. */
void
MetadataWindow::_CountBatch()
{
	if (!fAnswered)
		return;
	for (const entry_ref& ref : fHandled) {
		if (std::find(fEnded.begin(), fEnded.end(), ref) == fEnded.end())
			return;
	}
	// (those of which no report came)
	for (Item& item : fBatch) {
		_Count(item);
		if (!item.reported)
			fBar->Update(1);
	}
	_UpdateTally();
	_SendNextBatch();
}


void
MetadataWindow::_Count(Item& item)
{
	if (item.counted)
		return;
	item.counted = true;
	// (what counts is that a plugin has written: it may say that all is well and have found nothing)
	if (sen::provenance::HasMetadataOfAPlugin(item.node))
		fEnriched++;
	else {
		fFailed++;
		fFailedNames.push_back(item.ref.name);
	}
}


void
MetadataWindow::_ShowCurrent()
{
	for (const Item& item : fBatch) {
		if (item.reported)
			continue;
		fBar->Update(0, item.ref.name);
		// (until the server has answered it is not known who is at work: the picture stays)
		if (item.handled)
			_ShowPicture(&item.plugin);
		return;
	}
}


void
MetadataWindow::_ShowPicture(const entry_ref* plugin)
{
	if (plugin == NULL ? !fShowsPlugin : fShowsPlugin && *plugin == fShownPlugin)
		return;
	BBitmap* picture = plugin != NULL ? IconOfPlugin(*plugin) : NULL;
	Stripe()->SetPicture(picture != NULL ? picture : Logo());
	fShowsPlugin = plugin != NULL;
	if (plugin != NULL)
		fShownPlugin = *plugin;
}


void
MetadataWindow::_UpdateTally()
{
	BString text;
	text << fEnriched << " enriched, " << static_cast<int32>(fSkippedNames.size() + fHeldNames.size()) << " skipped, " << fFailed << " couldn't be enriched.";
	BFont small(be_plain_font);
	small.SetSize(small.Size() * 0.9f);
	Say(fTally, text, small);

	BString names;
	ListNames(names, "Skipped (no matching plugin):", fSkippedNames);
	ListNames(names, "Skipped (restricted or private):", fHeldNames);
	ListNames(names, "No match found for:", fFailedNames);
	fTally->SetToolTip(names.IsEmpty() ? NULL : names.String());
}


void
MetadataWindow::_Finish()
{
	fBatch.clear();
	fState = kDone;
	_Update();
}


void
MetadataWindow::_Tell(bool proceed)
{
	if (fTold || !fCaller.IsValid())
		return;
	fTold = true;
	BMessage answer(sen::cmd::kUiMetadataChecked);
	answer.AddBool(sen::key::kProceed, proceed);
	fCaller.SendMessage(&answer);
}


void
MetadataWindow::_Update()
{
	BString status;
	BString note;
	BString hint;
	// (the menu works on the current context and names it, unless that is the default one, which is everything)
	BString where;
	if (!fCaller.IsValid() && fCurrent != sen::config::kContextDefault)
		where << " in context \xe2\x80\x9c" << fCurrent.c_str() << "\xe2\x80\x9d";
	switch (fState) {
		case kChecking:
			status = "Checking for files without metadata" B_UTF8_ELLIPSIS;
			break;
		case kFound:
			if (fFiles.empty()) {
				status = "Every file";
				status << where << " already has plugin metadata.";
				break;
			}
			status = Counted(fFiles.size());
			status << where << (fFiles.size() == 1 ? " doesn't" : " don't") << " have metadata to show in the graph yet.";
			if (fFiles.size() > kManyFiles)
				note = "That's quite a few files — enriching them may take a moment.";
			hint = "Enriching uses your plugins and may query online services.";
			break;
		case kEnriching:
			status = "Enriching" B_UTF8_ELLIPSIS;
			break;
		case kDone:
		{
			status = fStopped ? "Enrichment stopped." : "Enrichment complete.";
			const int32 left = static_cast<int32>(fFiles.size()) - fEnriched - fFailed - static_cast<int32>(fSkippedNames.size());
			if (fStopped && left > 0)
				note << Counted(left) << " remaining.";
			break;
		}
	}
	BFont small(be_plain_font);
	small.SetSize(small.Size() * 0.9f);
	Say(fStatus, status, *be_plain_font);
	Say(fNote, note, *be_plain_font);
	Say(fHint, hint, small);

	// (the status line has the numbers from the start of the enrichment on; the plugin has no more work when it is over)
	if (fState != kEnriching && fState != kDone)
		Say(fTally, "", *be_plain_font);
	if (fState != kEnriching)
		_ShowPicture(NULL);

	const bool showBar = fState == kEnriching;
	if (showBar && fBar->IsHidden(fBar))
		fBar->Show();
	else if (!showBar && !fBar->IsHidden(fBar))
		fBar->Hide();

	fClose->SetLabel(fState == kEnriching ? "Stop" : fCaller.IsValid() ? "Cancel" : "Close");
	if (fIgnore != NULL)
		fIgnore->SetEnabled(fState == kFound);
	fAction->SetLabel(fState == kDone && fCaller.IsValid() ? "Continue" : "Enrich now");
	fAction->SetEnabled((fState == kFound && !fFiles.empty()) || (fState == kDone && fCaller.IsValid()));
}

}	// namespace ui
}	// namespace sen
