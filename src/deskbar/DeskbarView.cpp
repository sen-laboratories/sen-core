/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "DeskbarView.h"

#include "../config/Library.h"
#include "../ui/Knot.h"

#include <sen/Sen.h>
#include <sen/SenLookup.h>
#include <sen/SenContexts.h>
#include <sen/SenLibrary.h>
#include <sen/SenKey.h>
#include <sen/SenOntoCore.h>
#include <sen/SenOntoJournal.h>
#include <sen/SenNoteTemplates.h>
#include <sen/Sensei.h>

#include "../stats/SenStats.h"

#include <Bitmap.h>
#include <Menu.h>
#include <MimeType.h>
#include <NodeInfo.h>
#include <Deskbar.h>
#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <MenuItem.h>
#include <Messenger.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Query.h>
#include <Roster.h>
#include <Volume.h>
#include <VolumeRoster.h>
#include <Window.h>

#include <string.h>
#include <strings.h>
#include <time.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace sen {
namespace deskbar {

const char* const kItemName = "sen_server";

/** the most entities of a classification that are listed in its menu, of the current context and of the others each; for the rest there is "More..." with their folder */
static const int32 kMaxEntities = 30;
static const int32 kMaxFolderEntries = 60;


extern "C" _EXPORT BView* instantiate_deskbar_item(float maxWidth, float maxHeight);


BView*
instantiate_deskbar_item(float /*maxWidth*/, float maxHeight)
{
	return new DeskbarView(BRect(0, 0, maxHeight - 1, maxHeight - 1));
}


DeskbarView::DeskbarView(BRect frame)
	:
	BView(frame, kItemName, B_FOLLOW_NONE, B_WILL_DRAW),
	fKnot(NULL),
	fLastButtons(0)
{
	_Init();
}


DeskbarView::DeskbarView(BMessage* archive)
	:
	BView(archive),
	fKnot(NULL),
	fLastButtons(0)
{
	_Init();
}


DeskbarView::~DeskbarView()
{
	delete fKnot;
}


void
DeskbarView::_Init()
{
	fKnot = ui::NewKnotBitmap();
}


DeskbarView*
DeskbarView::Instantiate(BMessage* archive)
{
	if (!validate_instantiation(archive, "sen::deskbar::DeskbarView"))
		return NULL;
	return new DeskbarView(archive);
}


status_t
DeskbarView::Archive(BMessage* archive, bool deep) const
{
	status_t result = BView::Archive(archive, deep);
	if (result == B_OK)
		result = archive->AddString("add_on", sen::kServerSignature);
	if (result == B_OK)
		result = archive->AddString("class", "sen::deskbar::DeskbarView");
	return result;
}


void
DeskbarView::AttachedToWindow()
{
	BView::AttachedToWindow();
	AdoptParentColors();
	if (ViewUIColor() == B_NO_COLOR)
		SetLowColor(ViewColor());
	else
		SetLowUIColor(ViewUIColor());
}


void
DeskbarView::Draw(BRect)
{
	if (fKnot == NULL)
		return;

	// the knot, a little smaller than the height of the Deskbar, in the middle
	BRect bounds(Bounds());
	float size = std::min(bounds.Width(), bounds.Height());
	BRect target(0, 0, size - 1, size - 1);
	target.OffsetTo(bounds.left + (bounds.Width() - size) / 2, bounds.top + (bounds.Height() - size) / 2);

	SetDrawingMode(B_OP_ALPHA);
	SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
	DrawBitmap(fKnot, fKnot->Bounds(), target, B_FILTER_BITMAP_BILINEAR);
	SetDrawingMode(B_OP_COPY);
}


void
DeskbarView::_Send(uint32 command)
{
	BMessage message(command);
	BMessenger(sen::kServerSignature).SendMessage(&message);
}


void
DeskbarView::MouseDown(BPoint where)
{
	fLastButtons = Looper()->CurrentMessage()->GetInt32("buttons", 0);

	if ((fLastButtons & B_SECONDARY_MOUSE_BUTTON) != 0) {
		ConvertToScreen(&where);
		BPopUpMenu* menu = _BuildMenu();
		menu->SetAsyncAutoDestruct(true);
		menu->Go(where, true, true, BRect(where.x - 2, where.y - 2, where.x + 2, where.y + 2), true);
	}
}


void
DeskbarView::MouseUp(BPoint)
{
	// the knot opens the knowledge graph as a list: the query with all the files that have a SEN:ID; with the SEN key (a setting, the standard shortcut key by default) as a graph
	if ((fLastButtons & B_PRIMARY_MOUSE_BUTTON) != 0)
		_Send(sen::SenKeyIsDown() ? sen::cmd::kUiOpenGraph : sen::cmd::kUiOpenObjects);
	fLastButtons = 0;
}


bool
DeskbarView::IsServerCommand(uint32 command)
{
	switch (command) {
		case sen::cmd::kUiShowInfo:
		case sen::cmd::kUiShowMetadata:
		case sen::cmd::kUiShowCheck:
		case sen::cmd::kUiShowExport:
		case sen::cmd::kUiShowImport:
		case sen::cmd::kUiSendLog:
		case sen::cmd::kUiShowSettings:
		case sen::cmd::kUiShowAbout:
		case sen::cmd::kUiRequestQuit:
		case sen::cmd::kUiRequestRestart:
		case sen::cmd::kUiRestartAkita:
		case sen::cmd::kUiOpenOntologies:
		case sen::cmd::kUiOpenOntology:
		case sen::cmd::kUiOpenType:
		case sen::cmd::kUiUpdateOntologies:
		case sen::cmd::kUiOpenObjects:
		case sen::cmd::kUiOpenGraph:
		case sen::cmd::kUiOpenClassification:
		case sen::cmd::kUiOpenClassified:
		case sen::cmd::kUiSetContext:
		case sen::cmd::kUiOpenContexts:
		case sen::cmd::kUiNewContext:
		case sen::cmd::kUiOpenPlugins:
		case sen::cmd::kUiShowPluginAbout:
			return true;
	}
	return false;
}


/** the menu item that starts SEN Flow (a program of its own, started from here like from the Graph window) */
static const uint32 kOpenFlow = 'DBfl';
static const char* const kFlowSignature = "application/x-vnd.sen-labs.sen-flow";


/** the notes plugin, if its package is installed: it has the journal */
static bool
FindNotesPlugin(entry_ref* ref)
{
	static const directory_which kAddOns[] = {B_USER_NONPACKAGED_ADDONS_DIRECTORY, B_USER_ADDONS_DIRECTORY, B_SYSTEM_NONPACKAGED_ADDONS_DIRECTORY, B_SYSTEM_ADDONS_DIRECTORY};
	for (directory_which place : kAddOns) {
		BPath plugin;
		if (find_directory(place, &plugin) != B_OK || plugin.Append("sen/plugins/SenNotes") != B_OK)
			continue;
		BEntry entry(plugin.Path(), true);
		if (entry.Exists())
			return entry.GetRef(ref) == B_OK;
	}
	return false;
}


void
DeskbarView::MessageReceived(BMessage* message)
{
	if (message->what == sensei::cmd::kDailyNote) {
		entry_ref plugin;
		if (FindNotesPlugin(&plugin)) {
			// (with the template of the item that was chosen; the menu itself has none: the default one)
			BMessage today(sensei::cmd::kDailyNote);
			const char* templateName;
			if (message->FindString("template", &templateName) == B_OK)
				today.AddString("template", templateName);
			be_roster->Launch(&plugin, &today);
		}
		return;
	}
	if (message->what == kOpenFlow) {
		// (a second start brings the window of the running one forward)
		be_roster->Launch(kFlowSignature);
		return;
	}
	if (message->what == B_REFS_RECEIVED) {
		// an item of the Library menu: a folder opens in the file manager, a file in its application (this is for the user, not for the server)
		entry_ref ref;
		for (int32 index = 0; message->FindRef("refs", index, &ref) == B_OK; index++)
			be_roster->Launch(&ref);
		return;
	}
	if (!IsServerCommand(message->what)) {
		BView::MessageReceived(message);
		return;
	}

	if (message->what == sen::cmd::kUiOpenClassified || message->what == sen::cmd::kUiSetContext) {
		// with the Shift key the classification or context sticks (or does not any more) instead of opening: the server is told how the key was held now
		BMessage chosen(*message);
		chosen.AddBool(sen::key::kShift, (modifiers() & B_SHIFT_KEY) != 0);
		BMessenger(sen::kServerSignature).SendMessage(&chosen);
		return;
	}

	// the server does it
	BMessenger(sen::kServerSignature).SendMessage(message);
}


// ---- the menu

static BPath
SettingsPath()
{
	BPath path;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) == B_OK)
		path.Append("sen");
	return path;
}


static const float kIconSize = 16;
static const float kIconPadding = 4;


/** A menu item with a small icon in front of its label, as the menus of Tracker have them. The icon is the item's. */
class IconItem : public BMenuItem {
public:
	IconItem(const char* label, BMessage* message, BBitmap* icon)
		:
		BMenuItem(label, message),
		fIcon(icon)
	{
	}

	/** (a menu that can be chosen itself: the message is sent when the item is clicked, as in the menus of Tracker) */
	IconItem(BMenu* submenu, BMessage* message, BBitmap* icon)
		:
		BMenuItem(submenu, message),
		fIcon(icon)
	{
	}

	virtual ~IconItem()
	{
		delete fIcon;
	}

	/** sticky ones are in bold */
	void SetBold(bool bold) { fBold = bold; }

	virtual void GetContentSize(float* width, float* height)
	{
		BMenuItem::GetContentSize(width, height);
		if (fBold && Label() != NULL)
			*width = std::max(*width, be_bold_font->StringWidth(Label()));
		if (fIcon != NULL) {
			*width += kIconSize + kIconPadding;
			*height = std::max(*height, kIconSize + 2);
		}
	}

	virtual void DrawContent()
	{
		if (fIcon != NULL && Menu() != NULL) {
			BPoint where = ContentLocation();
			BRect frame = Frame();
			where.y = frame.top + (frame.Height() - kIconSize) / 2;
			Menu()->SetDrawingMode(B_OP_ALPHA);
			Menu()->DrawBitmap(fIcon, where);
			if (!IsEnabled()) {
				// (greyed like the label: the background is laid over the icon, half through)
				const rgb_color below = Menu()->LowColor();
				Menu()->PushState();
				Menu()->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
				Menu()->SetHighColor(below.red, below.green, below.blue, 160);
				Menu()->FillRect(BRect(where.x, where.y, where.x + kIconSize - 1, where.y + kIconSize - 1));
				Menu()->PopState();
			}
			Menu()->SetDrawingMode(B_OP_COPY);
			Menu()->MovePenBy(kIconSize + kIconPadding, 0);
		}
		if (fBold && Menu() != NULL) {
			BFont normal;
			Menu()->GetFont(&normal);
			Menu()->SetFont(be_bold_font);
			BMenuItem::DrawContent();
			Menu()->SetFont(&normal);
		} else
			BMenuItem::DrawContent();
	}

private:
	BBitmap*	fIcon;
	bool		fBold = false;
};


/** the icon of a file or folder, as Tracker shows it; NULL if there is none */
static BBitmap*
IconOfEntry(const entry_ref& ref)
{
	BBitmap* icon = new BBitmap(BRect(0, 0, kIconSize - 1, kIconSize - 1), B_RGBA32);
	if (BNodeInfo::GetTrackerIcon(&ref, icon, B_MINI_ICON) != B_OK) {
		delete icon;
		return NULL;
	}
	return icon;
}


/** the icon of a MIME type (that of its supertype if it has none of its own); NULL if there is none */
static BBitmap*
IconOfType(const char* type)
{
	BBitmap* icon = new BBitmap(BRect(0, 0, kIconSize - 1, kIconSize - 1), B_RGBA32);
	BMimeType mime(type);
	if (mime.GetIcon(icon, B_MINI_ICON) == B_OK)
		return icon;
	BMimeType super;
	if (mime.GetSupertype(&super) == B_OK && super.GetIcon(icon, B_MINI_ICON) == B_OK)
		return icon;
	delete icon;
	return NULL;
}


/** the icon of a file as the file manager shows it (its own, else the one of its type) */
static BBitmap*
IconOfFile(const entry_ref& ref, const char* type)
{
	BBitmap* icon = new BBitmap(BRect(0, 0, kIconSize - 1, kIconSize - 1), B_RGBA32);
	BNode node(&ref);
	if (BNodeInfo(&node).GetTrackerIcon(icon, B_MINI_ICON) == B_OK)
		return icon;
	delete icon;
	return IconOfType(type);
}


/** The contexts that are set up: the folders in the contexts folder of the settings (the default one first), with their icon; the current one is marked. */
void
DeskbarView::_AddContextMenu(BMenu* menu)
{
	BPath path = SettingsPath();
	std::vector<std::string> names;
	if (path.InitCheck() == B_OK && path.Append(sen::config::kContextsDir) == B_OK) {
		BDirectory directory(path.Path());
		entry_ref ref;
		while (directory.GetNextRef(&ref) == B_OK) {
			BEntry entry(&ref, true);
			if (entry.IsDirectory())
				names.push_back(ref.name);
		}
	}
	std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
	auto defaultContext = std::find(names.begin(), names.end(), sen::config::kContextDefault);
	if (defaultContext != names.end())
		names.erase(defaultContext);
	names.insert(names.begin(), sen::config::kContextDefault);

	// the current one (the default one if none was chosen)
	BString current(sen::config::kContextDefault);
	BPath settingsPath = SettingsPath();
	if (settingsPath.InitCheck() == B_OK && settingsPath.Append(sen::config::kSettingsFile) == B_OK) {
		BFile file(settingsPath.Path(), B_READ_ONLY);
		BMessage settings;
		if (file.InitCheck() == B_OK && settings.Unflatten(&file) == B_OK)
			current = settings.GetString(sen::key::kCurrentContext, sen::config::kContextDefault);
	}

	BMenu* contexts = new BMenu("Context");
	// (a new one first, with a line under it that sets it apart from the contexts that there are: the folder of the contexts opens with it made, and its name is edited)
	contexts->AddItem(new BMenuItem("New" B_UTF8_ELLIPSIS, new BMessage(sen::cmd::kUiNewContext)));
	// (Import and Export work on the contexts: below New)
	contexts->AddItem(new BMenuItem("Import" B_UTF8_ELLIPSIS, new BMessage(sen::cmd::kUiShowImport)));
	contexts->AddItem(new BMenuItem("Export" B_UTF8_ELLIPSIS, new BMessage(sen::cmd::kUiShowExport)));
	contexts->AddSeparatorItem();
	for (const std::string& name : names) {
		BMessage* message = new BMessage(sen::cmd::kUiSetContext);
		message->AddString(sen::key::kContext, name.c_str());
		BBitmap* icon = NULL;
		BPath contextPath(path);
		entry_ref contextRef;
		if (contextPath.Append(name.c_str()) == B_OK && get_ref_for_path(contextPath.Path(), &contextRef) == B_OK)
			icon = IconOfEntry(contextRef);
		if (icon == NULL)
			icon = IconOfType(sen::mime::kContext);
		IconItem* item = new IconItem(name.c_str(), message, icon);
		item->SetMarked(current == name.c_str());
		// (the sticky context is in bold)
		bool sticky = false;
		BPath stickyPath(path);
		BNode stickyNode;
		if (stickyPath.Append(name.c_str()) == B_OK && stickyNode.SetTo(stickyPath.Path()) == B_OK
				&& stickyNode.ReadAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &sticky, sizeof(sticky)) == sizeof(sticky))
			item->SetBold(sticky);
		contexts->AddItem(item);
	}
	contexts->SetTargetForItems(this);
	// (choosing the menu itself opens the folder of the contexts)
	menu->AddItem(new IconItem(contexts, new BMessage(sen::cmd::kUiOpenContexts), IconOfType(sen::mime::kContext)));
}


/** Whether there is a file in this folder or in a folder below it, hidden ones left out: folders alone are nothing to browse. A link counts as a file (it is something to open), it is not followed. */
static bool
HasContent(const entry_ref& folder, int depth = 0)
{
	BDirectory directory(&folder);
	std::vector<entry_ref> folders;
	entry_ref ref;
	while (directory.GetNextRef(&ref) == B_OK) {
		if (ref.name[0] == '.')
			continue;
		BEntry entry(&ref);
		if (!entry.IsDirectory())
			return true;
		folders.push_back(ref);
	}
	// (deeper than this it is taken to have something, rather than to be read to its end)
	if (depth >= 8)
		return !folders.empty();
	for (const entry_ref& each : folders) {
		if (HasContent(each, depth + 1))
			return true;
	}
	return false;
}


/**
 * The contents of a folder as a menu, nested to any depth like the navigation menus of Tracker: the items are made when the menu opens (a folder is not read before it is looked into),
 * the folders first, then the files, hidden ones left out; a folder is a menu again, and choosing it opens the folder; choosing a file opens it. A folder that has no file in it or below it
 * is greyed.
 */
class FolderMenu : public BMenu {
public:
	FolderMenu(const entry_ref& folder, BHandler* target)
		:
		BMenu(folder.name),
		fFolder(folder),
		fTarget(target),
		fFilled(false)
	{
	}

	virtual void AttachedToWindow()
	{
		if (!fFilled)
			_Fill();
		BMenu::AttachedToWindow();
	}

	/** the first item of the menu opens this folder (with a separator after it): the root of all Libraries, in the menu of the Library of a context */
	void SetBrowseRoot(const entry_ref& root)
	{
		fRoot = root;
		fHasRoot = true;
	}

	/** the item for a folder or a file: the icon of the entry, a menu for a folder. The message opens the entry. */
	static BMenuItem* ItemFor(const entry_ref& ref, bool isFolder, BHandler* target)
	{
		BMessage* open = new BMessage(B_REFS_RECEIVED);
		open->AddRef("refs", &ref);
		BBitmap* icon = IconOfEntry(ref);
		BMenuItem* item;
		if (isFolder)
			item = new IconItem(new FolderMenu(ref, target), open, icon);
		else
			item = new IconItem(ref.name, open, icon);
		item->SetTarget(target);
		return item;
	}

private:
	void _Fill()
	{
		fFilled = true;
		if (fHasRoot) {
			BMessage* browse = new BMessage(B_REFS_RECEIVED);
			browse->AddRef("refs", &fRoot);
			BMenuItem* root = new BMenuItem((BString("Browse root") << B_UTF8_ELLIPSIS).String(), browse);
			root->SetTarget(fTarget);
			AddItem(root);
			AddSeparatorItem();
		}
		struct Entry {
			entry_ref	ref;
			bool		folder;
		};
		std::vector<Entry> entries;
		BDirectory directory(&fFolder);
		entry_ref ref;
		while (directory.GetNextRef(&ref) == B_OK) {
			if (ref.name[0] == '.')
				continue;
			BEntry entry(&ref, true);
			entries.push_back(Entry{ref, entry.IsDirectory()});
		}
		std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
			return a.folder != b.folder ? a.folder : strcasecmp(a.ref.name, b.ref.name) < 0;
		});
		int32 listed = 0;
		for (const Entry& entry : entries) {
			if (listed++ >= kMaxFolderEntries)
				break;
			if (entry.folder && !HasContent(entry.ref)) {
				// (the menu is for what is there: a folder without files is shown greyed, with no menu of its own)
				BMenuItem* nothing = new IconItem(entry.ref.name, NULL, IconOfEntry(entry.ref));
				nothing->SetEnabled(false);
				AddItem(nothing);
				continue;
			}
			AddItem(ItemFor(entry.ref, entry.folder, fTarget));
		}
		if (entries.empty()) {
			BMenuItem* empty = new BMenuItem("(empty)", NULL);
			empty->SetEnabled(false);
			AddItem(empty);
		} else if ((int32)entries.size() > kMaxFolderEntries) {
			// (the rest is in the folder: the item opens it)
			BMessage* open = new BMessage(B_REFS_RECEIVED);
			open->AddRef("refs", &fFolder);
			BMenuItem* more = new BMenuItem((BString("More") << B_UTF8_ELLIPSIS).String(), open);
			more->SetTarget(fTarget);
			AddSeparatorItem();
			AddItem(more);
		}
	}

	entry_ref	fFolder;
	BHandler*	fTarget;
	bool		fFilled;
	entry_ref	fRoot;
	bool		fHasRoot = false;
};


/** The Library of the current context as a menu below the contexts: its folders and what is in them, to any depth, after the item that opens the root of all Libraries; choosing the Library itself
 *  opens the folder of this context. A Library that has not been made yet (a context that was made new) is asked of the server, which makes it with the folders for the classifications: without
 *  it the menu would be a dead end. */
void
DeskbarView::_AddLibraryMenu(BMenu* menu)
{
	BMessage settings;
	BPath settingsPath = SettingsPath();
	if (settingsPath.InitCheck() == B_OK && settingsPath.Append(sen::config::kSettingsFile) == B_OK) {
		BFile file(settingsPath.Path(), B_READ_ONLY);
		if (file.InitCheck() != B_OK || settings.Unflatten(&file) != B_OK)
			settings.MakeEmpty();
	}
	BPath folder;
	std::string context;
	entry_ref ref;
	bool found = sen::library::Resolve(settings, NULL, NULL, false, &folder, &context) == B_OK && get_ref_for_path(folder.Path(), &ref) == B_OK
		&& BEntry(&ref, true).IsDirectory();
	// (a Library that is empty is asked of the server as well: it fills it with the folders of the entity types, which are what the menu shows)
	if (found && BDirectory(&ref).CountEntries() == 0)
		sen::library::FolderFor(NULL, &ref);
	if (!found)
		found = sen::library::FolderFor(NULL, &ref) == B_OK && BEntry(&ref, true).IsDirectory();

	// the root of all Libraries (made by the server together with the first Library)
	BPath rootPath;
	entry_ref root;
	const bool hasRoot = sen::library::Root(settings, &rootPath) == B_OK && get_ref_for_path(rootPath.Path(), &root) == B_OK && BEntry(&root, true).IsDirectory();

	if (!found) {
		// (no server to ask: the menu can still open the root)
		BMenuItem* none;
		if (hasRoot) {
			BMessage* open = new BMessage(B_REFS_RECEIVED);
			open->AddRef("refs", &root);
			none = new BMenuItem("Library", open);
			none->SetTarget(this);
		} else {
			none = new BMenuItem("Library", NULL);
			none->SetEnabled(false);
		}
		menu->AddItem(none);
		return;
	}
	BMenuItem* item = FolderMenu::ItemFor(ref, true, this);
	item->Submenu()->SetName("Library");
	item->SetLabel("Library");
	if (hasRoot)
		static_cast<FolderMenu*>(item->Submenu())->SetBrowseRoot(root);
	menu->AddItem(item);
}


/** The types that an ontology provides (the targets of its relations that are types of the MIME database of the user), as MIME types. */
static std::vector<std::string>
TypesOfOntology(const entry_ref& ontology)
{
	std::vector<std::string> types;
	BPath mimeDb;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &mimeDb) != B_OK || mimeDb.Append("mime_db") != B_OK)
		return types;
	const size_t prefix = strlen(mimeDb.Path()) + 1;

	std::vector<entry_ref> targets;
	if (sen::lookup::Targets(ontology, &targets) != B_OK)
		return types;
	for (const entry_ref& target : targets) {
		BPath path(&target);
		if (path.InitCheck() == B_OK && strncmp(path.Path(), mimeDb.Path(), prefix - 1) == 0 && strlen(path.Path()) > prefix)
			types.push_back(path.Path() + prefix);
	}
	return types;
}


/** where a type goes in the list of the types of an ontology: the entities, the relations, the classifications, the meta types, the rest */
static int
TypeGroup(const std::string& type)
{
	static const char* const kGroups[] = {"entity/", "relation/", "classification/", "meta/"};
	for (int i = 0; i < 4; i++) {
		if (type.compare(0, strlen(kGroups[i]), kGroups[i]) == 0)
			return i;
	}
	return 4;
}


/**
 * The menu of a type of an ontology: choosing it opens the type in FileTypes, its items are the attributes (the attribute info of the type), each
 * of which opens the attribute in FileTypes. A type without attributes is an item.
 */
static BMenuItem*
TypeItem(const std::string& type, const std::string& name)
{
	BMessage info;
	BMimeType(type.c_str()).GetAttrInfo(&info);

	BMessage* show = new BMessage(sen::cmd::kUiOpenType);
	show->AddString(sen::key::kType, type.c_str());

	const char* attributeName;
	if (info.FindString("attr:name", 0, &attributeName) != B_OK)
		return new IconItem(name.c_str(), show, IconOfType(type.c_str()));

	BMenu* menu = new BMenu(name.c_str());
	const char* publicName;
	for (int32 index = 0; info.FindString("attr:name", index, &attributeName) == B_OK; index++) {
		if (info.FindString("attr:public_name", index, &publicName) != B_OK || publicName[0] == '\0')
			publicName = attributeName;
		BMessage* open = new BMessage(sen::cmd::kUiOpenType);
		open->AddString(sen::key::kType, type.c_str());
		open->AddString(sen::key::kAttributeName, attributeName);
		menu->AddItem(new IconItem(publicName, open, IconOfType(sen::onto::core::mime::kMimeAttribute)));
	}
	return new IconItem(menu, show, IconOfType(type.c_str()));
}


/**
 * The ontologies are configuration, not what people work with: their menu is next to the settings. It opens the folder with them and brings them up to
 * date with the packages, and has an item for each installed ontology (a file for each in the settings, with its icon): its menu shows it in its folder,
 * and then its types, which show their attributes, as when the ontology is opened down to its relations.
 */
void
DeskbarView::_AddOntologyMenu(BMenu* menu)
{
	BMenu* ontologies = new BMenu("Ontologies");
	ontologies->AddItem(new BMenuItem("Update", new BMessage(sen::cmd::kUiUpdateOntologies)));

	BPath path = SettingsPath();
	std::vector<entry_ref> installed;
	if (path.InitCheck() == B_OK && path.Append(sen::config::kOntologiesDir) == B_OK) {
		BDirectory directory(path.Path());
		entry_ref ref;
		while (directory.GetNextRef(&ref) == B_OK) {
			BEntry entry(&ref, true);
			if (entry.IsFile())
				installed.push_back(ref);
		}
	}
	std::sort(installed.begin(), installed.end(), [](const entry_ref& a, const entry_ref& b) { return strcasecmp(a.name, b.name) < 0; });
	if (!installed.empty())
		ontologies->AddSeparatorItem();

	for (const entry_ref& ref : installed) {
		BMenu* ontology = new BMenu(ref.name);
		BMessage* show = new BMessage(sen::cmd::kUiOpenOntology);
		show->AddRef("refs", &ref);

		// its types, with the names that people read (the short description of the type)
		std::vector<std::pair<std::string, std::string>> named;
		for (const std::string& type : TypesOfOntology(ref)) {
			char shortName[B_MIME_TYPE_LENGTH];
			std::string name = BMimeType(type.c_str()).GetShortDescription(shortName) == B_OK && shortName[0] != '\0'
				? shortName : type.substr(type.find('/') + 1);
			named.push_back({type, name});
		}
		std::sort(named.begin(), named.end(), [](const auto& a, const auto& b) {
			int groupA = TypeGroup(a.first), groupB = TypeGroup(b.first);
			return groupA != groupB ? groupA < groupB : strcasecmp(a.second.c_str(), b.second.c_str()) < 0;
		});
		int lastGroup = -1;
		for (const auto& type : named) {
			int group = TypeGroup(type.first);
			if (group != lastGroup && ontology->CountItems() > 0)
				ontology->AddSeparatorItem();
			lastGroup = group;
			ontology->AddItem(TypeItem(type.first, type.second));
		}
		ontology->SetTargetForItems(this);
		ontologies->AddItem(new IconItem(ontology, show, IconOfEntry(ref)));
	}
	ontologies->SetTargetForItems(this);
	// (choosing the menu itself opens the folder of the ontologies)
	menu->AddItem(new BMenuItem(ontologies, new BMessage(sen::cmd::kUiOpenOntologies)));
}


/**
 * The name of a plugin as the menu shows it: the name only. The short info of the version resource says more ("SEN Akari (Movie Enricher)": the program that it belongs to, what it
 * does), which the menu does not need: it is in the SEN menu already, and the feature is the menu that the plugin is in.
 */
static BString
PluginMenuName(const BString& info)
{
	BString name(info);
	name.Trim();
	for (const char* prefix : {"SENSEI ", "SEN "}) {
		if (name.StartsWith(prefix) && name.Length() > (int32) strlen(prefix)) {
			name.RemoveFirst(prefix);
			break;
		}
	}
	const int32 open = name.FindLast(" (");
	if (open > 0 && name.ByteAt(name.Length() - 1) == ')')
		name.Truncate(open);
	return name.IsEmpty() ? info : name;
}


/**
 * The plugins that are installed, in a submenu for each feature that they offer (Enrich, Extract, Identify, Navigate, Search), by name only: a plugin with several features is in
 * each of them, one without a feature in Other. Choosing the menu itself opens a query with all plugins (with their attributes as columns: the version and what they do), a plugin
 * in a menu shows its About window. Plugins are not configuration of SEN but code, and the version (in the query and the Info window) tells what is installed.
 */
void
DeskbarView::_AddPluginMenu(BMenu* menu)
{
	const std::vector<stats::PluginInfo> installed = stats::GatherPlugins();
	// (the order of the menu: by the name of the feature as it is read)
	const struct { const char* feature; const char* label; } kFeatures[] = {
		{sensei::feature::kEnrich, "Enrich"}, {sensei::feature::kExtract, "Extract"}, {sensei::feature::kIdentify, "Identify"},
		{sensei::feature::kNavigate, "Navigate"}, {sensei::feature::kSearch, "Search"}, {NULL, "Other"},
	};

	BMenu* plugins = new BMenu("Plugins");
	for (const auto& group : kFeatures) {
		BMenu* features = new BMenu(group.label);
		for (const stats::PluginInfo& plugin : installed) {
			const bool offers = group.feature != NULL
				? std::find(plugin.featureList.begin(), plugin.featureList.end(), group.feature) != plugin.featureList.end()
				: plugin.featureList.empty();
			if (!offers)
				continue;
			// (choosing a plugin shows its About window)
			BMessage* open = new BMessage(sen::cmd::kUiShowPluginAbout);
			open->AddString(sen::key::kPluginSignature, plugin.signature.String());
			features->AddItem(new IconItem(PluginMenuName(plugin.name).String(), open, IconOfEntry(plugin.ref)));
		}
		if (features->CountItems() == 0) {
			delete features;
			continue;
		}
		features->SetTargetForItems(this);
		// (choosing the menu of a feature opens the query with the plugins that offer it; "Other" is no feature)
		BMessage* query = NULL;
		if (group.feature != NULL) {
			query = new BMessage(sen::cmd::kUiOpenPlugins);
			query->AddString(sen::key::kFeature, group.feature);
		}
		plugins->AddItem(new BMenuItem(features, query));
	}
	plugins->SetTargetForItems(this);
	// (choosing the menu itself opens the query with all plugins)
	menu->AddItem(new BMenuItem(plugins, new BMessage(sen::cmd::kUiOpenPlugins)));
}


/**
 * Today's page of the journal of the current context, made if there is none yet: choosing the menu itself takes the template of the first rule of the journal's
 * settings that fits now, else the default one (shown in bold); its items are the templates in use. Where a rule asks for a place, which is not looked up for a menu,
 * none is bold.
 */
void
DeskbarView::_AddJournalMenu(BMenu* menu)
{
	entry_ref plugin;
	if (!FindNotesPlugin(&plugin))
		return;
	std::string defaultName;
	const std::vector<sen::note::Template> templates = sen::note::LoadTemplates(&defaultName);

	sen::note::Moment moment;
	const time_t now = time(NULL);
	struct tm parts;
	if (localtime_r(&now, &parts) != NULL)
		moment.hour = parts.tm_hour;
	std::vector<std::string> contexts;
	sen::contexts::List(&contexts, &moment.context);
	moment.placeKnown = false;
	bool unsure = false;
	const std::string byRule = sen::note::TemplateByRules(sen::note::LoadTemplateRules(), templates, moment, &unsure);
	const std::string taken = unsure ? std::string() : (byRule.empty() ? defaultName : byRule);

	const char* type = sen::onto::journal::mime::kJournalEntry;
	BMenu* journal = new BMenu("Journal");
	for (const sen::note::Template& each : templates) {
		if (!each.use && each.name != defaultName && each.name != taken)
			continue;
		BMessage* entry = new BMessage(sensei::cmd::kDailyNote);
		entry->AddString("template", each.name.c_str());
		IconItem* item = new IconItem(sen::note::TemplateLabel(each.name).c_str(), entry, IconOfType(type));
		item->SetBold(each.name == taken);
		journal->AddItem(item);
	}
	// (without the templates of the journal the plugin has its own: there is nothing to choose then)
	if (journal->CountItems() == 0) {
		delete journal;
		menu->AddItem(new IconItem("Journal", new BMessage(sensei::cmd::kDailyNote), IconOfType(type)));
		return;
	}
	journal->SetTargetForItems(this);
	menu->AddItem(new IconItem(journal, new BMessage(sensei::cmd::kDailyNote), IconOfType(type)));
}


/** the context that a classification is kept in (its folder is below that of the context); empty: it is in none */
static std::string
ContextOf(const entry_ref& entity)
{
	BPath contexts = SettingsPath();
	BPath path(&entity);
	if (contexts.InitCheck() != B_OK || contexts.Append(sen::config::kContextsDir) != B_OK || path.InitCheck() != B_OK)
		return std::string();
	const std::string prefix = std::string(contexts.Path()) + "/";
	const std::string full(path.Path());
	if (full.compare(0, prefix.size(), prefix) != 0)
		return std::string();
	const size_t end = full.find('/', prefix.size());
	return end == std::string::npos ? std::string() : full.substr(prefix.size(), end - prefix.size());
}


/**
 * A menu for every type of classification (labels, topics, projects...): choosing the menu opens their folder, its items are the entities, those of the current context first,
 * then those of all others.
 */
void
DeskbarView::_AddClassificationMenus(BMenu* menu)
{
	BMessage installed;
	if (BMimeType::GetInstalledTypes(sen::mime::kClassificationSupertype, &installed) != B_OK)
		return;

	std::vector<std::string> types;
	const char* type;
	for (int32 index = 0; installed.FindString("types", index, &type) == B_OK; index++) {
		// (contexts are special, they have a menu of their own)
		if (strcmp(type, sen::mime::kContext) != 0)
			types.push_back(type);
	}
	std::sort(types.begin(), types.end());

	std::vector<std::string> contexts;
	std::string currentContext;
	sen::contexts::List(&contexts, &currentContext);

	for (const std::string& classification : types) {
		char shortName[B_MIME_TYPE_LENGTH];
		BString name = BMimeType(classification.c_str()).GetShortDescription(shortName) == B_OK && shortName[0] != '\0' ? shortName
			: classification.c_str();
		// (the plural, as in the names of the folders: a quick hack until the MIME type has it)
		if (name.EndsWith("s") || name.EndsWith("x"))
			name << "es";
		else if (name.EndsWith("y") && name.Length() > 1)
			name.Truncate(name.Length() - 1).Append("ies");
		else
			name << "s";

		BMenu* submenu = new BMenu(name.String());
		// (choosing the menu itself opens their folder)
		BMessage* showAll = new BMessage(sen::cmd::kUiOpenClassification);
		showAll->AddString(sen::key::kType, classification.c_str());

		// the entities of the type, on all volumes
		std::vector<entry_ref> entities;
		BVolumeRoster roster;
		BVolume volume;
		while (roster.GetNextVolume(&volume) == B_OK) {
			if (!volume.KnowsQuery() || volume.IsReadOnly())
				continue;
			BQuery query;
			BString predicate("BEOS:TYPE==\"");
			predicate << classification.c_str() << "\"";
			if (query.SetVolume(&volume) != B_OK || query.SetPredicate(predicate.String()) != B_OK || query.Fetch() != B_OK)
				continue;
			entry_ref ref;
			while (query.GetNextRef(&ref) == B_OK) {
				if (!sen::trash::IsInTrash(ref) && !sen::views::IsInRelationViews(ref))	// (what is thrown away, or only shown in a relation view, is not offered)
					entities.push_back(ref);
			}
		}
		std::sort(entities.begin(), entities.end(), [](const entry_ref& a, const entry_ref& b) { return strcasecmp(a.name, b.name) < 0; });

		// those of the current context, and those of all others, with the context that each is in
		std::vector<std::pair<entry_ref, std::string> > here, elsewhere;
		std::map<std::string, int> uses;	// (a name that two contexts have)
		for (const entry_ref& entity : entities) {
			const std::string context = ContextOf(entity);
			(context == currentContext ? here : elsewhere).push_back(std::make_pair(entity, context));
			uses[entity.name]++;
		}

		auto add = [&](const entry_ref& entity, const char* label) {
			// choosing one shows the files that it classifies; with the Shift key it sticks (what is made new is put into it: shown in bold)
			BMessage* classified = new BMessage(sen::cmd::kUiOpenClassified);
			classified->AddRef("refs", &entity);
			IconItem* item = new IconItem(label, classified, IconOfFile(entity, classification.c_str()));
			bool sticky = false;
			BNode node(&entity);
			if (node.ReadAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &sticky, sizeof(sticky)) == sizeof(sticky))
				item->SetBold(sticky);
			submenu->AddItem(item);
		};

		// one of the two parts of the menu: what is not listed is in its folder, "More..." opens it (with several folders, one for each, with the name of the context)
		auto addPart = [&](const std::vector<std::pair<entry_ref, std::string> >& part, bool nameContexts) {
			std::vector<std::pair<entry_ref, std::string> > folders;	// of those that are not listed
			for (size_t i = 0; i < part.size(); i++) {
				const entry_ref& entity = part[i].first;
				const std::string& context = part[i].second;
				if (i < (size_t) kMaxEntities) {
					// (where two have the name, the one of another context says which it is)
					BString label(entity.name);
					if (nameContexts && uses[entity.name] > 1 && !context.empty())
						label << " (" << context.c_str() << ")";
					add(entity, label.String());
					continue;
				}
				BEntry entry(&entity), parent;
				entry_ref folder;
				if (entry.GetParent(&parent) != B_OK || parent.GetRef(&folder) != B_OK)
					continue;
				if (std::none_of(folders.begin(), folders.end(), [&](const std::pair<entry_ref, std::string>& each) { return each.first == folder; }))
					folders.push_back(std::make_pair(folder, context.empty() ? std::string(folder.name) : context));
			}
			if (!folders.empty())
				submenu->AddSeparatorItem();
			for (const std::pair<entry_ref, std::string>& each : folders) {
				BMessage* open = new BMessage(B_REFS_RECEIVED);
				open->AddRef("refs", &each.first);
				BString label("More");
				if (folders.size() > 1)
					label << " in " << each.second.c_str();
				label << B_UTF8_ELLIPSIS;
				submenu->AddItem(new BMenuItem(label.String(), open));
			}
		};

		addPart(here, false);
		if (!here.empty() && !elsewhere.empty())
			submenu->AddSeparatorItem();
		addPart(elsewhere, true);
		submenu->SetTargetForItems(this);
		// (with the icon of the type, as the Context menu has: the type of the entities that are in it)
		menu->AddItem(new IconItem(submenu, showAll, IconOfType(classification.c_str())));
	}
}


/**
 * The target of every item of a menu and of its submenus. BMenu::SetTargetForItems() only does the items of the menu itself, not those of the submenus
 * (BMenuItem has no hand in it): the items of a submenu that were not given a target go to the window of the menu, where nothing handles them (the attributes
 * of a type, in the menu of an ontology, did nothing).
 */
static void
SetTargetOfAllItems(BMenu* menu, BHandler* target)
{
	for (int32 index = 0; index < menu->CountItems(); index++) {
		BMenuItem* item = menu->ItemAt(index);
		item->SetTarget(target);
		if (item->Submenu() != NULL)
			SetTargetOfAllItems(item->Submenu(), target);
	}
}


BPopUpMenu*
DeskbarView::_BuildMenu()
{
	BPopUpMenu* menu = new BPopUpMenu("", false, false);
	menu->SetFont(be_plain_font);

	_AddContextMenu(menu);
	_AddLibraryMenu(menu);
	_AddJournalMenu(menu);
	menu->AddSeparatorItem();

	int32 before = menu->CountItems();
	_AddClassificationMenus(menu);
	if (menu->CountItems() > before)
		menu->AddSeparatorItem();

	// what SEN is made of and knows: the plugins and the ontologies (configuration, next to each other), then the windows about SEN
	_AddPluginMenu(menu);
	_AddOntologyMenu(menu);
	BString ellipsis(B_UTF8_ELLIPSIS);
	menu->AddItem(new BMenuItem((BString("Graph") << ellipsis).String(), new BMessage(sen::cmd::kUiOpenGraph)));
	// (the other way to look at the same graph: flying through it)
	entry_ref flow;
	if (be_roster->FindApp(kFlowSignature, &flow) == B_OK)
		menu->AddItem(new BMenuItem((BString("Flow") << ellipsis).String(), new BMessage(kOpenFlow)));
	menu->AddSeparatorItem();

	menu->AddItem(new BMenuItem((BString("Info") << ellipsis).String(), new BMessage(sen::cmd::kUiShowInfo)));
	menu->AddItem(new BMenuItem((BString("SENricherr") << ellipsis).String(), new BMessage(sen::cmd::kUiShowMetadata)));
	menu->AddItem(new BMenuItem((BString("Check & Repair") << ellipsis).String(), new BMessage(sen::cmd::kUiShowCheck)));
	menu->AddItem(new BMenuItem((BString("Send server log") << ellipsis).String(), new BMessage(sen::cmd::kUiSendLog)));
	menu->AddSeparatorItem();
	menu->AddItem(new BMenuItem("Restart SEN Server", new BMessage(sen::cmd::kUiRequestRestart)));
	// (the file manager of SEN restarts like the server does: a window that shows a stale icon or relation is made again)
	static const directory_which kBin[] = {B_SYSTEM_BIN_DIRECTORY, B_USER_BIN_DIRECTORY, B_SYSTEM_NONPACKAGED_BIN_DIRECTORY, B_USER_NONPACKAGED_BIN_DIRECTORY};
	for (directory_which place : kBin) {
		BPath akita;
		if (find_directory(place, &akita) == B_OK && akita.Append("akita") == B_OK && BEntry(akita.Path()).Exists()) {
			menu->AddItem(new BMenuItem("Restart Akita", new BMessage(sen::cmd::kUiRestartAkita)));
			break;
		}
	}
	menu->AddSeparatorItem();
	menu->AddItem(new BMenuItem((BString("Settings") << ellipsis).String(), new BMessage(sen::cmd::kUiShowSettings)));
	menu->AddItem(new BMenuItem((BString("About") << ellipsis).String(), new BMessage(sen::cmd::kUiShowAbout)));
	menu->AddItem(new BMenuItem("Quit", new BMessage(sen::cmd::kUiRequestQuit)));

	SetTargetOfAllItems(menu, this);
	return menu;
}

}	// namespace deskbar
}	// namespace sen
