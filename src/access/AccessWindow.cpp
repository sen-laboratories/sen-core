/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "AccessWindow.h"

#include <Application.h>
#include <Button.h>
#include <CheckBox.h>
#include <ControlLook.h>
#include <Directory.h>
#include <Entry.h>
#include <LayoutBuilder.h>
#include <MimeType.h>
#include <Node.h>
#include <NodeInfo.h>
#include <RadioButton.h>
#include <StringView.h>
#include <TextView.h>

#include <math.h>
#include <string.h>

#include <algorithm>

#include <sen/SenAttrValues.h>
#include <sen/SenAttributes.h>

namespace sen {
namespace access {

namespace {

const uint32 kOptionChanged	= 'ACop';
const uint32 kSet			= 'ACst';
const uint32 kCancel		= 'ACcn';
const uint32 kProgress		= 'ACpr';
const uint32 kDone			= 'ACdn';

/** the types of SEN that every entity, classification, relation, document and meta type is below: the vocabulary is the same for all of them */
const char* const kSupertypes[] = {"entity", "classification", "document", "relation", "meta"};


void
AddCandidate(std::vector<std::string>* candidates, const std::string& type)
{
	if (type.empty())
		return;
	for (const std::string& known : *candidates) {
		if (known == type)
			return;
	}
	candidates->push_back(type);
	// (the type that it is below: `entity/x-vnd.sen-labs.entity.person` -> `entity`)
	const size_t slash = type.find('/');
	if (slash != std::string::npos && slash > 0)
		AddCandidate(candidates, type.substr(0, slash));
}


/** the label of an attribute in the attribute info of a type (its public name), empty if the type does not have it */
std::string
LabelIn(const char* type)
{
	BMessage info;
	if (BMimeType(type).GetAttrInfo(&info) != B_OK)
		return std::string();
	const char* name;
	for (int32 i = 0; info.FindString("attr:name", i, &name) == B_OK; i++) {
		const char* publicName = NULL;
		if (strcmp(name, kAttribute) == 0 && info.FindString("attr:public_name", i, &publicName) == B_OK && publicName != NULL)
			return publicName;
	}
	return std::string();
}


/** the first line of the text for people: one name, or how many */
std::string
SubjectOf(const std::vector<entry_ref>& refs)
{
	if (refs.size() == 1)
		return refs[0].name;
	return std::to_string(refs.size()) + " items";
}


BTextView*
Description(const std::string& text)
{
	BTextView* view = new BTextView("description");
	view->SetText(text.c_str());
	view->MakeEditable(false);
	view->MakeSelectable(false);
	view->SetWordWrap(true);
	view->SetInsets(0, 0, 0, 0);
	view->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	BFont font(be_plain_font);
	font.SetSize(font.Size() * 0.92f);
	const rgb_color color = tint_color(ui_color(B_PANEL_TEXT_COLOR), B_LIGHTEN_1_TINT);
	view->SetFontAndColor(&font, B_FONT_ALL, &color);
	// (a text view that wraps has no height of its own before it has a width: the layout then made the window too low and cut off the buttons; work out how many lines it needs)
	const float width = be_plain_font->Size() * 28;
	font_height height;
	font.GetHeight(&height);
	const float lineHeight = ceilf(height.ascent + height.descent + height.leading);
	const int lines = std::max(1, (int)ceilf(font.StringWidth(text.c_str()) * 1.12f / width));
	view->SetExplicitMinSize(BSize(width, lines * lineHeight + 2));
	view->SetExplicitPreferredSize(BSize(width, lines * lineHeight + 2));
	return view;
}

struct WorkData {
	std::vector<entry_ref>	refs;
	Level					level;
	bool					recursive;
	BMessenger				target;
	std::shared_ptr<std::atomic<bool> >	stop;
};

}	// namespace


Vocabulary
VocabularyFor(const std::vector<entry_ref>& refs)
{
	std::vector<std::string> candidates;
	if (!refs.empty()) {
		BNode node(&refs[0]);
		BString semantic;
		if (node.InitCheck() == B_OK && node.ReadAttrString(attr::kType, &semantic) == B_OK)
			AddCandidate(&candidates, semantic.String());
		char type[B_MIME_TYPE_LENGTH];
		if (node.InitCheck() == B_OK && BNodeInfo(&node).GetType(type) == B_OK)
			AddCandidate(&candidates, type);
	}
	for (const char* supertype : kSupertypes)
		AddCandidate(&candidates, supertype);

	Vocabulary vocabulary;
	attrvalues::Values values;
	for (const std::string& type : candidates) {
		if (vocabulary.label.empty())
			vocabulary.label = LabelIn(type.c_str());
		if (vocabulary.levels.empty() && attrvalues::Load(type.c_str(), kAttribute, &values)) {
			for (size_t i = 0; i < values.texts.size(); i++) {
				LevelText one;
				one.level = Parse(values.stored.empty() ? values.texts[i] : values.stored[i]);
				one.text = values.texts[i];
				if (i < values.descriptions.size())
					one.description = values.descriptions[i];
				vocabulary.levels.push_back(one);
			}
		}
	}

	// (without the ontology: the plain words; each level once, in the order of their strength)
	if (vocabulary.label.empty())
		vocabulary.label = "Access Rights";
	for (Level level : {kPublic, kRestricted, kPrivate}) {
		bool there = false;
		for (const LevelText& one : vocabulary.levels)
			there = there || one.level == level;
		if (!there) {
			LevelText one;
			one.level = level;
			one.text = level == kPublic ? "Public" : level == kRestricted ? "Restricted" : "Private";
			vocabulary.levels.push_back(one);
		}
	}
	return vocabulary;
}


AccessWindow::AccessWindow(const std::vector<entry_ref>& refs)
	:
	BWindow(BRect(200, 200, 560, 460), "Set Access", B_TITLED_WINDOW, B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fRefs(refs),
	fRecursive(NULL),
	fBusy(false),
	fMixed(false),
	fThread(-1),
	fStop(new std::atomic<bool>(false))
{
	fVocabulary = VocabularyFor(refs);

	BStringView* heading = new BStringView("heading", fVocabulary.label.c_str());
	BFont bold(be_bold_font);
	heading->SetFont(&bold);
	BStringView* subject = new BStringView("subject", SubjectOf(refs).c_str());
	subject->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);

	BLayoutBuilder::Group<> layout(this, B_VERTICAL, B_USE_DEFAULT_SPACING);
	layout.SetInsets(B_USE_WINDOW_INSETS)
		.Add(heading)
		.Add(subject)
		.AddStrut(B_USE_SMALL_SPACING);

	const float indent = be_plain_font->Size() + be_control_look->DefaultLabelSpacing() * 2;
	for (int i = 0; i < 3; i++) {
		const LevelText& one = fVocabulary.levels[i];
		fRadio[i] = new BRadioButton(one.text.c_str(), one.text.c_str(), new BMessage(kOptionChanged));
		auto row = layout.AddGroup(B_VERTICAL, 0);
		row.Add(fRadio[i]);
		if (!one.description.empty()) {
			row.AddGroup(B_HORIZONTAL, 0)
				.AddStrut(indent)
				.Add(Description(one.description))
			.End();
		}
		row.End();
	}

	// (the levels that the files have now: the one that they all have is chosen, nothing if they differ)
	bool hasFolder = false;
	Level first = kPublic;
	for (size_t i = 0; i < refs.size(); i++) {
		const Level level = LevelOf(refs[i]);
		if (i == 0)
			first = level;
		else if (level != first)
			fMixed = true;
		BEntry entry(&refs[i], true);
		hasFolder = hasFolder || (entry.InitCheck() == B_OK && entry.IsDirectory());
	}
	if (!fMixed) {
		for (int i = 0; i < 3; i++)
			fRadio[i]->SetValue(fVocabulary.levels[i].level == first ? B_CONTROL_ON : B_CONTROL_OFF);
	}

	if (hasFolder) {
		fRecursive = new BCheckBox("recursive", "Apply recursively", new BMessage(kOptionChanged));
		fRecursive->SetToolTip("Also apply to all files and subfolders inside the selected folders.");
		layout.AddStrut(B_USE_SMALL_SPACING).Add(fRecursive);
	}

	fStatus = new BStringView("status", "");
	fCancel = new BButton("cancel", "Cancel", new BMessage(kCancel));
	fSet = new BButton("set", "Apply", new BMessage(kSet));
	fSet->MakeDefault(true);
	layout.Add(fStatus)
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(fCancel)
			.Add(fSet)
		.End();

	_Update();
}


AccessWindow::~AccessWindow()
{
}


bool
AccessWindow::QuitRequested()
{
	fStop->store(true);
	be_app->PostMessage(new BMessage('ACcl'));	// (the application ends when the last window is gone)
	return true;
}


Level
AccessWindow::_Chosen() const
{
	for (int i = 0; i < 3; i++) {
		if (fRadio[i]->Value() == B_CONTROL_ON)
			return fVocabulary.levels[i].level;
	}
	return kPublic;
}


void
AccessWindow::_Update()
{
	bool chosen = false;
	for (int i = 0; i < 3; i++) {
		chosen = chosen || fRadio[i]->Value() == B_CONTROL_ON;
		fRadio[i]->SetEnabled(!fBusy);
	}
	if (fRecursive != NULL)
		fRecursive->SetEnabled(!fBusy);
	fSet->SetEnabled(!fBusy && chosen);
	fCancel->SetLabel(fBusy ? "Stop" : "Cancel");
}


void
AccessWindow::Apply(Level level, bool recursive)
{
	for (int i = 0; i < 3; i++)
		fRadio[i]->SetValue(fVocabulary.levels[i].level == level ? B_CONTROL_ON : B_CONTROL_OFF);
	if (fRecursive != NULL)
		fRecursive->SetValue(recursive ? B_CONTROL_ON : B_CONTROL_OFF);
	_Update();
	// (the work starts when the window runs: it reports to it)
	PostMessage(kSet);
}


void
AccessWindow::_Set()
{
	if (fBusy)
		return;
	WorkData* data = new WorkData;
	data->refs = fRefs;
	data->level = _Chosen();
	data->recursive = fRecursive != NULL && fRecursive->Value() == B_CONTROL_ON;
	data->target = BMessenger(this);
	data->stop = fStop;
	fStop->store(false);

	fThread = spawn_thread(_Work, "set access", B_NORMAL_PRIORITY, data);
	if (fThread < 0) {
		delete data;
		fStatus->SetText("Couldn't start the operation.");
		return;
	}
	fBusy = true;
	fStatus->SetText("Applying" B_UTF8_ELLIPSIS);
	_Update();
	resume_thread(fThread);
}


int32
AccessWindow::_Work(void* pointer)
{
	std::unique_ptr<WorkData> data(static_cast<WorkData*>(pointer));
	Outcome outcome;
	const BMessenger target = data->target;
	const std::shared_ptr<std::atomic<bool> > stop = data->stop;
	const status_t status = SetLevels(data->refs, data->level, data->recursive, &outcome, [&](const Outcome& so) {
		BMessage message(kProgress);
		message.AddInt32("done", so.changed + so.unchanged + so.failed);
		target.SendMessage(&message);
		return !stop->load();
	});
	BMessage done(kDone);
	done.AddInt32("status", status);
	done.AddInt32("changed", outcome.changed);
	done.AddInt32("unchanged", outcome.unchanged);
	done.AddInt32("failed", outcome.failed);
	target.SendMessage(&done);
	return 0;
}


void
AccessWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kOptionChanged:
			_Update();
			break;
		case kSet:
			_Set();
			break;
		case kCancel:
			if (fBusy) {
				fStop->store(true);
				fStatus->SetText("Stopping" B_UTF8_ELLIPSIS);
			} else
				PostMessage(B_QUIT_REQUESTED);
			break;
		case kProgress:
		{
			BString text("Updated ");
			text << message->GetInt32("done", 0) << " items" B_UTF8_ELLIPSIS;
			if (fBusy)
				fStatus->SetText(text.String());
			break;
		}
		case kDone:
		{
			fBusy = false;
			fThread = -1;
			const int32 failed = message->GetInt32("failed", 0);
			if (message->GetInt32("status", B_OK) == B_CANCELED) {
				fStatus->SetText("Stopped. Changes already applied were kept.");
			} else if (failed > 0) {
				BString text;
				text << failed << (failed == 1 ? " item" : " items") << " couldn't be updated (is the volume read-only or without attribute support?).";
				fStatus->SetText(text.String());
			} else {
				PostMessage(B_QUIT_REQUESTED);
				break;
			}
			_Update();
			break;
		}
		default:
			BWindow::MessageReceived(message);
	}
}

}	// namespace access
}	// namespace sen
