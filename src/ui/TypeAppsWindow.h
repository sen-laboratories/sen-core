/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <StringList.h>
#include <Window.h>

class BButton;
class BListView;

namespace sen {
namespace ui {

/**
 * Which application opens the entities of a type. A plugin that is registered before its types are installed is made their preferred application by Haiku (the registrar takes
 * it that a type that a program introduces is its own), so that a file of the type is given to the plugin and not opened. The server asks after the ontologies were installed:
 * the new and changed entity types and those that a plugin has, with the application that the user chooses for each. Nothing changes without "Apply".
 */
class TypeAppsWindow : public BWindow {
public:
	/** brings the window to the front, with the types of the message (`type`) added */
	static const uint32 kShowTypes = 'TAsh';

	/** @param types entity types (full MIME types) that were installed or changed; the ones that a plugin has are added */
	TypeAppsWindow(const BStringList& types);

	virtual void	MessageReceived(BMessage* message);

	/** the entity types of SEN whose preferred application is a plugin: nothing to ask if there is none */
	static void		TypesOfPlugins(BStringList* types);

private:
	void			_Add(const BStringList& types);
	void			_Choose(int32 index);
	void			_Apply();

	BListView*		fList;
};

}	// namespace ui
}	// namespace sen
