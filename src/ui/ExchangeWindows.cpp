/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "ExchangeWindows.h"

#include <Box.h>
#include <Button.h>
#include <CheckBox.h>
#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FilePanel.h>
#include <GridView.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <NodeInfo.h>
#include <OS.h>
#include <Path.h>
#include <RadioButton.h>
#include <ScrollView.h>
#include <ControlLook.h>
#include <FindDirectory.h>
#include <StringView.h>
#include <TextControl.h>

#include <algorithm>
#include <memory>
#include <vector>

#include <sen/Sen.h>
#include <sen/SenAttribution.h>
#include <sen/SenContexts.h>
#include <sen/SenImportMap.h>
#include <sen/SenRdf.h>

#include <spdlog/spdlog.h>

namespace sen {
namespace ui {

namespace {

const uint32 kOptionChanged	= 'EXop';
const uint32 kFieldChanged	= 'EXfc';
const uint32 kBrowseFile	= 'EXbr';
const uint32 kFormatChanged	= 'EXfm';

// the files that SEN writes: `.sen` says that it is made by SEN, the last suffix says the format
const char kSuffixNQuads[]	= ".sen.nq";
const char kSuffixJsonLd[]	= ".sen.jsonld";
const uint32 kGo			= 'EXgo';
const uint32 kCancelJob		= 'EXcn';
const uint32 kProgress		= 'EXpr';
const uint32 kDone			= 'EXdn';
const uint32 kFileRead		= 'EXrd';
const uint32 kInstall		= 'EXin';

BStringView*
Heading(const char* text)
{
	BStringView* view = new BStringView("heading", text);
	BFont font(be_bold_font);
	view->SetFont(&font);
	return view;
}

/** the label of a row: right aligned, as wide as @p width (so that the labels of the rows of several groups stand in one column) */
BStringView*
Label(const char* text, float width)
{
	BStringView* view = new BStringView("label", text);
	view->SetAlignment(B_ALIGN_RIGHT);
	view->SetExplicitAlignment(BAlignment(B_ALIGN_RIGHT, B_ALIGN_MIDDLE));
	view->SetExplicitMinSize(BSize(width, B_SIZE_UNSET));
	return view;
}

/** the names of the contexts and the current one (the default context is called "default" in the settings; it is shown with that name) */
void
ContextNames(std::vector<std::string>* names, std::string* current)
{
	sen::contexts::List(names, current);
}

std::string
Plural(int32 count, const char* one, const char* many)
{
	return std::to_string(count) + " " + (count == 1 ? one : many);
}

/** a size as people read it: 12.3 MB */
std::string
SizeText(int64 bytes)
{
	char text[32];
	if (bytes >= 1024LL * 1024 * 1024)
		snprintf(text, sizeof(text), "%.1f GB", bytes / (1024.0 * 1024 * 1024));
	else if (bytes >= 1024LL * 1024)
		snprintf(text, sizeof(text), "%.1f MB", bytes / (1024.0 * 1024));
	else
		snprintf(text, sizeof(text), "%.0f KB", bytes / 1024.0 < 1 && bytes > 0 ? 1.0 : bytes / 1024.0);
	return text;
}

/** the text of the file, all of it */
status_t
ReadAll(const entry_ref& ref, std::string* text)
{
	BFile file(&ref, B_READ_ONLY);
	status_t result = file.InitCheck();
	off_t size = 0;
	if (result == B_OK)
		result = file.GetSize(&size);
	if (result != B_OK)
		return result;
	if (size > 1024LL * 1024 * 1024)
		return B_NO_MEMORY;
	text->resize(static_cast<size_t>(size));
	if (size > 0 && file.Read(&(*text)[0], static_cast<size_t>(size)) != size)
		return B_IO_ERROR;
	return B_OK;
}

/** who shares an export and under which licence: what the user chose last (a flattened message in the settings of SEN) */
status_t
SharingSettingsPath(BPath* path)
{
	status_t result = find_directory(B_USER_SETTINGS_DIRECTORY, path);
	if (result == B_OK)
		result = path->Append("sen/export.settings");
	return result;
}

void
LoadSharing(std::string* creator, std::string* license)
{
	BPath path;
	BMessage settings;
	if (SharingSettingsPath(&path) != B_OK)
		return;
	BFile file(path.Path(), B_READ_ONLY);
	if (file.InitCheck() != B_OK || settings.Unflatten(&file) != B_OK)
		return;
	*creator = settings.GetString("creator", "");
	*license = settings.GetString("license", "");
}

void
SaveSharing(const std::string& creator, const std::string& license)
{
	BPath path;
	if (SharingSettingsPath(&path) != B_OK)
		return;
	BMessage settings('EXsh');
	settings.AddString("creator", creator.c_str());
	settings.AddString("license", license.c_str());
	BFile file(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() == B_OK)
		settings.Flatten(&file);
}

/** a text below the controls: as many lines as it needs (`BStringView` draws the lines that the text has, it does not break them itself) */
BStringView*
Line(const char* name)
{
	BStringView* view = new BStringView(name, "");
	view->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	return view;
}

/** shows the text, broken at blanks to the width of the view; an empty one hides it */
void
SetLine(BStringView* view, const BString& text)
{
	const float room = std::max(view->Bounds().Width(), be_plain_font->StringWidth("m") * 28);
	BString wrapped, line;
	int32 start = 0;
	while (start < text.Length()) {
		int32 end = text.FindFirst(' ', start);
		if (end < 0)
			end = text.Length();
		BString word;
		text.CopyInto(word, start, end - start);
		BString longer(line);
		if (!longer.IsEmpty())
			longer << " ";
		longer << word;
		if (!line.IsEmpty() && view->StringWidth(longer.String()) > room) {
			wrapped << line << "\n";
			line = word;
		} else
			line = longer;
		start = end + 1;
	}
	wrapped << line;
	view->SetText(wrapped.String());
	if (text.IsEmpty()) {
		if (!view->IsHidden())
			view->Hide();
	} else if (view->IsHidden())
		view->Show();
}

}	// namespace


// ---- the status line

StatusLine::StatusLine(const char* name)
	:
	BView(name, B_WILL_DRAW),
	fLevel(kGood)
{
}


void
StatusLine::Set(Level level, const char* text)
{
	fLevel = level;
	fText = text;
	InvalidateLayout();
	Invalidate();
}


void
StatusLine::AttachedToWindow()
{
	SetViewColor(B_TRANSPARENT_COLOR);
	SetLowColor(ui_color(B_PANEL_BACKGROUND_COLOR));
}


float
StatusLine::_Side() const
{
	font_height height;
	be_plain_font->GetHeight(&height);
	return ceilf(height.ascent + height.descent) + 2;
}


BSize
StatusLine::MinSize()
{
	return BSize(_Side() + be_control_look->DefaultLabelSpacing() * 2 + be_plain_font->StringWidth(fText.String()), _Side() + 2);
}


BSize
StatusLine::PreferredSize()
{
	return MinSize();
}


void
StatusLine::Draw(BRect)
{
	SetHighColor(ui_color(B_PANEL_BACKGROUND_COLOR));
	FillRect(Bounds());

	const float side = _Side();
	const BRect mark(0, floorf((Bounds().Height() - side) / 2), side - 1, floorf((Bounds().Height() - side) / 2) + side - 1);
	const bool good = fLevel == kGood;
	SetHighColor(good ? ui_color(B_SUCCESS_COLOR) : make_color(240, 150, 0));
	SetDrawingMode(B_OP_COPY);
	FillEllipse(mark);
	SetHighColor(255, 255, 255);
	SetPenSize(2);
	if (good) {
		// a tick
		StrokeLine(BPoint(mark.left + side * 0.25f, mark.top + side * 0.55f), BPoint(mark.left + side * 0.43f, mark.top + side * 0.73f));
		StrokeLine(BPoint(mark.left + side * 0.43f, mark.top + side * 0.73f), BPoint(mark.left + side * 0.76f, mark.top + side * 0.30f));
	} else {
		// an exclamation mark
		const float x = mark.left + side / 2;
		StrokeLine(BPoint(x, mark.top + side * 0.22f), BPoint(x, mark.top + side * 0.58f));
		StrokeLine(BPoint(x, mark.top + side * 0.75f), BPoint(x, mark.top + side * 0.76f));
	}
	SetPenSize(1);

	font_height height;
	be_plain_font->GetHeight(&height);
	SetHighColor(ui_color(B_PANEL_TEXT_COLOR));
	DrawString(fText.String(), BPoint(side + be_control_look->DefaultLabelSpacing() * 2,
		floorf((Bounds().Height() - (height.ascent + height.descent)) / 2) + ceilf(height.ascent)));
}


// ---- export

ExportWindow::ExportWindow(SenConfigHandler* config, RelationHandler* relations)
	:
	BWindow(BRect(140, 140, 600, 540), "Export from SEN", B_TITLED_WINDOW, B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fConfig(config),
	fRelations(relations),
	fPanel(NULL),
	fWorker(new Worker("export")),
	fBusy(false),
	fCancelRequested(new std::atomic<bool>(false))
{
	std::vector<std::string> names;
	ContextNames(&names, &fCurrentContext);

	BString current("Current context (");
	current << fCurrentContext.c_str() << ")";
	fCurrentOption = new BRadioButton("current", current.String(), new BMessage(kOptionChanged));
	fSelectedOption = new BRadioButton("selected", "Selected contexts:", new BMessage(kOptionChanged));
	fList = new ContextList("contexts", true, new BMessage(kFieldChanged));
	fList->SetContexts(names, fCurrentContext);
	BScrollView* scroll = new BScrollView("scroll", fList, 0, false, true);
	scroll->SetExplicitMinSize(BSize(300, 140));

	fPath = new BTextControl("path", NULL, "", new BMessage(kFieldChanged));
	fPath->SetModificationMessage(new BMessage(kFieldChanged));
	fBrowse = new BButton("browse", "Browse" B_UTF8_ELLIPSIS, new BMessage(kBrowseFile));
	BPopUpMenu* formats = new BPopUpMenu("format");
	formats->AddItem(new BMenuItem("N-Quads (.sen.nq)", new BMessage(kFormatChanged)));
	formats->AddItem(new BMenuItem("JSON-LD (.sen.jsonld)", new BMessage(kFormatChanged)));
	formats->ItemAt(0)->SetMarked(true);
	fFormat = new BMenuField("format", NULL, formats);
	fContent = new BCheckBox("content", "Include file contents", new BMessage(kOptionChanged));
	fContent->SetToolTip("The files themselves (PDFs, images...) are copied into a folder beside the export file, named like it with \".files\" added. "
		"Without them, the export has what SEN knows about the files: their attributes and relations.");
	// (what leaves the machine is public unless the user says more: restricted and private things are left out, with their relations, until their box is ticked)
	static const char* const levelLabels[3] = {"Public", "Restricted", "Private"};
	static const char* const levelTips[3] = {
		"Objects, classifications and relations that are open (and those that have no access level).",
		"Objects that you marked as restricted. Tick this to include them in the export.",
		"Objects that are marked private. Tick this only for a copy that stays with you (a backup)."};
	for (int level = 0; level < 3; level++) {
		fLevels[level] = new BCheckBox(levelLabels[level], levelLabels[level], new BMessage(kOptionChanged));
		fLevels[level]->SetToolTip(levelTips[level]);
		fLevels[level]->SetValue(level == access::kPublic ? B_CONTROL_ON : B_CONTROL_OFF);
	}
	std::string creator, license;
	LoadSharing(&creator, &license);
	fAuthor = new BTextControl("author", NULL, creator.c_str(), new BMessage(kFieldChanged));
	fAuthor->SetToolTip("Your name, or the name of your project or organisation, for the credits. It goes into the export; leave it empty to share without a name.");
	BPopUpMenu* licenses = new BPopUpMenu("license");
	BMenuItem* none = new BMenuItem("None: ask before passing on", new BMessage(kFieldChanged));
	licenses->AddItem(none);
	none->SetMarked(true);
	for (const exchange::License& known : exchange::Licenses()) {
		BMessage* message = new BMessage(kFieldChanged);
		message->AddString("iri", known.iri);
		BMenuItem* item = new BMenuItem(known.name, message);
		licenses->AddItem(item);
		if (license == known.iri)
			item->SetMarked(true);
	}
	fLicense = new BMenuField("license", NULL, licenses);
	fLicense->SetToolTip("The licence of your own work: what you wrote and how you put it together. Data and pictures from other sources keep their own terms.");

	fStatus = Line("status");
	fCredits = Line("credits");
	fCredits->Hide();
	fCancel = new BButton("cancel", "Cancel", new BMessage(kCancelJob));
	fExport = new BButton("export", "Export", new BMessage(kGo));
	fExport->MakeDefault(true);

	// (three groups with a border and the title of the group, in the order of what the user does: where the objects come from, which of them, where they go; the labels of the rows
	// of the last two stand in a column of the same width)
	float labelWidth = 0;
	for (const char* label : {"Access:", "File:", "Format:", "Shared by:", "Licence:"})
		labelWidth = std::max(labelWidth, be_plain_font->StringWidth(label));
	BView* source = BLayoutBuilder::Group<>(B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_DEFAULT_SPACING)
		.Add(fCurrentOption)
		.Add(fSelectedOption)
		.AddGroup(B_HORIZONTAL, 0)
			.AddStrut(be_control_look->DefaultLabelSpacing() * 4)
			.Add(scroll)
		.End()
		.View();
	BView* scope = BLayoutBuilder::Group<>(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
		.SetInsets(B_USE_DEFAULT_SPACING)
		.Add(Label("Access:", labelWidth))
		.Add(fLevels[0])
		.Add(fLevels[1])
		.Add(fLevels[2])
		.AddGlue()
		.View();
	BView* target = BLayoutBuilder::Grid<>(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_DEFAULT_SPACING)
		.Add(Label("File:", labelWidth), 0, 0)
		.Add(fPath, 1, 0)
		.Add(fBrowse, 2, 0)
		.Add(fContent, 1, 1, 2)
		.Add(Label("Format:", labelWidth), 0, 2)
		.Add(fFormat, 1, 2)
		.View();
	static_cast<BGridView*>(target)->GridLayout()->SetColumnWeight(1, 1);

	BView* sharing = BLayoutBuilder::Grid<>(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_DEFAULT_SPACING)
		.Add(Label("Shared by:", labelWidth), 0, 0)
		.Add(fAuthor, 1, 0)
		.Add(Label("Licence:", labelWidth), 0, 1)
		.Add(fLicense, 1, 1)
		.View();
	static_cast<BGridView*>(sharing)->GridLayout()->SetColumnWeight(1, 1);

	BBox* sharingBox = new BBox("sharing", B_WILL_DRAW, B_FANCY_BORDER, sharing);
	sharingBox->SetLabel("Credits");
	BBox* sourceBox = new BBox("source", B_WILL_DRAW, B_FANCY_BORDER, source);
	sourceBox->SetLabel("Source");
	BBox* scopeBox = new BBox("scope", B_WILL_DRAW, B_FANCY_BORDER, scope);
	scopeBox->SetLabel("Scope");
	BBox* targetBox = new BBox("target", B_WILL_DRAW, B_FANCY_BORDER, target);
	targetBox->SetLabel("Target");

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(sourceBox)
		.Add(scopeBox)
		.Add(targetBox)
		.Add(sharingBox)
		.Add(fStatus)
		.Add(fCredits)
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(fCancel)
			.Add(fExport)
		.End()
	.End();

	fCurrentOption->SetValue(B_CONTROL_ON);
	fPanel = new BFilePanel(B_SAVE_PANEL, new BMessenger(this), NULL, 0, false, NULL, NULL, true, true);
	_Update();
}


ExportWindow::~ExportWindow()
{
	delete fPanel;
	fWorker->Finish();
}


bool
ExportWindow::QuitRequested()
{
	// (a job that is running is told to stop; the worker ends the next time that it looks)
	fCancelRequested->store(true);
	return true;
}


void
ExportWindow::_Update()
{
	const bool selected = fSelectedOption->Value() == B_CONTROL_ON;
	fList->SetListEnabled(selected && !fBusy);
	fCurrentOption->SetEnabled(!fBusy);
	fSelectedOption->SetEnabled(!fBusy);
	fPath->SetEnabled(!fBusy);
	fBrowse->SetEnabled(!fBusy);
	fContent->SetEnabled(!fBusy);
	fFormat->SetEnabled(!fBusy);
	fAuthor->SetEnabled(!fBusy);
	fLicense->SetEnabled(!fBusy);
	for (int level = 0; level < 3; level++)
		fLevels[level]->SetEnabled(!fBusy);
	const bool what = (!selected || !fList->Chosen().empty()) && _Levels() != 0;
	fExport->SetEnabled(!fBusy && what && strlen(fPath->Text()) > 0);
	fCancel->SetLabel(fBusy ? "Stop" : "Cancel");
}


void
ExportWindow::_Browse()
{
	BString name;
	if (fCurrentOption->Value() == B_CONTROL_ON)
		name = fCurrentContext.c_str();
	else {
		const std::vector<std::string> chosen = fList->Chosen();
		name = chosen.size() == 1 ? chosen[0].c_str() : "SEN";
	}
	name << (_JsonLd() ? kSuffixJsonLd : kSuffixNQuads);
	fPanel->SetSaveText(name.String());
	fPanel->Show();
}


bool
ExportWindow::_JsonLd() const
{
	BMenuItem* marked = fFormat->Menu()->FindMarked();
	return marked != NULL && fFormat->Menu()->IndexOf(marked) == 1;
}


/** the suffix of the file name that was typed or chosen follows the format (only the suffixes that SEN gives; any other name stays as it is) */
void
ExportWindow::_FormatChanged()
{
	BString path(fPath->Text());
	const char* from = _JsonLd() ? kSuffixNQuads : kSuffixJsonLd;
	const char* to = _JsonLd() ? kSuffixJsonLd : kSuffixNQuads;
	if (path.Length() > (int32)strlen(from) && path.IFindLast(from) == path.Length() - (int32)strlen(from)) {
		path.Truncate(path.Length() - strlen(from));
		path << to;
		fPath->SetText(path.String());
	}
	_Update();
}


access::Levels
ExportWindow::_Levels() const
{
	access::Levels levels = 0;
	for (int level = 0; level < 3; level++) {
		if (fLevels[level]->Value() == B_CONTROL_ON)
			levels |= access::Bit(static_cast<access::Level>(level));
	}
	return levels;
}


void
ExportWindow::_Export()
{
	std::vector<std::string> contexts;
	if (fCurrentOption->Value() == B_CONTROL_ON)
		contexts.push_back(fCurrentContext);
	else
		contexts = fList->Chosen();
	if (contexts.empty() || strlen(fPath->Text()) == 0)
		return;

	const std::string path = fPath->Text();
	const bool jsonLd = _JsonLd();
	const access::Levels levels = _Levels();
	// (the bytes of the files go into a folder beside the file, named by the file)
	const std::string contentFolder = fContent->Value() == B_CONTROL_ON ? exchange::ContentFolderOf(path) : std::string();
	BString name(fAuthor->Text());
	name.Trim();
	const std::string creator = name.String();
	BMenuItem* marked = fLicense->Menu()->FindMarked();
	const std::string license = marked != NULL && marked->Message() != NULL ? marked->Message()->GetString("iri", "") : "";
	SaveSharing(creator, license);
	fBusy = true;
	fCancelRequested->store(false);
	fStatus->SetText("Reading" B_UTF8_ELLIPSIS);
	SetLine(fCredits, "");
	_Update();

	const BMessenger me(this);
	RelationHandler* relations = fRelations;
	SenConfigHandler* config = fConfig;
	const std::shared_ptr<std::atomic<bool> > cancel = fCancelRequested;
	fWorker->Post([me, relations, config, contexts, path, contentFolder, levels, cancel, jsonLd, creator, license]() -> BMessage* {
		exchange::Collected collected;
		std::string title;
		for (const std::string& context : contexts)
			title += (title.empty() ? "" : ", ") + context;
		collected.dataset.title = title;

		const exchange::Progress progress = [me, cancel](const std::string& what) {
			BMessage message(kProgress);
			message.AddString("what", what.c_str());
			me.SendMessage(&message);
			return !cancel->load();
		};
		status_t status = exchange::Collect(relations, config, contexts, contentFolder, levels, &collected, progress);
		exchange::Gaps gaps;
		std::string creditsName;
		if (status == B_OK) {
			collected.dataset.creator = creator;
			collected.dataset.license = license;
			collected.dataset.rights = exchange::DatasetRights(creator, license);
			const std::vector<rdf::Quad> quads = exchange::ToQuads(collected.dataset);
			const std::string text = jsonLd ? rdf::WriteJsonLd(quads) : rdf::WriteNQuads(quads);
			BFile file(path.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
			status = file.InitCheck();
			if (status == B_OK && file.Write(text.data(), text.size()) != static_cast<ssize_t>(text.size()))
				status = B_IO_ERROR;
			if (status == B_OK) {
				BNodeInfo(&file).SetType(jsonLd ? "application/ld+json" : "application/n-quads");
				// the credits in words, beside the export: for the recipient, and for what is shown of the data
				const std::string credits = exchange::AttributionText(collected.dataset, &gaps);
				const std::string creditsPath = path + ".attribution.md";
				BFile creditsFile(creditsPath.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
				if (creditsFile.InitCheck() == B_OK && creditsFile.Write(credits.data(), credits.size()) == static_cast<ssize_t>(credits.size())) {
					BNodeInfo(&creditsFile).SetType("text/markdown");
					creditsName = BPath(creditsPath.c_str()).Leaf();
				}
			}
		}
		BMessage* done = new BMessage(kDone);
		done->AddInt32("status", status);
		done->AddInt32("entities", static_cast<int32>(collected.dataset.entities.size()));
		done->AddInt32("relations", static_cast<int32>(collected.dataset.relations.size()));
		done->AddInt32("outside", collected.relationsOutside);
		done->AddInt32("withheldRestricted", collected.withheld[access::kRestricted]);
		done->AddInt32("withheldPrivate", collected.withheld[access::kPrivate]);
		done->AddInt32("relationsWithheld", collected.relationsWithheld);
		done->AddInt32("pending", collected.pendingItems);
		done->AddInt32("messages", collected.messageAttributes);
		done->AddInt32("contexts", collected.contexts);
		done->AddInt32("files", collected.contentFiles);
		done->AddInt64("bytes", collected.contentBytes);
		done->AddInt32("failed", collected.contentFailed);
		done->AddString("credits", creditsName.c_str());
		done->AddInt32("uncredited", static_cast<int32>(gaps.pictures));
		done->AddInt32("unlicensed", static_cast<int32>(gaps.files));
		return done;
	}, me);
}


void
ExportWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kOptionChanged:
		case kFieldChanged:
			_Update();
			break;
		case kBrowseFile:
			_Browse();
			break;
		case kFormatChanged:
			_FormatChanged();
			break;
		case B_SAVE_REQUESTED:
		{
			entry_ref directory;
			const char* name;
			if (message->FindRef("directory", &directory) == B_OK && message->FindString("name", &name) == B_OK) {
				BPath path(&directory);
				if (path.Append(name) == B_OK)
					fPath->SetText(path.Path());
			}
			_Update();
			break;
		}
		case kGo:
			_Export();
			break;
		case kCancelJob:
			if (fBusy) {
				fCancelRequested->store(true);
				fStatus->SetText("Stopping" B_UTF8_ELLIPSIS);
			} else
				PostMessage(B_QUIT_REQUESTED);
			break;
		case kProgress:
			if (fBusy)
				fStatus->SetText(message->GetString("what", ""));
			break;
		case kDone:
		{
			fBusy = false;
			const status_t status = message->GetInt32("status", B_ERROR);
			BString text;
			if (status == B_CANCELED) {
				text = "Stopped, nothing was written.";
			} else if (status != B_OK) {
				text << "Could not export: " << strerror(status);
			} else {
				text << "Exported " << Plural(message->GetInt32("entities", 0), "object", "objects").c_str() << " and "
					<< Plural(message->GetInt32("relations", 0), "relation", "relations").c_str() << ".";
				if (message->GetInt32("outside", 0) > 0)
					text << " " << Plural(message->GetInt32("outside", 0), "relation", "relations").c_str() << " to objects that are not part of the export left out.";
				const int32 withheld = message->GetInt32("withheldRestricted", 0) + message->GetInt32("withheldPrivate", 0);
				if (withheld > 0) {
					text << " " << Plural(withheld, "object", "objects").c_str() << " left out for their access level";
					if (message->GetInt32("relationsWithheld", 0) > 0)
						text << " (and " << Plural(message->GetInt32("relationsWithheld", 0), "relation", "relations").c_str() << ")";
					text << ".";
				}
				if (message->GetInt32("files", 0) > 0)
					text << " " << Plural(message->GetInt32("files", 0), "file", "files").c_str() << " with their content (" << SizeText(message->GetInt64("bytes", 0)).c_str() << ").";
				if (message->GetInt32("failed", 0) > 0)
					text << " The content of " << Plural(message->GetInt32("failed", 0), "file", "files").c_str() << " could not be copied.";
			}
			SetLine(fStatus, text);
			BString credits;
			if (status == B_OK) {
				if (strlen(message->GetString("credits", "")) == 0)
					credits = "The credits could not be written.";
				else {
					credits << "Credits: " << message->GetString("credits", "") << ".";
					if (message->GetInt32("uncredited", 0) > 0)
						credits << " Pictures without a recorded licence: " << message->GetInt32("uncredited", 0) << ".";
					if (message->GetInt32("unlicensed", 0) > 0)
						credits << " Files without a recorded licence: " << message->GetInt32("unlicensed", 0) << ".";
				}
			}
			SetLine(fCredits, credits);
			_Update();
			break;
		}
		case 'EXac':
			Activate();
			break;
		default:
			BWindow::MessageReceived(message);
	}
}


// ---- import

ImportWindow::ImportWindow(SenConfigHandler* config, RelationHandler* relations)
	:
	BWindow(BRect(160, 160, 620, 600), "Import into SEN", B_TITLED_WINDOW, B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fConfig(config),
	fRelations(relations),
	fPanel(NULL),
	fWorker(new Worker("import")),
	fBusy(false),
	fCancelRequested(new std::atomic<bool>(false))
{
	std::vector<std::string> names;
	ContextNames(&names, &fCurrentContext);

	fPath = new BTextControl("path", NULL, "", NULL);
	fPath->SetEnabled(false);	// (the file is chosen with Browse: what is read is what was chosen)
	fBrowse = new BButton("browse", "Browse" B_UTF8_ELLIPSIS, new BMessage(kBrowseFile));

	BString current("Current context (");
	current << fCurrentContext.c_str() << ")";
	fCurrentOption = new BRadioButton("current", current.String(), new BMessage(kOptionChanged));
	fSelectedOption = new BRadioButton("selected", "Selected context:", new BMessage(kOptionChanged));
	fList = new ContextList("contexts", false, new BMessage(kFieldChanged));
	fList->SetContexts(names, fCurrentContext);
	BScrollView* scroll = new BScrollView("scroll", fList, 0, false, true);
	scroll->SetExplicitMinSize(BSize(300, 110));
	fNewOption = new BRadioButton("new", "New context:", new BMessage(kOptionChanged));
	fNewName = new BTextControl("newname", NULL, "", new BMessage(kFieldChanged));
	fNewName->SetModificationMessage(new BMessage(kFieldChanged));

	fContent = new BCheckBox("content", "Restore the content of the files", new BMessage(kOptionChanged));
	fContent->SetValue(B_CONTROL_ON);
	fContent->Hide();	// (shown when the file brings the content of files, see _Update)

	fOntologies = new StatusLine("ontologies");
	fInstall = new BButton("install", "Install" B_UTF8_ELLIPSIS, new BMessage(kInstall));
	fOntologies->Hide();
	fInstall->Hide();
	fStatus = Line("status");
	fDetails = Line("details");
	fDetails->Hide();
	fRights = Line("rights");
	fRights->Hide();
	fCancel = new BButton("cancel", "Cancel", new BMessage(kCancelJob));
	fImport = new BButton("import", "Import", new BMessage(kGo));
	fImport->MakeDefault(true);

	const float indent = be_control_look->DefaultLabelSpacing() * 4;
	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(Heading("Import from:"))
		.AddGroup(B_HORIZONTAL)
			.Add(fPath)
			.Add(fBrowse)
		.End()
		.AddStrut(B_USE_SMALL_SPACING)
		.Add(Heading("Into context:"))
		.AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
			.Add(fCurrentOption)
			.Add(fSelectedOption)
			.AddGroup(B_HORIZONTAL, 0)
				.AddStrut(indent)
				.Add(scroll)
			.End()
			.Add(fNewOption)
			.AddGroup(B_HORIZONTAL, 0)
				.AddStrut(indent)
				.Add(fNewName)
			.End()
		.End()
		.Add(fContent)
		.AddGroup(B_HORIZONTAL)
			.Add(fOntologies)
			.AddGlue()
			.Add(fInstall)
		.End()
		.Add(fStatus)
		.Add(fDetails)
		.Add(fRights)
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(fCancel)
			.Add(fImport)
		.End()
	.End();

	fCurrentOption->SetValue(B_CONTROL_ON);
	fList->Choose(fCurrentContext);
	fPanel = new BFilePanel(B_OPEN_PANEL, new BMessenger(this), NULL, B_FILE_NODE, false);
	_Update();
}


ImportWindow::~ImportWindow()
{
	delete fPanel;
	fWorker->Finish();
}


bool
ImportWindow::QuitRequested()
{
	fCancelRequested->store(true);
	return true;
}


void
ImportWindow::_Update()
{
	const bool selected = fSelectedOption->Value() == B_CONTROL_ON;
	const bool made = fNewOption->Value() == B_CONTROL_ON;
	fList->SetListEnabled(selected && !fBusy);
	fNewName->SetEnabled(made && !fBusy);
	fCurrentOption->SetEnabled(!fBusy);
	fSelectedOption->SetEnabled(!fBusy);
	fNewOption->SetEnabled(!fBusy);
	fBrowse->SetEnabled(!fBusy);

	bool where = true;
	if (selected)
		where = fList->Chosen().size() == 1;
	else if (made) {
		BString name(fNewName->Text());
		name.Trim();
		where = !name.IsEmpty();
	}
	fImport->SetEnabled(!fBusy && fDataset && !fDataset->entities.empty() && where);
	fCancel->SetLabel(fBusy ? "Stop" : "Cancel");

	// the content of files: only when the file says it has some, and the folder with the bytes is beside it
	const size_t files = fDataset ? exchange::CountContent(*fDataset) : 0;
	if (files == 0) {
		if (!fContent->IsHidden())
			fContent->Hide();
	} else {
		BString label;
		const bool there = BEntry(exchange::ContentFolderOf(fPath->Text()).c_str()).Exists();
		if (there)
			label << "Restore the content of the files (" << static_cast<int32>(files) << ")";
		else
			label << "The content of " << static_cast<int32>(files) << " files is not beside the file (" << BPath(fPath->Text()).Leaf() << ".files)";
		fContent->SetLabel(label.String());
		fContent->SetEnabled(!fBusy && there);
		if (fContent->IsHidden())
			fContent->Show();
	}
}


void
ImportWindow::WindowActivated(bool active)
{
	BWindow::WindowActivated(active);
	if (active && fDataset && !fBusy && !fMissingPackages.empty())
		_CheckOntologies();
}


void
ImportWindow::_CheckOntologies()
{
	fMissingPackages.clear();
	BString text;
	int32 missing = 0;
	StatusLine::Level level = StatusLine::kGood;
	const bool named = fDataset && !fDataset->ontologies.empty();
	if (named) {
		const std::vector<exchange::OntologyNeed> needs = exchange::CheckOntologies(*fDataset);
		BString list;
		for (const exchange::OntologyNeed& need : needs) {
			if (need.state == exchange::OntologyNeed::kFine)
				continue;
			missing++;
			if (!list.IsEmpty())
				list << ", ";
			list << need.name.c_str();
			if (need.state == exchange::OntologyNeed::kOlder)
				list << " " << need.wanted.c_str() << " (here " << need.installed.c_str() << ")";
			fMissingPackages.push_back(need.package);
		}
		if (missing == 0) {
			text = "All ontologies available.";
		} else {
			level = StatusLine::kWarning;
			text << missing << (missing == 1 ? " ontology missing: " : " ontologies missing: ") << list;
		}
	}
	// (a file that names no ontology, one that was not made by SEN: nothing to say)
	if (named) {
		fOntologies->Set(level, text.String());
		if (fOntologies->IsHidden())
			fOntologies->Show();
	} else if (!fOntologies->IsHidden())
		fOntologies->Hide();
	if (fMissingPackages.empty()) {
		if (!fInstall->IsHidden())
			fInstall->Hide();
	} else if (fInstall->IsHidden())
		fInstall->Show();
}


void
ImportWindow::_InstallOntologies()
{
	if (fMissingPackages.empty())
		return;
	const status_t result = exchange::InstallPackages(fMissingPackages);
	if (result != B_OK) {
		BString text("Could not open Terminal for pkgman: ");
		text << strerror(result);
		fStatus->SetText(text.String());
	} else
		fStatus->SetText("Install them in the Terminal, then come back to this window.");
}


void
ImportWindow::_Browse()
{
	fPanel->Show();
}


void
ImportWindow::_Read(const entry_ref& file)
{
	fPath->SetText(BPath(&file).Path());
	fDataset.reset();
	fBusy = true;
	fCancelRequested->store(false);
	fStatus->SetText("Reading" B_UTF8_ELLIPSIS);
	SetLine(fDetails, "");
	SetLine(fRights, "");
	_Update();

	const BMessenger me(this);
	fWorker->Post([me, file]() -> BMessage* {
		std::string text;
		status_t status = ReadAll(file, &text);
		exchange::Dataset* dataset = new exchange::Dataset();
		std::string firstError;
		size_t skipped = 0;
		exchange::ImportReport report;
		if (status == B_OK) {
			std::vector<rdf::Quad> quads;
			if (rdf::LooksLikeJson(text)) {
				// (JSON-LD: a document that is not JSON is no file of ours; what the reader leaves out is counted)
				const int left = rdf::ParseJsonLd(text, &quads, &firstError);
				if (left < 0)
					status = B_BAD_DATA;
				else
					skipped = static_cast<size_t>(left);
			} else
				skipped = rdf::ParseNQuads(text, &quads, &firstError);
			// (what another program wrote is taken for what it means, see SenImportMap.h)
			*dataset = exchange::FromAnyQuads(quads, &report);
			if (quads.empty())
				status = B_BAD_DATA;
		}
		BMessage* done = new BMessage(kFileRead);
		done->AddInt32("status", status);
		done->AddPointer("dataset", dataset);
		done->AddString("name", file.name);
		done->AddInt32("skipped", static_cast<int32>(skipped));
		done->AddString("error", firstError.c_str());
		done->AddInt32("adapted", static_cast<int32>(report.adapted));
		for (const std::string& type : report.unknownTypes)
			done->AddString("unknown", type.c_str());
		for (const std::string& note : report.notes)
			done->AddString("note", note.c_str());
		return done;
	}, me, [](BMessage* result) {
		// (the window is gone)
		exchange::Dataset* dataset = NULL;
		if (result->FindPointer("dataset", (void**)&dataset) == B_OK)
			delete dataset;
	});
}


void
ImportWindow::_Import()
{
	if (!fDataset)
		return;
	std::string context;
	if (fCurrentOption->Value() == B_CONTROL_ON) {
		context = fCurrentContext;
	} else if (fSelectedOption->Value() == B_CONTROL_ON) {
		const std::vector<std::string> chosen = fList->Chosen();
		if (chosen.size() != 1)
			return;
		context = chosen[0];
	} else {
		BString name(fNewName->Text());
		name.Trim();
		if (name.IsEmpty())
			return;
		context = name.String();
	}

	// the bytes of the files, if the file has them and the user wants them (asked before the window is busy: a busy window has the box disabled)
	const std::string contentFolder = !fContent->IsHidden() && fContent->IsEnabled() && fContent->Value() == B_CONTROL_ON ? exchange::ContentFolderOf(fPath->Text()) : std::string();
	fBusy = true;
	fCancelRequested->store(false);
	fStatus->SetText("Importing" B_UTF8_ELLIPSIS);
	_Update();

	const BMessenger me(this);
	RelationHandler* relations = fRelations;
	SenConfigHandler* config = fConfig;
	const std::shared_ptr<std::atomic<bool> > cancel = fCancelRequested;
	const std::shared_ptr<exchange::Dataset> dataset = fDataset;
	fWorker->Post([me, relations, config, dataset, context, contentFolder, cancel]() -> BMessage* {
		const exchange::Progress progress = [me, cancel](const std::string& what) {
			BMessage message(kProgress);
			message.AddString("what", what.c_str());
			me.SendMessage(&message);
			return !cancel->load();
		};
		exchange::Applied applied;
		const status_t status = exchange::Apply(relations, config, *dataset, context, contentFolder, &applied, progress);
		BMessage* done = new BMessage(kDone);
		done->AddInt32("status", status);
		done->AddInt32("created", applied.created);
		done->AddInt32("merged", applied.merged);
		done->AddInt32("skipped", applied.skipped);
		done->AddInt32("relations", applied.relations);
		done->AddInt32("known", applied.relationsKnown);
		done->AddInt32("left", applied.relationsLeft);
		done->AddInt32("restored", applied.contentRestored);
		done->AddInt32("missing", applied.contentMissing);
		done->AddString("context", context.c_str());
		for (const std::string& note : applied.notes)
			done->AddString("note", note.c_str());
		return done;
	}, me);
}


void
ImportWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kOptionChanged:
		case kFieldChanged:
			_Update();
			break;
		case kBrowseFile:
			_Browse();
			break;
		case B_REFS_RECEIVED:
		{
			entry_ref file;
			if (message->FindRef("refs", &file) == B_OK)
				_Read(file);
			break;
		}
		case kFileRead:
		{
			fBusy = false;
			exchange::Dataset* dataset = NULL;
			message->FindPointer("dataset", (void**)&dataset);
			const status_t status = message->GetInt32("status", B_ERROR);
			if (status != B_OK) {
				delete dataset;
				BString text("Could not read the file: ");
				text << (status == B_BAD_DATA ? "it has no RDF (N-Quads or JSON-LD)" : strerror(status));
				fStatus->SetText(text.String());
				fPath->SetText("");
				_CheckOntologies();
			} else {
				fDataset.reset(dataset);
				fContent->SetValue(B_CONTROL_ON);
				BString text;
				BString details;
				if (dataset->entities.empty()) {
					text = "No objects for SEN in this file, there is nothing to import.";
				} else {
					text << Plural(static_cast<int32>(dataset->entities.size()), "object", "objects").c_str() << " and "
						<< Plural(static_cast<int32>(dataset->relations.size()), "relation", "relations").c_str() << " in the file.";
					if (message->GetInt32("adapted", 0) > 0)
						text << " Written by another program, " << message->GetInt32("adapted", 0) << " adapted.";
				}
				if (message->GetInt32("skipped", 0) > 0)
					details << message->GetInt32("skipped", 0) << " parts of the file could not be read (" << message->GetString("error", "") << "). ";
				if (dataset->ignored > 0)
					details << static_cast<int32>(dataset->ignored) << " statements are not understood and left out. ";
				const char* item;
				for (int32 i = 0; message->FindString("unknown", i, &item) == B_OK; i++)
					details << (i == 0 ? "Unknown types: " : ", ") << item;
				if (message->HasString("unknown"))
					details << ". ";
				for (int32 i = 0; message->FindString("note", i, &item) == B_OK; i++)
					details << "Left out: " << item << ". ";
				details.Trim();
				BString rights;
				if (!dataset->creator.empty())
					rights << "Shared by " << dataset->creator.c_str();
				if (!dataset->license.empty())
					rights << (rights.IsEmpty() ? "Licence: " : ", licence ") << exchange::LicenseName(dataset->license).c_str();
				else if (!rights.IsEmpty())
					rights << ", no licence given";
				SetLine(fStatus, text);
				SetLine(fDetails, details);
				SetLine(fRights, rights);
				// the name of a new context, from the data or the name of the file; one that was typed stays
				const std::string suggestion = exchange::SuggestContextName(message->GetString("name", ""), dataset);
				if (strlen(fNewName->Text()) == 0 || fSuggested == fNewName->Text())
					fNewName->SetText(suggestion.c_str());
				fSuggested = suggestion;
				_CheckOntologies();
			}
			_Update();
			break;
		}
		case kGo:
			_Import();
			break;
		case kInstall:
			_InstallOntologies();
			break;
		case kCancelJob:
			if (fBusy) {
				fCancelRequested->store(true);
				fStatus->SetText("Stopping" B_UTF8_ELLIPSIS);
			} else
				PostMessage(B_QUIT_REQUESTED);
			break;
		case kProgress:
			if (fBusy)
				fStatus->SetText(message->GetString("what", ""));
			break;
		case kDone:
		{
			fBusy = false;
			const status_t status = message->GetInt32("status", B_ERROR);
			BString text;
			if (status == B_CANCELED) {
				text = "Stopped. What was made stays.";
			} else if (status != B_OK) {
				text << "Could not import: " << strerror(status);
			} else {
				text << "Into " << message->GetString("context", "") << ": " << Plural(message->GetInt32("created", 0), "new object", "new objects").c_str();
				if (message->GetInt32("merged", 0) > 0)
					text << ", " << message->GetInt32("merged", 0) << " there already";
				text << ", " << Plural(message->GetInt32("relations", 0), "relation", "relations").c_str();
				if (message->GetInt32("restored", 0) > 0)
					text << ", " << Plural(message->GetInt32("restored", 0), "file", "files").c_str() << " with their content";
				if (message->GetInt32("missing", 0) > 0)
					text << ", " << Plural(message->GetInt32("missing", 0), "file", "files").c_str() << " without their content in the folder";
				if (message->GetInt32("skipped", 0) > 0)
					text << ". " << message->GetInt32("skipped", 0) << " files not made (their data is in the file, the files are not)";
				if (message->GetInt32("left", 0) > 0)
					text << ". Relations left out: " << message->GetInt32("left", 0);
				text << ".";
			}
			SetLine(fStatus, text);
			BString notes;
			const char* note;
			for (int32 i = 0; message->FindString("note", i, &note) == B_OK; i++)
				notes << (i == 0 ? "" : "; ") << note;
			SetLine(fDetails, notes);
			_Update();
			break;
		}
		case 'IMac':
			Activate();
			break;
		default:
			BWindow::MessageReceived(message);
	}
}

}	// namespace ui
}	// namespace sen
