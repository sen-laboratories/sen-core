/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "TypeAppsWindow.h"

#include <sen/SenSettingsForm.h>

#include <Bitmap.h>
#include <Button.h>
#include <ControlLook.h>
#include <Entry.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <Menu.h>
#include <MenuItem.h>
#include <Mime.h>
#include <MimeType.h>
#include <PopUpMenu.h>
#include <Roster.h>
#include <Screen.h>
#include <ScrollView.h>
#include <String.h>
#include <StringView.h>

#include <algorithm>
#include <spdlog/spdlog.h>
#include <vector>

namespace sen {
namespace ui {
namespace {

const uint32 kMsgApply = 'TAap';
const uint32 kMsgPicked = 'TApk';
const uint32 kMsgChooseSelected = 'TAcs';

const char* const kEntitySupertype = "entity";
const char* const kEntityPrefix = "entity/x-vnd.sen-labs.";
const char* const kPluginPrefix = "application/x-vnd.sen-plugin.";
const char* const kNoApplication = "(automatic)";


BString
PreferredApp(const char* type)
{
	char signature[B_MIME_TYPE_LENGTH] = "";
	BMimeType mime(type);
	if (mime.GetPreferredApp(signature) != B_OK)
		return "";
	return signature;
}


BString
AppName(const char* signature)
{
	if (signature == NULL || signature[0] == '\0')
		return kNoApplication;
	entry_ref ref;
	if (be_roster->FindApp(signature, &ref) == B_OK)
		return ref.name;
	return signature;
}


/** a type with its columns: name (with the icon of the type), the chosen application, the description */
class TypeItem : public BListItem {
public:
	TypeItem(const char* type)
		:
		fType(type),
		fCurrent(PreferredApp(type)),
		fChosen(fCurrent),
		fIcon(NULL)
	{
		BMimeType mime(type);
		char text[B_MIME_TYPE_LENGTH] = "";
		if (mime.GetShortDescription(text) == B_OK)
			fName = text;
		else
			fName = type;
		if (mime.GetLongDescription(text) == B_OK)
			fDescription = text;

		// a type that a plugin has: Shoji is suggested, which shows and edits an entity
		if (fCurrent.IStartsWith(kPluginPrefix)) {
			entry_ref shoji;
			fChosen = be_roster->FindApp(sen::settings::form::kShojiSignature, &shoji) == B_OK ? sen::settings::form::kShojiSignature : "";
		}
		fIcon = new BBitmap(BRect(0, 0, B_MINI_ICON - 1, B_MINI_ICON - 1), B_RGBA32);
		if (mime.GetIcon(fIcon, B_MINI_ICON) != B_OK) {
			BMimeType super;
			if (mime.GetSupertype(&super) != B_OK || super.GetIcon(fIcon, B_MINI_ICON) != B_OK) {
				delete fIcon;
				fIcon = NULL;
			}
		}
	}

	virtual ~TypeItem() { delete fIcon; }

	virtual void Update(BView* owner, const BFont* font)
	{
		BListItem::Update(owner, font);
		SetHeight(std::max(Height() + 4, (float) B_MINI_ICON + 4));
	}

	virtual void DrawItem(BView* owner, BRect frame, bool complete)
	{
		owner->SetLowColor(ui_color(IsSelected() ? B_LIST_SELECTED_BACKGROUND_COLOR : B_LIST_BACKGROUND_COLOR));
		owner->FillRect(frame, B_SOLID_LOW);
		owner->SetHighColor(ui_color(IsSelected() ? B_LIST_SELECTED_ITEM_TEXT_COLOR : B_LIST_ITEM_TEXT_COLOR));

		font_height height;
		owner->GetFontHeight(&height);
		const float baseline = frame.top + (frame.Height() - (height.ascent + height.descent)) / 2 + height.ascent;
		const float gap = be_control_look->DefaultLabelSpacing();
		if (fIcon != NULL) {
			const float top = frame.top + (frame.Height() - B_MINI_ICON) / 2;
			owner->SetDrawingMode(B_OP_ALPHA);
			owner->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
			owner->DrawBitmap(fIcon, BPoint(frame.left + gap, top));
			owner->SetDrawingMode(B_OP_COPY);
		}
		owner->SetDrawingMode(B_OP_OVER);
		float left = frame.left + gap + B_MINI_ICON + gap;
		_Draw(owner, fName, left, fNameWidth - (left - frame.left) - gap, baseline);
		// the application, with the arrow that shows that it can be chosen
		left = frame.left + fNameWidth;
		const float arrow = be_plain_font->Size() * 0.6;
		_Draw(owner, AppName(fChosen.String()), left, fAppWidth - arrow - 3 * gap, baseline);
		const float x = left + fAppWidth - arrow - gap;
		const float y = frame.top + frame.Height() / 2 - arrow / 4;
		owner->FillTriangle(BPoint(x, y), BPoint(x + arrow, y), BPoint(x + arrow / 2, y + arrow / 2));
		left = frame.left + fNameWidth + fAppWidth;
		_Draw(owner, fDescription, left, frame.right - left - gap, baseline);
		owner->SetDrawingMode(B_OP_COPY);
	}

	void SetColumns(float name, float app)
	{
		fNameWidth = name;
		fAppWidth = app;
	}

	const BString&	Type() const { return fType; }
	const BString&	Name() const { return fName; }
	const BString&	Current() const { return fCurrent; }
	const BString&	Chosen() const { return fChosen; }
	void			Choose(const char* signature) { fChosen = signature; }
	void			Applied() { fCurrent = fChosen; }

private:
	static void _Draw(BView* owner, BString text, float left, float width, float baseline)
	{
		if (width <= 0)
			return;
		be_plain_font->TruncateString(&text, B_TRUNCATE_END, width);
		owner->DrawString(text.String(), BPoint(left, baseline));
	}

	BString		fType;
	BString		fName;
	BString		fDescription;
	BString		fCurrent;
	BString		fChosen;
	BBitmap*	fIcon;
	float		fNameWidth = 200;
	float		fAppWidth = 150;
};


/** a click in the column of the application (and Space) opens the choice */
class TypeList : public BListView {
public:
	TypeList()
		:
		BListView("types")
	{
	}

	void SetColumns(float name, float app)
	{
		fNameWidth = name;
		fAppWidth = app;
	}

	virtual void MouseDown(BPoint where)
	{
		BListView::MouseDown(where);
		const int32 index = IndexOf(where);
		if (index >= 0 && where.x >= fNameWidth && where.x < fNameWidth + fAppWidth)
			_Ask(index);
	}

	virtual void KeyDown(const char* bytes, int32 numBytes)
	{
		if (numBytes == 1 && bytes[0] == B_SPACE && CurrentSelection() >= 0)
			_Ask(CurrentSelection());
		else
			BListView::KeyDown(bytes, numBytes);
	}

private:
	void _Ask(int32 index)
	{
		BMessage choose(kMsgChooseSelected);
		choose.AddInt32("index", index);
		Window()->PostMessage(&choose);
	}

	float	fNameWidth = 200;
	float	fAppWidth = 150;
};


/** the titles of the columns, above the list */
class Titles : public BView {
public:
	Titles()
		:
		BView("titles", B_WILL_DRAW)
	{
		SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
		font_height height;
		be_bold_font->GetHeight(&height);
		const float line = height.ascent + height.descent + 4;
		SetExplicitMinSize(BSize(B_SIZE_UNSET, line));
		SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, line));
	}

	void SetColumns(float name, float app)
	{
		fNameWidth = name;
		fAppWidth = app;
		Invalidate();
	}

	virtual void Draw(BRect)
	{
		SetFont(be_bold_font);
		SetHighUIColor(B_PANEL_TEXT_COLOR);
		font_height height;
		GetFontHeight(&height);
		const float gap = be_control_look->DefaultLabelSpacing();
		DrawString("Type", BPoint(gap, height.ascent + 2));
		DrawString("Preferred application", BPoint(fNameWidth + 2, height.ascent + 2));
		DrawString("Description", BPoint(fNameWidth + fAppWidth + 2, height.ascent + 2));
	}

private:
	float	fNameWidth = 200;
	float	fAppWidth = 150;
};

}	// namespace


void
TypeAppsWindow::TypesOfPlugins(BStringList* types)
{
	BMessage installed;
	if (BMimeType::GetInstalledTypes(kEntitySupertype, &installed) != B_OK)
		return;
	BString type;
	for (int32 i = 0; installed.FindString("types", i, &type) == B_OK; i++) {
		if (type.IStartsWith(kEntityPrefix) && PreferredApp(type.String()).IStartsWith(kPluginPrefix))
			types->Add(type);
	}
}


TypeAppsWindow::TypeAppsWindow(const BStringList& types)
	:
	BWindow(BRect(0, 0, 100, 100), "Preferred applications", B_TITLED_WINDOW, B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_NOT_ZOOMABLE)
{
	BStringView* intro = new BStringView("intro", "New or changed types of SEN: choose the application that opens them.");
	BStringView* hint = new BStringView("hint", "A plugin is not meant to open files. \"(automatic)\" leaves the choice to the system.");
	intro->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	hint->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	intro->SetTruncation(B_TRUNCATE_END);
	hint->SetTruncation(B_TRUNCATE_END);

	Titles* titles = new Titles();
	TypeList* list = new TypeList();
	fList = list;
	BScrollView* scroll = new BScrollView("scroll", fList, 0, false, true);

	BButton* keep = new BButton("keep", "Keep as they are", new BMessage(B_QUIT_REQUESTED));
	BButton* apply = new BButton("apply", "Apply", new BMessage(kMsgApply));

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_WINDOW_SPACING)
		.Add(intro)
		.Add(hint)
		.AddStrut(B_USE_SMALL_SPACING)
		.AddGroup(B_VERTICAL, 0)
			.Add(titles)
			.Add(scroll, 1.0f)
		.End()
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(keep)
			.Add(apply)
		.End();

	SetDefaultButton(apply);
	AddShortcut('W', B_COMMAND_KEY, new BMessage(B_QUIT_REQUESTED));
	_Add(types);

	// wide enough for the three columns, as tall as the types (up to most of the screen)
	const BRect screen = BScreen(this).Frame();
	const float em = be_plain_font->Size();
	float rows = 0;
	for (int32 i = 0; i < fList->CountItems(); i++)
		rows += em * 1.9;
	const float width = std::min(screen.Width() * 0.8f, em * 66);
	const float height = std::min(screen.Height() * 0.7f, std::max(rows, em * 12) + em * 10);
	ResizeTo(width, height);
	CenterOnScreen();
	list->MakeFocus(true);
}


// adds the types and those that a plugin has; the columns are made as wide as their texts
void
TypeAppsWindow::_Add(const BStringList& types)
{
	BStringList all(types);
	TypesOfPlugins(&all);
	for (int32 i = 0; i < all.CountStrings(); i++) {
		const BString type = all.StringAt(i);
		bool listed = false;
		for (int32 k = 0; k < fList->CountItems() && !listed; k++)
			listed = static_cast<TypeItem*>(fList->ItemAt(k))->Type().ICompare(type) == 0;
		BMimeType mime(type.String());
		if (listed || !mime.IsInstalled())
			continue;
		TypeItem* item = new TypeItem(type.String());
		// (those that a plugin has come first: they are why the window is here)
		int32 place = 0;
		const bool wrong = item->Current().IStartsWith(kPluginPrefix);
		for (; place < fList->CountItems(); place++) {
			const TypeItem* other = static_cast<TypeItem*>(fList->ItemAt(place));
			const bool otherWrong = other->Current().IStartsWith(kPluginPrefix);
			if (wrong != otherWrong ? wrong : item->Name().ICompare(other->Name()) < 0)
				break;
		}
		fList->AddItem(item, place);
	}

	const float gap = be_control_look->DefaultLabelSpacing();
	float name = be_bold_font->StringWidth("Type");
	float app = be_bold_font->StringWidth("Preferred application");
	for (int32 i = 0; i < fList->CountItems(); i++) {
		const TypeItem* item = static_cast<TypeItem*>(fList->ItemAt(i));
		name = std::max(name, be_plain_font->StringWidth(item->Name().String()));
		app = std::max(app, be_plain_font->StringWidth(AppName(item->Chosen().String()).String()));
	}
	name += B_MINI_ICON + 4 * gap;
	app += be_plain_font->Size() + 4 * gap;
	for (int32 i = 0; i < fList->CountItems(); i++)
		static_cast<TypeItem*>(fList->ItemAt(i))->SetColumns(name, app);
	static_cast<TypeList*>(fList)->SetColumns(name, app);
	if (Titles* titles = dynamic_cast<Titles*>(FindView("titles")))
		titles->SetColumns(name, app);
	fList->Invalidate();
}


// the applications that can open the type (plugins are not offered), Shoji first
void
TypeAppsWindow::_Choose(int32 index)
{
	TypeItem* item = static_cast<TypeItem*>(fList->ItemAt(index));
	if (item == NULL)
		return;

	std::vector<BString> signatures;
	auto add = [&signatures](const BString& signature) {
		if (signature.IsEmpty() || signature.IStartsWith(kPluginPrefix))
			return;
		for (const BString& known : signatures) {
			if (known.ICompare(signature) == 0)
				return;
		}
		entry_ref ref;
		if (be_roster->FindApp(signature.String(), &ref) == B_OK)
			signatures.push_back(signature);
	};
	add(sen::settings::form::kShojiSignature);
	add(item->Current());
	BMimeType mime(item->Type().String());
	BMessage supporting;
	if (mime.GetSupportingApps(&supporting) == B_OK) {
		BString signature;
		for (int32 i = 0; supporting.FindString("applications", i, &signature) == B_OK; i++)
			add(signature);
	}

	BPopUpMenu* menu = new BPopUpMenu("applications", false, false);
	auto entry = [menu, index](const char* label, const char* signature, bool marked) {
		BMessage* picked = new BMessage(kMsgPicked);
		picked->AddInt32("index", index);
		picked->AddString("signature", signature);
		BMenuItem* menuItem = new BMenuItem(label, picked);
		menuItem->SetMarked(marked);
		menu->AddItem(menuItem);
	};
	for (const BString& signature : signatures)
		entry(AppName(signature.String()).String(), signature.String(), signature.ICompare(item->Chosen()) == 0);
	menu->AddSeparatorItem();
	entry(kNoApplication, "", item->Chosen().IsEmpty());
	menu->SetTargetForItems(this);
	menu->SetAsyncAutoDestruct(true);

	BPoint mouse;
	uint32 buttons;
	fList->GetMouse(&mouse, &buttons, false);
	BRect row = fList->ItemFrame(index);
	BPoint where(mouse.x, row.top + row.Height() / 2);
	if (!row.Contains(where) || where.x < 0 || where.x > fList->Bounds().right)
		where.x = fList->Bounds().Width() / 3;
	fList->ConvertToScreen(&where);
	menu->Go(where, true, true, true);
}


void
TypeAppsWindow::_Apply()
{
	for (int32 i = 0; i < fList->CountItems(); i++) {
		TypeItem* item = static_cast<TypeItem*>(fList->ItemAt(i));
		if (item->Chosen() == item->Current())
			continue;
		BMimeType mime(item->Type().String());
		// (without a signature the preferred application is taken away)
		status_t result = mime.SetPreferredApp(item->Chosen().IsEmpty() ? NULL : item->Chosen().String());
		if (result != B_OK)
			spdlog::warn("could not set the preferred application of {}: {}", item->Type().String(), strerror(result));
		else
			item->Applied();
	}
}


void
TypeAppsWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kShowTypes:
		{
			BStringList types;
			message->FindStrings("type", &types);
			_Add(types);
			Activate();
			break;
		}
		case kMsgChooseSelected:
			_Choose(message->GetInt32("index", -1));
			break;
		case kMsgPicked:
		{
			const int32 index = message->GetInt32("index", -1);
			TypeItem* item = static_cast<TypeItem*>(fList->ItemAt(index));
			if (item != NULL) {
				item->Choose(message->GetString("signature", ""));
				_Add(BStringList());	// (the column may have to be wider)
				fList->InvalidateItem(index);
			}
			break;
		}
		case kMsgApply:
			_Apply();
			PostMessage(B_QUIT_REQUESTED);
			break;
		default:
			BWindow::MessageReceived(message);
	}
}

}	// namespace ui
}	// namespace sen
