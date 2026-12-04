/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * Builds the menu of the item of SEN in the Deskbar (without the Deskbar) and prints it as a tree, then checks the order of the entries:
 * Ontologies above Settings, Restart above Quit, and that the menu of an ontology has its types. Haiku only; the result depends on what is installed.
 */
#include <Application.h>
#include <Menu.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <utility>
#include <vector>

#define private public
#include <sen/SenTypes.h>

#include "../../src/deskbar/DeskbarView.h"
#undef private

static void
Print(BMenu* menu, int depth, std::vector<std::string>* top)
{
	for (int32 i = 0; i < menu->CountItems(); i++) {
		BMenuItem* item = menu->ItemAt(i);
		if (item->Submenu() != NULL)
			printf("%*s%s >\n", depth * 3, "", item->Label());
		else if (item->Label() != NULL)
			printf("%*s%s\n", depth * 3, "", item->Label());
		else
			printf("%*s---\n", depth * 3, "");
		if (depth == 0)
			top->push_back(item->Label() != NULL ? item->Label() : "---");
		if (item->Submenu() != NULL)
			Print(item->Submenu(), depth + 1, top);
	}
}

static int
Index(const std::vector<std::string>& list, const char* label)
{
	for (size_t i = 0; i < list.size(); i++) {
		if (list[i].compare(0, strlen(label), label) == 0)
			return (int) i;
	}
	return -1;
}

/** every item of the menu, with a message: collected from the whole tree */
static void
Messages(BMenu* menu, std::vector<std::pair<std::string, uint32>>* found)
{
	for (int32 i = 0; i < menu->CountItems(); i++) {
		BMenuItem* item = menu->ItemAt(i);
		if (item->Message() != NULL)
			found->push_back({item->Label() != NULL ? item->Label() : "", item->Message()->what});
		if (item->Submenu() != NULL)
			Messages(item->Submenu(), found);
	}
}

int
main()
{
	BApplication app("application/x-vnd.sen-labs.menu-test");
	sen::deskbar::DeskbarView view(BRect(0, 0, 15, 15));
	BPopUpMenu* menu = view._BuildMenu();

	std::vector<std::string> top;
	Print(menu, 0, &top);

	int failed = 0;
	auto check = [&](const char* what, bool ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) failed++; };
	int ontologies = Index(top, "Ontologies"), settings = Index(top, "Settings"), restart = Index(top, "Restart SEN Server"), akita = Index(top, "Restart Akita"), about = Index(top, "About" B_UTF8_ELLIPSIS), quit = Index(top, "Quit");
	int plugins = Index(top, "Plugins"), graph = Index(top, "Graph" B_UTF8_ELLIPSIS), info = Index(top, "Info" B_UTF8_ELLIPSIS),
		check_ = Index(top, "Check & Repair" B_UTF8_ELLIPSIS);
	// Plugins, Ontologies, Graph, a separator, then Info, Check and Settings
	check("Plugins and Ontologies are next to each other, above the windows about SEN", plugins >= 0 && ontologies == plugins + 1
		&& graph == ontologies + 1 && info == graph + 2 && check_ == info + 1 && settings == check_ + 1);
	// Settings, a separator, the restart commands (the server, then Akita if it is installed), a separator, About and Quit
	check("the restart commands follow the separator after Settings", restart == settings + 2 && (akita < 0 || akita == restart + 1));
	check("About is directly above Quit, after a separator that follows the restart commands", about >= 0 && quit == about + 1 && about == (akita < 0 ? restart : akita) + 2);
	BMenuItem* item = menu->ItemAt(ontologies);
	// the menus are items that can be chosen themselves (no "Show all" in them)
	check("Ontologies can be chosen itself and has Update first", item != NULL && item->Message() != NULL && item->Submenu() != NULL
		&& item->Submenu()->CountItems() >= 1 && strcmp(item->Submenu()->ItemAt(0)->Label(), "Update") == 0);
	// the ontologies have a menu each, with their types, which show their attributes (the result depends on what is installed)
	bool types = false, attributes = false;
	if (item != NULL && item->Submenu() != NULL) {
		for (int32 i = 1; i < item->Submenu()->CountItems(); i++) {
			BMenu* ontology = item->Submenu()->SubmenuAt(i);
			if (ontology == NULL)
				continue;
			for (int32 j = 0; j < ontology->CountItems(); j++) {
				types = types || ontology->ItemAt(j)->Label() != NULL;
				BMenu* type = ontology->SubmenuAt(j);
				attributes = attributes || (type != NULL && type->CountItems() > 0 && ontology->ItemAt(j)->Message() != NULL);
			}
		}
	}
	check("the ontologies show their types", types);
	check("a type shows its attributes", attributes);
	// the semantic types of an ontology (the registry) are in its menu, with their attributes
	sen::types::Registry registry;
	bool semantic = true, anySemantic = false;
	for (const sen::types::Type& type : registry.All()) {
		if (type.abstract || type.ontology.empty() || item == NULL || item->Submenu() == NULL)
			continue;
		BMenu* ontology = NULL;
		for (int32 i = 1; i < item->Submenu()->CountItems(); i++) {
			if (item->Submenu()->ItemAt(i)->Label() != NULL && type.ontology == item->Submenu()->ItemAt(i)->Label())
				ontology = item->Submenu()->SubmenuAt(i);
		}
		BMenuItem* typeItem = ontology == NULL ? NULL : ontology->FindItem(type.title.empty() ? type.id.c_str() : type.title.c_str());
		anySemantic = true;
		semantic = semantic && typeItem != NULL;
	}
	check("the semantic types are in the menu of their ontology", semantic);
	if (!anySemantic)
		printf("     (no semantic types are installed)\n");
	// the plugins: the menu itself opens the query with all of them, each plugin has an item (the result depends on what is installed)
	BMenuItem* pluginItem = menu->ItemAt(plugins);
	check("Plugins can be chosen itself", pluginItem != NULL && pluginItem->Message() != NULL && pluginItem->Submenu() != NULL);
	// the contexts are listed, the global one first, each with a message that sets it
	BMenuItem* context = menu->ItemAt(Index(top, "Context"));
	check("the Context menu lists the contexts, the default one first",
		context != NULL && context->Submenu() != NULL && context->Submenu()->CountItems() >= 1
		&& strcmp(context->Submenu()->ItemAt(0)->Label(), "default") == 0 && context->Submenu()->ItemAt(0)->Message() != NULL);
	// the view only passes messages on to the server (it has no other handler): every message of every item has to be one that it knows
	std::vector<std::pair<std::string, uint32>> messages;
	Messages(menu, &messages);
	bool known = !messages.empty();
	for (const auto& message : messages) {
		if (!sen::deskbar::DeskbarView::IsServerCommand(message.second)) {
			printf("     the view does not pass on the message of \"%s\"\n", message.first.c_str());
			known = false;
		}
	}
	check("the view passes on the message of every item of the menu", known);
	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	delete menu;
	return failed == 0 ? 0 : 1;
}
