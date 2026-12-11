/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <ControlLook.h>
#include <Font.h>
#include <String.h>
#include <ListItem.h>
#include <ListView.h>
#include <Window.h>

#include <string>
#include <vector>

namespace sen {
namespace ui {

/** A row of a list of contexts: the name, in bold for the current context; with a check box that shows whether the row is chosen. */
class ContextItem : public BListItem {
public:
	ContextItem(const std::string& name, bool current, bool checkable)
		:
		BListItem(),
		fName(name),
		fCurrent(current),
		fCheckable(checkable),
		fEnabled(true)
	{
	}

	const std::string& Name() const { return fName; }
	void SetEnabled(bool enabled) { fEnabled = enabled; }

	/** where the check box is in a row of this frame, for the drawing and for the click */
	static BRect
	CheckBoxFrame(BRect frame, const BFont& font)
	{
		font_height height;
		font.GetHeight(&height);
		const float side = ceilf(height.ascent + height.descent) + 2;
		const float left = frame.left + be_control_look->DefaultLabelSpacing() * 2;
		const float top = frame.top + floorf((frame.Height() - side) / 2);
		return BRect(left, top, left + side - 1, top + side - 1);
	}

	virtual void
	Update(BView* owner, const BFont* font)
	{
		BListItem::Update(owner, font);
		font_height height;
		font->GetHeight(&height);
		SetHeight(ceilf(height.ascent + height.descent + height.leading) + be_control_look->DefaultLabelSpacing() * 1.5f);
	}

	virtual void
	DrawItem(BView* owner, BRect frame, bool complete = false)
	{
		const bool enabled = fEnabled;
		rgb_color background = IsSelected() ? ui_color(B_LIST_SELECTED_BACKGROUND_COLOR) : ui_color(B_LIST_BACKGROUND_COLOR);
		rgb_color text = IsSelected() ? ui_color(B_LIST_SELECTED_ITEM_TEXT_COLOR) : ui_color(B_LIST_ITEM_TEXT_COLOR);
		if (!enabled) {
			background = ui_color(B_PANEL_BACKGROUND_COLOR);
			text = tint_color(background, B_DARKEN_2_TINT);
		}
		owner->SetHighColor(background);
		owner->FillRect(frame);

		BFont font;
		owner->GetFont(&font);
		if (fCurrent)
			font.SetFace(B_BOLD_FACE);
		font_height height;
		font.GetHeight(&height);
		float left = frame.left + be_control_look->DefaultLabelSpacing() * 2;
		if (fCheckable) {
			BRect box = CheckBoxFrame(frame, font);
			be_control_look->DrawCheckBox(owner, box, frame, background, (IsSelected() ? BControlLook::B_ACTIVATED : 0) | (enabled ? 0 : BControlLook::B_DISABLED));
			left = CheckBoxFrame(frame, font).right + be_control_look->DefaultLabelSpacing() * 2;
		}
		BString shown(fName.c_str());
		font.TruncateString(&shown, B_TRUNCATE_END, frame.right - left - be_control_look->DefaultLabelSpacing());
		owner->SetFont(&font);
		owner->SetHighColor(text);
		owner->DrawString(shown.String(), BPoint(left, frame.top + floorf((frame.Height() - (height.ascent + height.descent)) / 2) + ceilf(height.ascent)));
	}

private:
	std::string	fName;
	bool		fCurrent;
	bool		fCheckable;
	bool		fEnabled;
};


/**
 * The list of the contexts. With @p multiple every row has a check box that shows whether it is chosen: a click chooses a row alone, Shift and a click chooses the rows from the
 * one that was chosen to the one that is clicked, Command and a click adds a row or takes it away, and so does a click on its check box. Without it one row is chosen. It can be disabled:
 * it is drawn dimmed and takes no click and no key.
 */
class ContextList : public BListView {
public:
	ContextList(const char* name, bool multiple, BMessage* changed)
		:
		BListView(name, multiple ? B_MULTIPLE_SELECTION_LIST : B_SINGLE_SELECTION_LIST),
		fMultiple(multiple),
		fEnabled(true)
	{
		SetSelectionMessage(changed);
	}

	/** the contexts, the one that is current in bold */
	void
	SetContexts(const std::vector<std::string>& names, const std::string& current)
	{
		MakeEmpty();
		for (const std::string& name : names)
		{
			ContextItem* item = new ContextItem(name, name == current, fMultiple);
			item->SetEnabled(fEnabled);
			AddItem(item);
		}
	}

	std::vector<std::string>
	Chosen() const
	{
		std::vector<std::string> chosen;
		for (int32 index = 0; index < CountItems(); index++) {
			if (ItemAt(index)->IsSelected())
				chosen.push_back(static_cast<ContextItem*>(ItemAt(index))->Name());
		}
		return chosen;
	}

	/** make a row the only chosen one */
	void
	Choose(const std::string& name)
	{
		for (int32 index = 0; index < CountItems(); index++) {
			if (static_cast<ContextItem*>(ItemAt(index))->Name() == name) {
				Select(index);
				return;
			}
		}
	}

	void
	SetListEnabled(bool enabled)
	{
		if (fEnabled == enabled)
			return;
		fEnabled = enabled;
		for (int32 index = 0; index < CountItems(); index++)
			static_cast<ContextItem*>(ItemAt(index))->SetEnabled(enabled);
		SetFlags(enabled ? (Flags() | B_NAVIGABLE) : (Flags() & ~B_NAVIGABLE));
		SetViewColor(enabled ? ui_color(B_LIST_BACKGROUND_COLOR) : ui_color(B_PANEL_BACKGROUND_COLOR));
		Invalidate();
	}
	bool IsListEnabled() const { return fEnabled; }

	virtual void
	MouseDown(BPoint where)
	{
		if (!fEnabled)
			return;
		const int32 index = IndexOf(where);
		if (fMultiple && index >= 0) {
			BFont font;
			GetFont(&font);
			if (where.x <= ContextItem::CheckBoxFrame(ItemFrame(index), font).right + be_control_look->DefaultLabelSpacing() * 2) {
				// (the check box: this row is added or taken away, the others stay)
				if (ItemAt(index)->IsSelected())
					Deselect(index);
				else
					Select(index, true);
				return;
			}
		}
		MakeFocus(true);
		BListView::MouseDown(where);
	}

	virtual void
	KeyDown(const char* bytes, int32 numBytes)
	{
		if (fEnabled)
			BListView::KeyDown(bytes, numBytes);
	}

private:
	bool	fMultiple;
	bool	fEnabled;
};

}	// namespace ui
}	// namespace sen
