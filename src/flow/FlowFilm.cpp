/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowFilm.h"

#include "FlowScene.h"
#include "FlowSettings.h"

#include "../graph/TimeFrameSlider.h"

#include <Alert.h>
#include <Application.h>
#include <Box.h>
#include <Button.h>
#include <CheckBox.h>
#include <ControlLook.h>
#include <Directory.h>
#include <Entry.h>
#include <FilePanel.h>
#include <FindDirectory.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Roster.h>
#include <Screen.h>
#include <StatusBar.h>
#include <RadioButton.h>
#include <ScrollView.h>
#include <String.h>
#include <StringView.h>
#include <TextControl.h>

#include <sen/SenAccess.h>
#include <sen/SenContexts.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <cmath>
#include <vector>

extern char** environ;

namespace sen {
namespace flow {

const char* const kFilmSignature = "application/x-vnd.sen-labs.sen-flow-film";

namespace {

const uint32 kStart = 'FMgo';
const uint32 kStop = 'FMst';
const uint32 kChoose = 'FMch';
const uint32 kFormatChanged = 'FMfc';
const uint32 kCheck = 'FMck';
const uint32 kCreditsToggled = 'FMct';
const uint32 kAccessToggled = 'FMac';
const uint32 kContextsChanged = 'FMcx';

struct Choice {
	const char*	label;
	int			value;
};

const Choice kLengths[] = {{"10 seconds", 10}, {"30 seconds", 30}, {"1 minute", 60}, {"2 minutes", 120}, {"5 minutes", 300}, {"10 minutes", 600}, {"As long as the Contexts need", 0}};
// (how long the credits are shown after the flight; 0: as long as it takes to read them)
const Choice kCreditLengths[] = {{"As long as the text needs", 0}, {"10 seconds", 10}, {"20 seconds", 20}, {"30 seconds", 30}, {"1 minute", 60}, {"2 minutes", 120}};
const Choice kRates[] = {{"24 frames a second", 24}, {"25 frames a second", 25}, {"30 frames a second", 30}};
// (the size is the size of a window of the movie program: only what fits on the screen is offered)
const struct {
	const char*	label;
	int			width, height;
} kSizes[] = {{"854 \xc3\x97 480", 854, 480}, {"1280 \xc3\x97 720 (HD)", 1280, 720}, {"1920 \xc3\x97 1080 (Full HD)", 1920, 1080}};
const struct {
	const char*	label;
	const char*	extension;
} kFormats[] = {{"Matroska (.mkv)", "mkv"}, {"AVI (.avi)", "avi"}, {"Ogg Theora (.ogv)", "ogv"}};


BMenuField*
MakeField(const char* name, const char* label, BMenu* menu, uint32 changed = 0)
{
	BMenuField* field = new BMenuField(name, label, menu);
	(void) changed;
	return field;
}


/** where the themes begin in their menu: after Auto-Cycle and the separator */
constexpr int kFirstThemeItem = 2;

/** the item of a popup that is marked (its index), the first if none */
int
MarkedIndex(const BMenuField* field)
{
	const BMenu* menu = field->Menu();
	for (int32 i = 0; i < menu->CountItems(); i++) {
		if (menu->ItemAt(i)->IsMarked())
			return i;
	}
	return 0;
}

/** the label of a row: right aligned, as wide as @p width, so that the labels of the rows of several groups stand in one column (as in the window Export) */
BStringView*
RowLabel(const char* text, float width)
{
	BStringView* view = new BStringView("label", text);
	view->SetAlignment(B_ALIGN_RIGHT);
	view->SetExplicitAlignment(BAlignment(B_ALIGN_RIGHT, B_ALIGN_MIDDLE));
	view->SetExplicitMinSize(BSize(width, B_SIZE_UNSET));
	return view;
}


/** a group with a border and a title */
BBox*
Group(const char* title, BView* content)
{
	BBox* box = new BBox(title, B_WILL_DRAW, B_FANCY_BORDER, content);
	box->SetLabel(title);
	return box;
}

}	// namespace


FilmWindow::FilmWindow(int theme, bool cycle, uint32_t seed, BMessenger flight)
	:
	BWindow(BRect(120, 100, 560, 420), "Render movie", B_TITLED_WINDOW, B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fPanel(NULL),
	fCheck(NULL),
	fFlight(flight),
	fSeed(seed),
	fTeam(-1),
	fStopped(0),
	fFinishedByReport(false)
{
	BPopUpMenu* themes = new BPopUpMenu("theme");
	// (Auto-Cycle as in the flight with the key A: a new theme with every new Context; then the themes themselves)
	themes->AddItem(new BMenuItem("Auto-Cycle", NULL));
	themes->AddSeparatorItem();
	for (int i = 0; i < kThemeCount; i++)
		themes->AddItem(new BMenuItem(ThemeAt(i).name, NULL));
	BPopUpMenu* lengths = new BPopUpMenu("length");
	for (const Choice& choice : kLengths) {
		BMenuItem* item = new BMenuItem(choice.label, NULL);
		lengths->AddItem(item);
		if (choice.value == 60)
			item->SetMarked(true);
	}
	BPopUpMenu* sizes = new BPopUpMenu("size");
	const BRect screen = BScreen(this).Frame();
	bool marked = false;
	for (const auto& size : kSizes) {
		BMenuItem* item = new BMenuItem(size.label, NULL);
		sizes->AddItem(item);
		const bool fits = size.width <= screen.Width() + 1 && size.height <= screen.Height() - 40;
		item->SetEnabled(fits);
		if (size.width == 1280 && fits) {
			item->SetMarked(true);
			marked = true;
		}
	}
	if (!marked && sizes->CountItems() > 0) {
		sizes->ItemAt(0)->SetMarked(true);
		sizes->ItemAt(0)->SetEnabled(true);
	}
	BPopUpMenu* rates = new BPopUpMenu("rate");
	for (const Choice& choice : kRates) {
		BMenuItem* item = new BMenuItem(choice.label, NULL);
		rates->AddItem(item);
		if (choice.value == 30)
			item->SetMarked(true);
	}
	BPopUpMenu* formats = new BPopUpMenu("format");
	for (const auto& format : kFormats) {
		BMenuItem* item = new BMenuItem(format.label, new BMessage(kFormatChanged));
		formats->AddItem(item);
		if (strcmp(format.extension, "mkv") == 0)
			item->SetMarked(true);
	}
	formats->SetTargetForItems(this);

	fThemeField = MakeField("theme", NULL, themes);
	_MarkTheme(theme, cycle);
	fLengthField = MakeField("length", NULL, lengths);
	fSizeField = MakeField("size", NULL, sizes);
	fRateField = MakeField("rate", NULL, rates);
	fFormatField = MakeField("format", NULL, formats);
	fFrame = new sen::graph::TimeFrameSlider("frame", "Time frame", NULL);
	fFrame->SetToolTip("A review: the objects that were changed in this time frame, with the objects that they are related to");
	fMusic = new BCheckBox("music", "Export theme music", NULL);
	fMusic->SetToolTip("The music is written into a separate WAV file beside the movie, with the same name; the movie itself has no sound.");
	fMusic->SetValue(B_CONTROL_ON);
	// (as the window Export has it: a movie is made to be shown, so it has what is public unless more is ticked; and it is not saved, so that nothing private gets into the next one unnoticed)
	static const char* const levelLabels[3] = {"Public", "Restricted", "Private"};
	static const char* const levelTips[3] = {
		"Objects, classifications and relations that are open (and those that have no access level).",
		"Objects that you marked as restricted. Tick this to show them in the movie.",
		"Objects that are marked private. Tick this only for a movie that stays with you."};
	for (int level = 0; level < 3; level++) {
		fLevels[level] = new BCheckBox(levelLabels[level], levelLabels[level], new BMessage(kAccessToggled));
		fLevels[level]->SetToolTip(levelTips[level]);
		fLevels[level]->SetValue(level == access::kPublic ? B_CONTROL_ON : B_CONTROL_OFF);
	}

	// (as the window Export has it: the current context unless others are chosen)
	std::vector<std::string> contextNames;
	sen::contexts::List(&contextNames, &fCurrentContext);
	BString currentLabel("Current context (");
	currentLabel << fCurrentContext.c_str() << ")";
	fCurrentOption = new BRadioButton("current", currentLabel.String(), new BMessage(kContextsChanged));
	fCurrentOption->SetValue(B_CONTROL_ON);
	fSelectedOption = new BRadioButton("selected", "Selected contexts:", new BMessage(kContextsChanged));
	fContextList = new sen::ui::ContextList("contexts", true, new BMessage(kContextsChanged));
	fContextList->SetContexts(contextNames, fCurrentContext);
	fContextList->Choose(fCurrentContext);
	BScrollView* contextScroll = new BScrollView("contextScroll", fContextList, 0, false, true);
	contextScroll->SetExplicitMinSize(BSize(240, 90));

	BPath home;
	find_directory(B_USER_DIRECTORY, &home);
	BPath path(home.Path(), "SEN Flow.mkv");
	fFile = new BTextControl("file", NULL, path.Path(), NULL);
	fFile->SetModificationMessage(NULL);
	fChoose = new BButton("choose", "Choose" B_UTF8_ELLIPSIS, new BMessage(kChoose));
	fCredits = new BCheckBox("credits", "Add credits", new BMessage(kCreditsToggled));
	fCredits->SetToolTip("The credits are shown at the end, after the flight");
	fCreditsRolling = new BCheckBox("creditsRolling", "Rolling credits", NULL);
	fCreditsRolling->SetValue(B_CONTROL_ON);
	fCreditsRolling->SetToolTip("Off: still pages, one after the other");
	BPopUpMenu* creditLengths = new BPopUpMenu("creditsLength");
	for (const Choice& choice : kCreditLengths) {
		BMenuItem* item = new BMenuItem(choice.label, NULL);
		creditLengths->AddItem(item);
		if (choice.value == 0)
			item->SetMarked(true);
	}
	fCreditsLength = MakeField("creditsLength", "Duration:", creditLengths);
	BView* credits = new BView("creditsContent", 0);
	credits->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	BLayoutBuilder::Group<>(credits, B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_DEFAULT_SPACING)
		.Add(fCredits)
		.AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
			.Add(fCreditsLength->CreateLabelLayoutItem())
			.Add(fCreditsLength->CreateMenuBarLayoutItem())
			.AddStrut(B_USE_DEFAULT_SPACING)
			.Add(fCreditsRolling)
			.AddGlue()
		.End();
	BBox* creditsBox = new BBox("creditsBox", B_WILL_DRAW, B_FANCY_BORDER, credits);
	creditsBox->SetLabel("Attribution / End Credits");
	fBar = new BStatusBar("progress", NULL);
	fBar->SetMaxValue(100);
	fStatus = new BStringView("status", "A second Flow renders the movie while this one flies on.");
	fStatus->SetHighUIColor(B_PANEL_TEXT_COLOR, B_LIGHTEN_1_TINT);
	fClose = new BButton("close", "Cancel", new BMessage(B_QUIT_REQUESTED));
	fStart = new BButton("start", "Render movie", new BMessage(kStart));
	fStart->MakeDefault(true);

	_RestoreSettings();

	// (groups with a border, in the order of what the user sets: the movie, what it shows, the files; the labels of all rows stand in one column)
	float labelWidth = 0;
	for (const char* label : {"Theme:", "Length:", "Size:", "Speed:", "Format:", "Access:", "File:"})
		labelWidth = std::max(labelWidth, be_plain_font->StringWidth(label));
	BView* basic = BLayoutBuilder::Grid<>(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING, B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
		.Add(RowLabel("Theme:", labelWidth), 0, 0)
		.Add(fThemeField, 1, 0)
		.Add(RowLabel("Length:", labelWidth), 0, 1)
		.Add(fLengthField, 1, 1)
		.Add(RowLabel("Size:", labelWidth), 0, 2)
		.Add(fSizeField, 1, 2)
		.Add(RowLabel("Speed:", labelWidth), 0, 3)
		.Add(fRateField, 1, 3)
		.Add(RowLabel("Format:", labelWidth), 0, 4)
		.Add(fFormatField, 1, 4)
		.View();
	BView* scope = BLayoutBuilder::Group<>(B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING, B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
		.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
			.Add(RowLabel("Access:", labelWidth))
			.Add(fLevels[0])
			.Add(fLevels[1])
			.Add(fLevels[2])
			.AddGlue()
		.End()
		.Add(fCurrentOption)
		.Add(fSelectedOption)
		.AddGroup(B_HORIZONTAL, 0)
			.AddStrut(be_control_look->DefaultLabelSpacing() * 4)
			.Add(contextScroll)
		.End()
		.Add(fFrame)
		.View();
	BView* output = BLayoutBuilder::Group<>(B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING, B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
		.Add(fMusic)
		.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
			.Add(RowLabel("File:", labelWidth))
			.Add(fFile)
			.Add(fChoose)
		.End()
		.View();

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(Group("Basic settings", basic))
		.Add(Group("Scope", scope))
		.Add(Group("Output", output))
		.Add(creditsBox)
		.Add(fBar)
		.Add(fStatus)
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(fClose)
			.Add(fStart)
		.End();
	fBar->Hide();
	_Update();
}


FilmWindow::~FilmWindow()
{
	delete fCheck;
	delete fPanel;
}


namespace {

const uint32 kFlushTick = 'FMft';

class FlushView : public BView {
public:
	FlushView(BRect frame, const char* title, const char* text)
		:
		BView(frame, "flush", B_FOLLOW_ALL, B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE),
		fTitle(title),
		fText(text),
		fRunner(NULL)
	{
		SetViewColor(B_TRANSPARENT_COLOR);
	}

	virtual ~FlushView() { delete fRunner; }

	virtual void AttachedToWindow()
	{
		BView::AttachedToWindow();
		fRunner = new BMessageRunner(BMessenger(this), new BMessage(kFlushTick), 40000);
	}

	virtual void MessageReceived(BMessage* message)
	{
		if (message->what == kFlushTick)
			Invalidate();
		else
			BView::MessageReceived(message);
	}

	virtual void Draw(BRect)
	{
		const BRect all = Bounds();
		SetHighColor(4, 12, 16);
		FillRect(all);
		SetHighColor(150, 190, 198);
		StrokeRect(all);
		BFont bold(be_bold_font);
		font_height metrics;
		bold.GetHeight(&metrics);
		SetFont(&bold);
		SetHighColor(240, 246, 248);
		DrawString(fTitle.String(), BPoint(18, 16 + metrics.ascent));
		SetFont(be_plain_font);
		be_plain_font->GetHeight(&metrics);
		SetHighColor(214, 226, 230);
		DrawString(fText.String(), BPoint(18, 40 + metrics.ascent));
		// (the bar: a track, and a blue piece that sweeps along it)
		const BRect track(18, all.bottom - 26, all.right - 18, all.bottom - 14);
		SetHighColor(40, 70, 110);
		FillRoundRect(track, 4, 4);
		const double seconds = static_cast<double>(system_time()) / 1000000.0;
		const double phase = std::fmod(seconds * 0.9, 2.0);
		const double along = phase < 1.0 ? phase : 2.0 - phase;
		const float piece = track.Width() * 0.3f;
		const float left = track.left + static_cast<float>(along) * (track.Width() - piece);
		SetHighColor(70, 150, 255);
		FillRoundRect(BRect(left, track.top, left + piece, track.bottom), 4, 4);
	}

private:
	BString			fTitle;
	BString			fText;
	BMessageRunner*	fRunner;
};

}	// namespace


FlushWindow::FlushWindow(const char* title, const char* text)
	:
	BWindow(BRect(0, 0, 459, 89), title, B_NO_BORDER_WINDOW_LOOK, B_MODAL_ALL_WINDOW_FEEL,
		B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_AVOID_FOCUS | B_NOT_MINIMIZABLE)
{
	AddChild(new FlushView(Bounds(), title, text));
	CenterOnScreen();
}


void
FilmWindow::EndFilm()
{
	const team_id team = fTeam;
	if (team < 0)
		return;
	BMessenger(NULL, team).SendMessage(B_QUIT_REQUESTED);
	for (int i = 0; i < 150; i++) {
		team_info info;
		if (get_team_info(team, &info) != B_OK)
			return;
		snooze(100000);
	}
	kill_team(team);
}


bool
FilmWindow::QuitRequested()
{
	// (the dialog is only put away: the movie that is being made goes on, and the dialog shows how far it is when it comes back)
	SaveSettings();
	if (!IsHidden())
		Hide();
	return false;
}


/** the dialog as it was left: what it was set to the last time (the theme is the one of the flight) */
void
FilmWindow::_RestoreSettings()
{
	auto mark = [](BMenuField* field, int count, auto matches) {
		for (int i = 0; i < count; i++) {
			BMenuItem* item = field->Menu()->ItemAt(i);
			if (item != NULL && item->IsEnabled() && matches(i)) {
				item->SetMarked(true);
				return;
			}
		}
	};
	const BMessage settings = ReadFlowSettings();
	const int length = settings.GetInt32("movie_length", 0), rate = settings.GetInt32("movie_rate", 0), width = settings.GetInt32("movie_width", 0);
	const std::string format = settings.GetString("movie_format", "");
	mark(fLengthField, sizeof(kLengths) / sizeof(kLengths[0]), [&](int i) { return kLengths[i].value == length; });
	mark(fRateField, sizeof(kRates) / sizeof(kRates[0]), [&](int i) { return kRates[i].value == rate; });
	mark(fSizeField, sizeof(kSizes) / sizeof(kSizes[0]), [&](int i) { return kSizes[i].width == width; });
	mark(fFormatField, sizeof(kFormats) / sizeof(kFormats[0]), [&](int i) { return format == kFormats[i].extension; });
	const int frame = settings.GetInt32("movie_time_frame", -1);
	if (frame >= 0 && frame < sen::graph::kTimeFrameCount)
		fFrame->SetValue(frame);
	fMusic->SetValue(settings.GetBool("movie_music", true) ? B_CONTROL_ON : B_CONTROL_OFF);
	const std::string file = settings.GetString("movie_file", "");
	if (!file.empty() && file[0] == '/')
		fFile->SetText(file.c_str());
	fCredits->SetValue(settings.GetBool("movie_credits", false) ? B_CONTROL_ON : B_CONTROL_OFF);
	fCreditsRolling->SetValue(settings.GetBool("movie_credits_rolling", true) ? B_CONTROL_ON : B_CONTROL_OFF);
	const int creditsSeconds = settings.GetInt32("movie_credits_seconds", 0);
	mark(fCreditsLength, sizeof(kCreditLengths) / sizeof(kCreditLengths[0]), [&](int i) { return kCreditLengths[i].value == creditsSeconds; });
	// (the window where it was, if that is still on the screen)
	BPoint place;
	if (settings.FindPoint("movie_window", &place) == B_OK) {
		const BRect screen = BScreen().Frame(), size(place.x, place.y, place.x + Bounds().Width(), place.y + Bounds().Height());
		const BRect shown = size & screen;
		if (shown.IsValid() && shown.Width() >= 120 && shown.Height() >= 80)
			MoveTo(place);
	}
}


void
FilmWindow::SaveSettings()
{
	BMessage settings = ReadFlowSettings();
	for (const char* name : {"movie_length", "movie_rate", "movie_width", "movie_format", "movie_time_frame", "movie_music", "movie_file", "movie_window", "movie_credits", "movie_credits_file",
			"movie_credits_seconds", "movie_credits_rolling"})
		settings.RemoveName(name);
	settings.AddInt32("movie_length", kLengths[MarkedIndex(fLengthField)].value);
	settings.AddInt32("movie_rate", kRates[MarkedIndex(fRateField)].value);
	settings.AddInt32("movie_width", kSizes[MarkedIndex(fSizeField)].width);
	settings.AddString("movie_format", kFormats[MarkedIndex(fFormatField)].extension);
	settings.AddInt32("movie_time_frame", fFrame->Value());
	settings.AddBool("movie_music", fMusic->Value() == B_CONTROL_ON);
	settings.AddString("movie_file", _Path().c_str());
	settings.AddBool("movie_credits", fCredits->Value() == B_CONTROL_ON);
	settings.AddBool("movie_credits_rolling", fCreditsRolling->Value() == B_CONTROL_ON);
	settings.AddInt32("movie_credits_seconds", kCreditLengths[MarkedIndex(fCreditsLength)].value);
	settings.AddPoint("movie_window", Frame().LeftTop());
	WriteFlowSettings(settings);
}


void
FilmWindow::Offer(int theme, bool cycle, uint32_t seed)
{
	if (Busy())
		return;
	fSeed = seed;
	_MarkTheme(theme, cycle);
}


/** the theme of the flight is what the next movie has, Auto-Cycle if the flight has it on (the movie then begins with the theme that plays now) */
void
FilmWindow::_MarkTheme(int theme, bool cycle)
{
	fFlightTheme = std::max(0, std::min(kThemeCount - 1, theme));
	BMenuItem* item = fThemeField->Menu()->ItemAt(cycle ? 0 : kFirstThemeItem + fFlightTheme);
	if (item != NULL)
		item->SetMarked(true);
}


std::string
FilmWindow::_Path() const
{
	return fFile->Text();
}


/** the file name ends in the extension of the chosen format */
void
FilmWindow::_FixExtension()
{
	const int format = MarkedIndex(fFormatField);
	std::string path = _Path();
	const size_t slash = path.rfind('/');
	const size_t dot = path.rfind('.');
	if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
		path = path.substr(0, dot);
	fFile->SetText((path + "." + kFormats[format].extension).c_str());
}


void
FilmWindow::_Update()
{
	const bool busy = Busy();
	for (BMenuField* field : {fThemeField, fLengthField, fSizeField, fRateField, fFormatField})
		field->SetEnabled(!busy);
	fFrame->SetEnabled(!busy);
	fMusic->SetEnabled(!busy);
	fFile->SetEnabled(!busy);
	fChoose->SetEnabled(!busy);
	const bool credits = !busy && fCredits->Value() == B_CONTROL_ON;
	fCredits->SetEnabled(!busy);
	fCreditsLength->SetEnabled(credits);
	fCreditsRolling->SetEnabled(credits);
	// (the dialog that was brought back while a movie is made only closes: the movie is stopped with Stop)
	fClose->SetLabel(busy ? "Close" : "Cancel");
	fStart->SetLabel(busy ? "Stop" : "Render movie");
	fStart->SetMessage(new BMessage(busy ? kStop : kStart));
	for (BCheckBox* level : fLevels)
		level->SetEnabled(!busy);
	const bool selected = fSelectedOption->Value() == B_CONTROL_ON;
	fCurrentOption->SetEnabled(!busy);
	fSelectedOption->SetEnabled(!busy);
	fContextList->SetListEnabled(selected && !busy);
	const bool anything = fLevels[0]->Value() == B_CONTROL_ON || fLevels[1]->Value() == B_CONTROL_ON || fLevels[2]->Value() == B_CONTROL_ON;
	fStart->SetEnabled(busy ? fStopped == 0 : anything && (!selected || !fContextList->Chosen().empty()));
}


/** Flow is started again with the arguments that make a movie: its own file, as a program of its own (not through the roster, which would only bring this Flow to the front) */
bool
FilmWindow::_Launch(const std::string& path)
{
	app_info info;
	if (be_app->GetAppInfo(&info) != B_OK)
		return false;
	BPath executable(&info.ref);
	const int marked = MarkedIndex(fThemeField);
	const bool cycle = marked < kFirstThemeItem;
	const int theme = cycle ? fFlightTheme : marked - kFirstThemeItem;
	const int length = kLengths[MarkedIndex(fLengthField)].value;
	const auto& size = kSizes[MarkedIndex(fSizeField)];
	const int rate = kRates[MarkedIndex(fRateField)].value;
	char dimensions[32], seconds[16], frames[16], themeText[16], seedText[16];
	snprintf(dimensions, sizeof(dimensions), "%dx%d", size.width, size.height);
	if (length > 0)
		snprintf(seconds, sizeof(seconds), "%d", length);
	else
		snprintf(seconds, sizeof(seconds), "all");
	snprintf(frames, sizeof(frames), "%d", rate);
	snprintf(themeText, sizeof(themeText), "%d", theme);
	snprintf(seedText, sizeof(seedText), "%u", static_cast<unsigned>(fSeed));
	std::vector<const char*> arguments = {executable.Path(), "--render", path.c_str(), seconds, dimensions, frames, "--theme", themeText, "--background"};
	if (cycle)
		arguments.push_back("--cycle");
	if (fSeed != 0) {
		arguments.push_back("--seed");
		arguments.push_back(seedText);
	}
	char parentText[16];
	snprintf(parentText, sizeof(parentText), "%d", static_cast<int>(be_app->Team()));
	std::string levels;
	for (int level = 0; level < 3; level++) {
		if (fLevels[level]->Value() == B_CONTROL_ON)
			levels += (levels.empty() ? "" : ",") + std::string(access::Key(static_cast<access::Level>(level)));
	}
	arguments.push_back("--access");
	arguments.push_back(levels.c_str());
	// the chosen contexts; the default context is everything, so with it none is named
	std::vector<std::string> contexts = fSelectedOption->Value() == B_CONTROL_ON ? fContextList->Chosen() : std::vector<std::string>(1, fCurrentContext);
	if (std::find(contexts.begin(), contexts.end(), sen::config::kContextDefault) != contexts.end())
		contexts.clear();
	for (const std::string& context : contexts) {
		arguments.push_back("--context");
		arguments.push_back(context.c_str());
	}
	arguments.push_back("--parent");		// (the program that makes the movie ends it, and finishes the file, when this one is gone)
	arguments.push_back(parentText);
	char sinceText[24];
	const time_t since = fFrame->Since();
	if (since > 0) {
		snprintf(sinceText, sizeof(sinceText), "%lld", static_cast<long long>(since));
		arguments.push_back("--since");
		arguments.push_back(sinceText);
	}
	if (fMusic->Value() != B_CONTROL_ON)
		arguments.push_back("--no-sound");
	char creditsText[16];
	snprintf(creditsText, sizeof(creditsText), "%d", kCreditLengths[MarkedIndex(fCreditsLength)].value);
	if (fCredits->Value() == B_CONTROL_ON) {
		arguments.push_back("--credits");
		arguments.push_back("-");	// (from what the movie shows)
		arguments.push_back(creditsText);
		if (fCreditsRolling->Value() != B_CONTROL_ON)
			arguments.push_back("--still-credits");
	}
	arguments.push_back(NULL);
	const thread_id thread = load_image(static_cast<int32>(arguments.size() - 1), arguments.data(), const_cast<const char**>(environ));
	if (thread < 0)
		return false;
	thread_info threadInfo;
	if (get_thread_info(thread, &threadInfo) != B_OK) {
		kill_thread(thread);
		return false;
	}
	fTeam = threadInfo.team;
	resume_thread(thread);
	return true;
}


/** the bar over the flight (fraction less than 0: away) */
void
FilmWindow::_Overlay(float fraction, const char* text)
{
	BMessage overlay(kFlowFilmOverlay);
	overlay.AddFloat("fraction", fraction);
	overlay.AddString("text", text != NULL ? text : "");
	fFlight.SendMessage(&overlay);
}


void
FilmWindow::_Start()
{
	if (Busy())
		return;
	const std::string path = _Path();
	if (path.empty() || path[0] != '/') {
		fStatus->SetText("Give the file with its whole path, or choose one.");
		return;
	}
	BEntry entry(path.c_str());
	if (entry.Exists()) {
		BAlert* alert = new BAlert("exists", "A file with this name is there already. Replace it?", "Cancel", "Replace", NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
		alert->SetShortcut(0, B_ESCAPE);
		if (alert->Go() != 1)
			return;
	}
	if (!_Launch(path)) {
		fStatus->SetText("The movie could not be started.");
		return;
	}
	SaveSettings();
	fStopped = 0;
	fFinishedByReport = false;
	fBar->Reset();
	fBar->SetMaxValue(100);
	if (fBar->IsHidden())
		fBar->Show();
	fStatus->SetText("Starting" B_UTF8_ELLIPSIS " (the objects are read first)");
	delete fCheck;
	fCheck = new BMessageRunner(BMessenger(this), new BMessage(kCheck), 1000000);
	_Update();
	// the dialog is put away: how far the movie is shows as a bar over the flight (a click on it stops the movie); the dialog comes back only if that fails
	_Overlay(0.0f, "Rendering movie" B_UTF8_ELLIPSIS);
	Hide();
}


void
FilmWindow::_Stop()
{
	if (!Busy() || fStopped != 0)
		return;
	fStopped = system_time();
	BMessenger(NULL, fTeam).SendMessage(B_QUIT_REQUESTED);
	fStatus->SetText("Stopping" B_UTF8_ELLIPSIS " what was made so far is kept.");
	_Overlay(fLastFraction, "Stopped: flushing the buffer to disk" B_UTF8_ELLIPSIS);
	_Update();
}


void
FilmWindow::_Finished(const char* text, bool ok, bool show)
{
	SetTitle("Render movie");
	fTeam = -1;
	fStopped = 0;
	delete fCheck;
	fCheck = NULL;
	// (a dialog that is put away leaves its word over the flight)
	_Overlay(-1.0f, show ? NULL : text);
	if (show && IsHidden())
		Show();
	else if (!show && !IsHidden())
		Hide();
	if (!fBar->IsHidden() && (!ok || !show))
		fBar->Hide();
	fStatus->SetText(show ? text : "");
	_Update();
}


void
FilmWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kStart:
			_Start();
			break;
		case kStop:
			_Stop();
			break;
		case kFormatChanged:
			_FixExtension();
			break;
		case kChoose:
		{
			if (fPanel == NULL) {
				BMessenger target(this);
				fPanel = new BFilePanel(B_SAVE_PANEL, &target, NULL, B_FILE_NODE, false, NULL, NULL, true, true);
			}
			BPath path(_Path().c_str());
			if (path.InitCheck() == B_OK && path.GetParent(&path) == B_OK)
				fPanel->SetPanelDirectory(path.Path());
			const std::string full = _Path();
			const size_t slash = full.rfind('/');
			fPanel->SetSaveText(slash == std::string::npos ? full.c_str() : full.c_str() + slash + 1);
			fPanel->Show();
			break;
		}
		case kCreditsToggled:
		case kContextsChanged:
		case kAccessToggled:
			_Update();
			break;
		case B_SAVE_REQUESTED:
		{
			entry_ref directory;
			const char* name = NULL;
			if (message->FindRef("directory", &directory) == B_OK && message->FindString("name", &name) == B_OK && name != NULL) {
				BPath path(&directory);
				path.Append(name);
				fFile->SetText(path.Path());
				// (the format follows the name that was typed, if the name ends in one that there is)
				const std::string typed = path.Path();
				const size_t dot = typed.rfind('.');
				const std::string extension = dot == std::string::npos ? "" : typed.substr(dot + 1);
				for (size_t i = 0; i < sizeof(kFormats) / sizeof(kFormats[0]); i++) {
					if (extension == kFormats[i].extension)
						fFormatField->Menu()->ItemAt(static_cast<int32>(i))->SetMarked(true);
				}
				_FixExtension();
			}
			break;
		}
		case kFlowFilmProgress:
		{
			const BString state = message->GetString("state", "");
			if (state == "running") {
				const int frames = message->GetInt32("frames", 0), of = message->GetInt32("of", 0), fps = std::max(1, message->GetInt32("fps", 30));
				const float fraction = message->GetFloat("fraction", 0);
				const int done = static_cast<int>(100 * fraction);
				char percent[16];
				snprintf(percent, sizeof(percent), "%d %%", done);
				fBar->SetTo(100 * fraction, NULL, percent);
				// (of a movie of all Contexts, how long it will be is not known until the flight is over)
				BString length;
				length << frames / fps;
				if (of > 0)
					length << " of " << of / fps;
				length << " seconds";
				BString text;
				text << "Rendering movie" B_UTF8_ELLIPSIS " " << length << " (" << done << " %)";
				BString title;
				title << "Render movie " B_UTF8_ELLIPSIS " " << done << " %";
				SetTitle(title.String());
				fStatus->SetText(text.String());
				BString overlay;
				overlay << "Rendering movie" B_UTF8_ELLIPSIS " " << done << " %  (" << length << ")";
				fLastFraction = fraction;
				if (fStopped == 0)
					_Overlay(fLastFraction, overlay.String());
			} else if (state == "done") {
				fFinishedByReport = true;
				// (the movie is made: the dialog stays closed, the flight says so)
				const BPath made(message->GetString("path", ""));
				BString text("Movie rendered: ");
				text << (made.InitCheck() == B_OK ? made.Leaf() : "");
				_Finished(text.String(), true, false);
			} else if (state == "failed") {
				fFinishedByReport = true;
				_Finished(message->GetString("text", "The movie could not be rendered."), false);
			}
			break;
		}
		case kCheck:
		{
			if (!Busy())
				break;
			team_info info;
			if (get_team_info(fTeam, &info) != B_OK) {
				// (it is gone without a word: it was stopped, or it could not start: a second movie program that runs, a crash)
				_Finished(fStopped != 0 ? "Stopped. What was rendered so far is kept." : "The movie program ended without a report.", fStopped != 0);
			} else if (fStopped != 0 && system_time() - fStopped > 10000000) {
				kill_team(fTeam);		// (the program that was started here, and does not answer)
			}
			break;
		}
		default:
			BWindow::MessageReceived(message);
	}
}

}	// namespace flow
}	// namespace sen
