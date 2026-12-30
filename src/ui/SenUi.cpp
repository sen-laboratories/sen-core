/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "SenUi.h"

#include "AboutWindow.h"
#include "CheckWindow.h"
#include "ExchangeWindows.h"
#include "GraphWindow.h"
#include "InfoWindow.h"
#include "MetadataWindow.h"
#include "TypeAppsWindow.h"
#include "QueryFiles.h"
#include "../stats/SenStats.h"

#include "../config/SenConfigHandler.h"
#include "../config/Library.h"
#include "../relations/IdListAttr.h"
#include "../relations/RelationHandler.h"
#include "../server/ProblemReport.h"

#include <algorithm>
#include <sen/Sen.h>
#include <sen/Sensei.h>

#include <Alert.h>
#include <Application.h>
#include <Directory.h>
#include <FindDirectory.h>
#include <Path.h>
#include <Roster.h>
#include <String.h>

#include <ctype.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <Invoker.h>
#include <Message.h>
#include <MimeType.h>
#include <Window.h>

#include <spdlog/spdlog.h>

namespace sen {
namespace ui {

static const uint32 kQuitAnswer = 'SUqa';
/** the server was asked to stop and is still there: it quits (it is not a service of the launch daemon) */
static const uint32 kQuitFallback = 'SUqf';
/** what the user chose when asked how to report a problem */
static const uint32 kReportAnswer = 'SUrp';


SenUi::~SenUi()
{
	delete fQuitFallback;
}


SenUi::SenUi(SenConfigHandler* config, RelationHandler* relations)
	:
	fConfig(config),
	fRelations(relations),
	fQuitFallback(NULL)
{
	fCurrentContext.device = -1;
	fCurrentContext.node = -1;
}


bool
SenUi::Handle(BMessage* message)
{
	switch (message->what) {
		case sen::cmd::kUiShowTypeApps:
			AskAboutTypeApps(BStringList());
			return true;
		case sen::cmd::kUiShowInfo:
			_Show(&fInfo, &SenUi::_MakeInfo, 'IWac');
			return true;
		case sen::cmd::kUiShowMetadata:
			if (message->HasMessenger(sensei::key::kReplyTo))
				_CheckMetadataFor(message);
			else
				_Show(&fMetadata, &SenUi::_MakeMetadata, 'MWac');
			return true;
		case sen::cmd::kUiShowCheck:
			_Show(&fCheck, &SenUi::_MakeCheck, 'CWac');
			return true;
		case sen::cmd::kUiShowExport:
			_Show(&fExport, &SenUi::_MakeExport, 'EXac');
			return true;
		case sen::cmd::kUiShowImport:
			_Show(&fImport, &SenUi::_MakeImport, 'IMac');
			return true;
		case sen::cmd::kUiShowSettings:
			_ShowSettings();
			return true;
		case sen::cmd::kUiSendLog:
			AskToReport(false);
			return true;
		case kReportAnswer:
			_SendReport(message->GetInt32("which", 0));
			return true;
		case sen::cmd::kUiShowAbout:
			_Show(&fAbout, &SenUi::_MakeAbout, 'ABac');
			return true;
		case sen::cmd::kUiOpenObjects:
			_OpenObjects();
			return true;
		case sen::cmd::kUiOpenGraph:
			_OpenGraph(message);
			return true;
		case sen::cmd::kUiOpenClassification:
			_OpenClassification(message);
			return true;
		case sen::cmd::kUiOpenClassified:
			_OpenClassified(message);
			return true;
		case sen::cmd::kUiOpenPlugins:
			_OpenPlugins(message);
			return true;
		case sen::cmd::kUiShowPluginAbout:
			_ShowPluginAbout(message);
			return true;
		case sen::cmd::kUiSetContext:
			_SetContext(message);
			return true;
		case sen::cmd::kUiRequestQuit:
			_AskToQuit();
			return true;
		case kQuitAnswer:
			// the second button is "Quit"
			if (message->GetInt32("which", 0) == 1)
				_Quit();
			return true;
		case sen::cmd::kUiRequestRestart:
			_Restart();
			return true;
		case sen::cmd::kUiRestartAkita:
			_RestartAkita();
			return true;
		case kQuitFallback:
			be_app->PostMessage(B_QUIT_REQUESTED);
			return true;
		case sen::cmd::kUiOpenContexts:
			_OpenContexts();
			return true;
		case sen::cmd::kUiNewContext:
			_NewContext();
			return true;
		case sen::cmd::kUiOpenOntologies:
			_OpenOntologies();
			return true;
		case sen::cmd::kUiOpenOntology:
			_OpenOntology(message);
			return true;
		case sen::cmd::kUiOpenType:
			_OpenType(message);
			return true;
	}
	return false;
}


void
SenUi::CloseWindows()
{
	BMessenger* windows[] = {&fInfo, &fCheck, &fMetadata, &fExport, &fImport, &fAbout, &fGraph, &fTypeApps};
	for (BMessenger& window : fMetadataChecks) {
		if (window.IsValid())
			window.SendMessage(B_QUIT_REQUESTED);
	}
	for (BMessenger* window : windows) {
		if (window->IsValid())
			window->SendMessage(B_QUIT_REQUESTED);
	}
}


void
SenUi::AskAboutTypeApps(const BStringList& types)
{
	if (fTypeApps.IsValid()) {
		BMessage show(TypeAppsWindow::kShowTypes);
		show.AddStrings("type", types);
		if (fTypeApps.SendMessage(&show) == B_OK)
			return;
	}
	// (only when there is something to decide)
	BStringList ofPlugins;
	TypeAppsWindow::TypesOfPlugins(&ofPlugins);
	if (ofPlugins.IsEmpty())
		return;
	TypeAppsWindow* window = new TypeAppsWindow(types);
	window->RemoveShortcut('Q', B_COMMAND_KEY);
	window->AddShortcut('Q', B_COMMAND_KEY, new BMessage(B_QUIT_REQUESTED));
	fTypeApps = BMessenger(window);
	window->Show();
}


// ---- windows

void
SenUi::_Show(BMessenger* window, BWindow* (SenUi::*make)(), uint32 activate)
{
	// one window of a kind: an open one is brought to the front
	if (window->IsValid() && window->SendMessage(activate) == B_OK)
		return;

	BWindow* created = (this->*make)();
	// The shortcut Alt+Q of any window quits the application: for this one it would take the server and the knot with it, so it closes the window (as Alt+W does)
	created->RemoveShortcut('Q', B_COMMAND_KEY);
	created->AddShortcut('Q', B_COMMAND_KEY, new BMessage(B_QUIT_REQUESTED));
	*window = BMessenger(created);
	created->Show();
}


BWindow* SenUi::_MakeInfo() { return new InfoWindow(); }
BWindow* SenUi::_MakeCheck() { return new CheckWindow(); }
BWindow* SenUi::_MakeMetadata() { return new MetadataWindow(fConfig, fRelations, BMessage(sen::cmd::kUiShowMetadata)); }


void
SenUi::_CheckMetadataFor(BMessage* request)
{
	BMessage taken(sen::cmd::kReplyStatus);
	taken.AddInt32(sen::key::kStatus, 200);
	request->SendReply(&taken);

	MetadataWindow* window = new MetadataWindow(fConfig, fRelations, *request);
	window->RemoveShortcut('Q', B_COMMAND_KEY);
	window->AddShortcut('Q', B_COMMAND_KEY, new BMessage(B_QUIT_REQUESTED));
	fMetadataChecks.erase(std::remove_if(fMetadataChecks.begin(), fMetadataChecks.end(), [](const BMessenger& each) { return !each.IsValid(); }),
		fMetadataChecks.end());
	fMetadataChecks.push_back(BMessenger(window));
	// (its thread runs, and it is not seen until it has something to say)
	window->Hide();
	window->Show();
}
BWindow* SenUi::_MakeExport() { return new ExportWindow(fConfig, fRelations); }
BWindow* SenUi::_MakeImport() { return new ImportWindow(fConfig, fRelations); }
/** The settings are shown by the application sen_settings, not by the server: a fault in a form cannot take the server down. It is a single launch application: a second request brings its window to the front. */
void
SenUi::_ShowSettings()
{
	_Report("open SEN Settings", be_roster->Launch(sen::kSettingsSignature));
}
BWindow* SenUi::_MakeAbout() { return new AboutWindow(); }
BWindow* SenUi::_MakeGraph() { return new GraphWindow(fConfig); }


// ---- queries

void
SenUi::_Report(const char* what, status_t result)
{
	if (result != B_OK) {
		spdlog::error("could not {}: {}", what, strerror(result));
		BAlert* alert = new BAlert("SEN", (BString("Couldn't ") << what << ": " << strerror(result)).String(), "OK", NULL, NULL,
			B_WIDTH_AS_USUAL, B_WARNING_ALERT);
		alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
		alert->Go(NULL);
	}
}


void
SenUi::_OpenObjects()
{
	entry_ref query;
	status_t result = MakeQueryFile("SEN objects", (BString(sen::attr::kId) << "==*").String(), &query);
	if (result == B_OK)
		result = OpenInTracker(query);
	_Report("open SEN objects", result);
}


/**
 * The graph of the objects and relations, centred on a file: the one that comes with the message (the SEN key and a double click in Akita), else the one
 * that is selected in the window of Tracker that is active, if there is one (the answer of Akita; a Tracker without SEN does not know the message). A
 * folder, or several files, limit the graph to what they are related to.
 */
void
SenUi::_OpenGraph(const BMessage* message)
{
	BMessage centre(kGraphFocus);
	entry_ref ref;
	for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; i++)
		centre.AddRef("refs", &ref);
	if (!centre.HasRef("refs")) {
		BMessenger tracker("application/x-vnd.Be-TRAK");
		BMessage ask(sen::cmd::kGetSelection), reply;
		if (tracker.IsValid() && tracker.SendMessage(&ask, &reply, 500000, 500000) == B_OK && reply.what == B_REPLY) {
			for (int32 i = 0; reply.FindRef("refs", i, &ref) == B_OK; i++)
				centre.AddRef("refs", &ref);
		}
	}

	_Show(&fGraph, &SenUi::_MakeGraph, 'GWac');
	if (centre.HasRef("refs"))
		fGraph.SendMessage(&centre);
}


/**
 * The folder of the classifications of a type (the Topics): the one of the current context, or, when that has none of the type, the one of the default context.
 */
void
SenUi::_OpenClassification(const BMessage* message)
{
	const char* type = message->GetString(sen::key::kType, "");
	if (type[0] == '\0')
		return;

	BMessage settings;
	fConfig->GetConfig(&settings);
	const BString context(settings.GetString(sen::key::kCurrentContext, sen::config::kContextDefault));
	auto isFilled = [](const entry_ref& ref) { return BDirectory(&ref).CountEntries() > 0; };

	entry_ref folder, shared;
	status_t result = fConfig->GetClassificationDir(context.String(), type, &folder);
	if (result != B_OK || !isFilled(folder)) {
		if (fConfig->GetClassificationDir(sen::config::kContextDefault, type, &shared) == B_OK && isFilled(shared)) {
			folder = shared;
			result = B_OK;
		} else {
			// (nothing of the type yet: the empty folder of the current context, where New makes one)
			result = fConfig->GetClassificationDir(context.String(), type, &folder, true);
		}
	}
	if (result == B_OK)
		result = OpenInTracker(folder);
	_Report("open the classification", result);
}


void
SenUi::_OpenPlugins(const BMessage* message)
{
	// (the signature is what is indexed on every volume, also on those of packages; the plugin type is not: see QueryUtil.h). The columns are
	// those of the plugin type: the version and what the plugins do.
	BString predicate("BEOS:APP_SIG==\"");
	predicate << sensei::kSignaturePattern << "\"";
	BString name("SEN Plugins");
	// with a feature only the plugins that have its flag. Only the known ones: the value goes into the predicate.
	const BString feature(message->GetString(sen::key::kFeature, ""));
	for (const char* known : {sensei::feature::kEnrich, sensei::feature::kExtract, sensei::feature::kIdentify, sensei::feature::kNavigate,
			sensei::feature::kSearch}) {
		if (feature != known)
			continue;
		// (the signature stays first: it is the one that has an index)
		predicate.Prepend("(");
		predicate << ")&&(" << sensei::kFeatureAttrPrefix << ":" << known << "==1)";
		BString label(known);
		label.SetByteAt(0, toupper(label.ByteAt(0)));
		name.SetTo("SEN ");
		name << label << " Plugins";
	}
	entry_ref query;
	status_t result = MakeQueryFile(name.String(), predicate.String(), &query, sen::mime::kPlugin);
	if (result == B_OK)
		result = OpenInTracker(query);
	_Report("open the plugins", result);
}


void
SenUi::_ShowPluginAbout(const BMessage* message)
{
	// a plugin is an application without a window: it is started with the usual message for the About window of an application
	const char* signature = message->GetString(sen::key::kPluginSignature, "");
	if (signature[0] == '\0')
		return;
	BMessage about(B_ABOUT_REQUESTED);
	status_t result = be_roster->Launch(signature, &about);
	_Report("open the plugin's About window", result);
}


void
SenUi::_OpenClassified(const BMessage* message)
{
	entry_ref entity;
	if (message->FindRef("refs", &entity) != B_OK)
		return;

	// with the Shift key held it is made sticky, or not any more: what is made new is put into a sticky classification (see RelationSticky.cpp)
	if (message->GetBool(sen::key::kShift, false)) {
		BNode node(&entity);
		bool sticky = false;
		if (node.ReadAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &sticky, sizeof(sticky)) != sizeof(sticky))
			sticky = false;
		sticky = !sticky;
		ssize_t written = node.WriteAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &sticky, sizeof(sticky));
		_Report(sticky ? "pin the classification as sticky" : "unpin the sticky classification", written == (ssize_t) sizeof(sticky) ? B_OK : (written < 0 ? (status_t) written : B_ERROR));
		return;
	}

	// the folder of the relations of the classification (the files that have it, as the association of the files back to it), as for any file: Akita
	// shows it. Else (the stock Tracker) a query shows the files that have the entity (a label, a topic...) as a target, of an association (SEN:META)
	// or any other relation (SEN:TO)
	status_t result = OpenRelationsInTracker(entity, sen::mime::kAssociationRelation);
	if (result == B_OK) {
		return;
	}
	char id[sen::id::kLength];
	result = fRelations->GetOrCreateId(&entity, id, true);
	if (result == B_OK) {
		BString predicate("(");
		predicate << sen::idlist::ContainsPredicate(sen::attr::kTo, id).c_str() << ") || ("
			<< sen::idlist::ContainsPredicate(sen::attr::kMeta, id).c_str() << ")";
		entry_ref query;
		BString name("Files: ");
		name << entity.name;
		result = MakeQueryFile(name.String(), predicate.String(), &query);
		if (result == B_OK)
			result = OpenInTracker(query);
	}
	_Report("open files for this classification", result);
}


/** The folder of the contexts: where they are (a folder each, with the classifications that belong to it). */
void
SenUi::_OpenContexts()
{
	BPath path;
	status_t result = find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	if (result == B_OK)
		result = path.Append("sen");
	if (result == B_OK)
		result = path.Append(sen::config::kContextsDir);
	if (result == B_OK)
		result = create_directory(path.Path(), 0755);

	entry_ref folder;
	if (result == B_OK)
		result = get_ref_for_path(path.Path(), &folder);
	if (result == B_OK)
		result = OpenInTracker(folder);
	_Report("open the contexts folder", result);
}


/**
 * A new context: the folder of it is made in the folder of the contexts (New Context, New Context 2... the first name that is free), and that folder is shown in Tracker with the new one selected and its
 * name being edited, as a new classification is when it is made from a menu.
 */
static BPath ContextPath(const char* name);
static void SetSticky(const char* context, bool sticky);


void
SenUi::_NewContext()
{
	entry_ref context;
	BString name;
	status_t result = B_FILE_EXISTS;
	for (int number = 1; number < 100 && result == B_FILE_EXISTS; number++) {
		name = "New Context";
		if (number > 1)
			name << " " << number;
		result = fConfig->CreateContext(name.String(), &context);
	}

	if (result == B_OK) {
		// the new context is the one that is meant from now on (and the rename that follows is followed)
		_MakeCurrent(name.String());
		result = OpenInTrackerEditing(context);
	}
	_Report("create a new context", result);
}


/** The folder of a context in the settings. */
static BPath
ContextPath(const char* name)
{
	BPath path;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) == B_OK && path.Append("sen") == B_OK
			&& path.Append(sen::config::kContextsDir) == B_OK && path.Append(name) == B_OK)
		return path;
	return BPath();
}


static void
SetSticky(const char* context, bool sticky)
{
	BPath path = ContextPath(context);
	if (path.InitCheck() != B_OK)
		return;
	BNode node(path.Path());
	if (node.InitCheck() == B_OK)
		node.WriteAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &sticky, sizeof(sticky));
}


/**
 * Choosing a context makes it the current one, and the sticky context lets go (only one is sticky, and it is the one that was locked on purpose).
 * With the Shift key held the context is locked instead: what is made new is put into it (it is made the current one, too); Shift again lets it go.
 */
void
SenUi::_SetContext(const BMessage* message)
{
	const char* name = message->GetString(sen::key::kContext, "");
	if (name[0] == '\0')
		return;

	bool lock = false;
	if (message->GetBool(sen::key::kShift, false) && strcmp(name, sen::config::kContextDefault) != 0) {
		// (the default context is every file: it is not locked)
		bool sticky = false;
		BPath path = ContextPath(name);
		BNode node(path.Path());
		if (node.InitCheck() == B_OK)
			node.ReadAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &sticky, sizeof(sticky));
		SetSticky(name, !sticky);
		lock = !sticky;
		if (!lock)
			return;		// (let go: the current context stays)
	}

	_MakeCurrent(name);
}


/** Makes the context the current one; the sticky ones other than it let go. */
void
SenUi::_MakeCurrent(const char* name)
{
	BPath folder = ContextPath("");
	BDirectory contexts(folder.Path());
	entry_ref ref;
	while (contexts.GetNextRef(&ref) == B_OK) {
		if (strcmp(ref.name, name) != 0)
			SetSticky(ref.name, false);
	}

	BMessage change;
	change.AddString(sen::key::kCurrentContext, name);
	fConfig->UpdateSettings(&change);
	RememberCurrentContext();
	// (an open graph shows or leaves out private things with the context)
	fGraph.SendMessage(GraphWindow::kContextChanged);
}


/** The folder of the current context is known by its node, so that a rename (the new context is renamed right after it was made) is followed. */
void
SenUi::RememberCurrentContext()
{
	fCurrentContext = node_ref();
	fCurrentContext.node = -1;
	BMessage settings;
	fConfig->GetConfig(&settings);
	BPath path = ContextPath(settings.GetString(sen::key::kCurrentContext, sen::config::kContextDefault));
	struct stat st;
	if (path.InitCheck() == B_OK && stat(path.Path(), &st) == 0) {
		fCurrentContext.device = st.st_dev;
		fCurrentContext.node = st.st_ino;
	}
	_ScanContextNames();
}


/** The names of the context folders by their nodes. */
void
SenUi::_ScanContextNames()
{
	fContextNames.clear();
	BDirectory contexts(ContextPath("").Path());
	entry_ref ref;
	while (contexts.GetNextRef(&ref) == B_OK) {
		struct stat st;
		BPath path = ContextPath(ref.name);
		if (path.InitCheck() == B_OK && stat(path.Path(), &st) == 0 && S_ISDIR(st.st_mode))
			fContextNames[st.st_ino] = ref.name;
	}
}


void
SenUi::ContextEntryCreated(const BMessage* monitor)
{
	BPath folder = ContextPath("");
	struct stat st;
	if (folder.InitCheck() == B_OK && stat(folder.Path(), &st) == 0 && monitor->GetInt64("directory", -1) == (int64) st.st_ino)
		_ScanContextNames();
}


/** A folder of the contexts was renamed: if it is the current one, the setting follows it (the name is the one thing that the current context is known by). */
void
SenUi::ContextEntryMoved(const BMessage* monitor)
{
	BPath folder = ContextPath("");
	struct stat st;
	if (folder.InitCheck() != B_OK || stat(folder.Path(), &st) != 0)
		return;

	// any context: its Library follows the name (the Library of a context is the folder that has the name of the context)
	if (monitor->GetInt64("from directory", -1) == (int64) st.st_ino && monitor->GetInt64("to directory", -1) == (int64) st.st_ino) {
		const ino_t node = (ino_t) monitor->GetInt64("node", -1);
		const char* newName = monitor->GetString("name", "");
		const auto known = fContextNames.find(node);
		if (known != fContextNames.end() && newName[0] != '\0' && known->second != newName) {
			BMessage settings;
			fConfig->GetConfig(&settings);
			const status_t moved = sen::library::Rename(settings, known->second.c_str(), newName);
			if (moved == B_OK)
				spdlog::info("the Library of context \"{}\" was renamed to \"{}\"", known->second, newName);
			else if (moved == B_FILE_EXISTS)
				spdlog::warn("the Library of context \"{}\" stays: there is a folder \"{}\" in the Libraries already", known->second, newName);
			else if (moved != B_ENTRY_NOT_FOUND)
				spdlog::warn("could not rename the Library of context \"{}\": {}", known->second, strerror(moved));
		}
		_ScanContextNames();
	}

	if (fCurrentContext.node < 0)
		return;
	if (monitor->GetInt32("device", -1) != fCurrentContext.device || monitor->GetInt64("node", -1) != fCurrentContext.node
			|| monitor->GetInt64("from directory", -1) != (int64) st.st_ino || monitor->GetInt64("to directory", -1) != (int64) st.st_ino)
		return;

	const char* name = monitor->GetString("name", "");
	BMessage settings;
	fConfig->GetConfig(&settings);
	if (name[0] == '\0' || strcmp(name, settings.GetString(sen::key::kCurrentContext, "")) == 0)
		return;
	spdlog::info("the current context was renamed to \"{}\"", name);
	BMessage change;
	change.AddString(sen::key::kCurrentContext, name);
	fConfig->UpdateSettings(&change);
}


// ---- quit

void
SenUi::_AskToQuit()
{
	BAlert* alert = new BAlert("SEN",
		"Quit the SEN server?\n"
		"\n"
		"While it's stopped, copied files keep the original's SEN:ID, which can break relation and "
		"target lookups.",
		"Cancel", "Quit SEN", NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
	alert->SetShortcut(0, B_ESCAPE);
	// (not blocking: the server answers requests of other programs meanwhile)
	alert->Go(new BInvoker(new BMessage(kQuitAnswer), be_app));
}



void
SenUi::AskToReport(bool crashed)
{
	BString text;
	if (crashed)
		text = "The SEN server stopped unexpectedly and has been restarted. Would you like to send a problem report?";
	else
		text = "Create a SEN server log report?";
	text << "\n"
		"\n"
		"The server log, any crash report, and your SEN version details will be bundled into a zip file "
		"on your Desktop. Nothing is sent automatically.\n"
		"\n"
		"Note: the log includes file paths from your computer, so review it before sharing.";
	BAlert* alert = new BAlert("SEN", text.String(), "Cancel", "Open GitHub issue", "Send via email", B_WIDTH_AS_USUAL, B_OFFSET_SPACING,
		crashed ? B_WARNING_ALERT : B_INFO_ALERT);
	alert->SetShortcut(0, B_ESCAPE);
	alert->Go(new BInvoker(new BMessage(kReportAnswer), be_app));
}


/** @p which is the button of the question: 1 a new issue on GitHub, 2 a message in Mail */
void
SenUi::_SendReport(int32 which)
{
	if (which != 1 && which != 2)
		return;
	BPath archive;
	status_t result = sen::report::Pack(&archive);
	if (result != B_OK) {
		_Report("bundle the log", result);
		return;
	}
	if (which == 2) {
		_Report("open Mail", sen::report::WriteMail(archive));
		return;
	}
	result = sen::report::OpenIssue();
	if (result != B_OK) {
		_Report("open the web browser", result);
		return;
	}
	BString text("Attach \"");
	text << archive.Leaf() << "\" from your Desktop to the issue.";
	BAlert* alert = new BAlert("SEN", text.String(), "OK");
	alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
	alert->Go(NULL);
}


/** the text in single quotes for a shell */
static BString
Quoted(const char* text)
{
	BString quoted(text);
	quoted.ReplaceAll("'", "'\\''");
	return BString("'") << quoted << "'";
}


/** The server is a service of the launch daemon, which starts it again when it quits: it has to be stopped as a service. The daemon asks the server to
 *  quit, so this does not wait for it: the command runs on its own. A server that was started by hand is no service, it quits by itself after a moment. */
void
SenUi::_Quit()
{
	BString command("launch_roster stop ");
	command << Quoted(sen::kServerService) << " >/dev/null 2>&1 &";
	system(command.String());

	delete fQuitFallback;
	fQuitFallback = new BMessageRunner(be_app, new BMessage(kQuitFallback), 2000000, 1);
}


/** Restarts the server: it quits, and is started again. As a service of the launch daemon (the server of a package) it is started again by the
 *  daemon, which does it when a service quits (stopping the service with launch_roster would not: it stays idle). One that was started by hand, from a
 *  build, is not: a command of its own, which outlives this server, looks after two seconds whether a server is there, and starts the program that
 *  this is if not. */
void
SenUi::_Restart()
{
	app_info info;
	BString program;
	if (be_app->GetAppInfo(&info) == B_OK)
		program = BPath(&info.ref).Path();

	// (a service is started again by the launch daemon at once: after two seconds it is there. One that was stopped is started, else the program.)
	BString script("sleep 2; hey \"$1\" SCst >/dev/null 2>&1 && exit 0; launch_roster start \"$3\" >/dev/null 2>&1; sleep 1; "
		"hey \"$1\" SCst >/dev/null 2>&1 && exit 0; \"$2\" >/dev/null 2>&1");
	BString command("sh -c ");
	command << Quoted(script.String()) << " sh " << Quoted(sen::kServerSignature) << " " << Quoted(program.String()) << " "
		<< Quoted(sen::kServerService) << " >/dev/null 2>&1 &";
	system(command.String());

	be_app->PostMessage(B_QUIT_REQUESTED);
}


/** Restarts Akita: the command `akita restart` of its package quits the file manager that runs (as a service of the launch daemon) and starts it again, in a command of its own,
 *  which does not wait for it. */
void
SenUi::_RestartAkita()
{
	static const directory_which places[] = {B_SYSTEM_BIN_DIRECTORY, B_USER_BIN_DIRECTORY, B_SYSTEM_NONPACKAGED_BIN_DIRECTORY, B_USER_NONPACKAGED_BIN_DIRECTORY};
	for (directory_which place : places) {
		BPath akita;
		if (find_directory(place, &akita) != B_OK || akita.Append("akita") != B_OK || !BEntry(akita.Path()).Exists())
			continue;
		BString command(Quoted(akita.Path()));
		command << " restart >/dev/null 2>&1 &";
		system(command.String());
		return;
	}
	_Report("restart Akita", B_ENTRY_NOT_FOUND);
}


// ---- ontologies

void
SenUi::_OpenOntologies()
{
	BPath path;
	status_t result = find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	if (result == B_OK)
		result = path.Append("sen");
	if (result == B_OK)
		result = path.Append(sen::config::kOntologiesDir);
	if (result == B_OK)
		result = create_directory(path.Path(), 0755);

	entry_ref folder;
	if (result == B_OK)
		result = get_ref_for_path(path.Path(), &folder);
	if (result == B_OK)
		result = OpenInTracker(folder);
	_Report("open the ontologies folder", result);
}


void
SenUi::_OpenOntology(const BMessage* message)
{
	entry_ref ontology;
	if (message->FindRef("refs", &ontology) != B_OK)
		return;
	_Report("open the ontology", ShowInTracker(ontology));
}


/** A type of an ontology (and one of its attributes) in FileTypes: the one of SEN if it is there and wanted (a setting; it is asked by a message), else the one of Haiku,
 *  started for the type (it cannot be asked for an attribute). */
void
SenUi::_OpenType(const BMessage* message)
{
	const char* type = message->GetString(sen::key::kType, "");
	if (type[0] == '\0')
		return;

	bool useSen = true;
	BMessage settings;
	if (fConfig->GetConfig(&settings) == B_OK)
		useSen = settings.GetBool(sen::key::kUseSenFileTypes, true);

	status_t result;
	entry_ref senFileTypes;
	if (useSen && be_roster->FindApp(sen::kFileTypesSignature, &senFileTypes) == B_OK) {
		BMessenger messenger(sen::kFileTypesSignature);
		if (!messenger.IsValid()) {
			be_roster->Launch(sen::kFileTypesSignature);
			for (int tries = 0; tries < 50 && !messenger.IsValid(); tries++) {
				snooze(100000);
				messenger = BMessenger(sen::kFileTypesSignature);
			}
		}
		BMessage open(sen::cmd::kOpenMimeAttribute);
		open.AddString(sen::key::kMimeType, type);
		const char* attribute = message->GetString(sen::key::kAttributeName, "");
		if (attribute[0] != '\0')
			open.AddString(sen::key::kAttributeName, attribute);
		result = messenger.SendMessage(&open);
	} else {
		// (the roster puts the program in front of the arguments itself; one that runs is only brought to the front)
		const char* arguments[] = {"-type", type};
		result = be_roster->Launch(sen::kHaikuFileTypesSignature, 2, arguments);
		if (result == B_ALREADY_RUNNING)
			result = B_OK;
	}
	_Report("open the file type", result);
}

}	// namespace ui
}	// namespace sen
