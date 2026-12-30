/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2024-2026 SEN Labs e.U.
 */

#include <sen/SenPrivacy.h>
#include <sen/SenRelationViews.h>
#include <sen/Sen.h>
#include <sen/SenAttributes.h>
#include <sen/SenOntoCore.h>
#include <sen/SenSettingsForm.h>
#include <sen/SenVersion.h>
#include "Cli.h"
#include "Enrichment.h"
#include "ProblemReport.h"
#include "../config/CoreSettings.h"
#include "../config/Library.h"
#include "../deskbar/DeskbarView.h"
#include "SenServer.h"
#include "Scripting.h"
#include "Reply.h"
#include "../plugins/PluginChannels.h"
#include "../relations/RelationHandler.h"
#include "../relations/SenDuplicates.h"
#include "../stats/SenIndices.h"
#include "../ui/FileTypesLink.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <fs_index.h>

#include <sys/stat.h>

#include <algorithm>
#include <dirent.h>
#include <map>
#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include <Alert.h>
#include <AppFileInfo.h>
#include <Invoker.h>
#include <Looper.h>
#include <Deskbar.h>
#include <Directory.h>
#include <Entry.h>
#include <FindDirectory.h>
#include <MimeType.h>
#include <NodeMonitor.h>
#include <Path.h>
#include <Resources.h>
#include <Roster.h>
#include <String.h>
#include <VolumeRoster.h>
#include <Volume.h>
#include <spdlog/spdlog.h>

#include "../migrations/Migrations.h"


/** sent by the timer that waits for the Deskbar */
static const uint32 kRetryDeskbar = 'SDbr';
static const uint32 kIdsWritten = 'SDid';
/** sent when the ontologies should be brought up to date (by the timer), and by the thread that did it */
static const uint32 kUpdateOntologies = 'SOnu';
static const uint32 kOntologiesUpdated = 'SOnd';
/** some time after new types were installed: the question which application opens them */
static const uint32 kAskAboutTypes = 'SOat';
/** an optional migration has something to do and the user is to be asked; the answer of the user; the step that was run for a yes */
static const uint32 kMigrationQuestion = 'SMqu';
static const uint32 kMigrationAnswer = 'SMan';
static const uint32 kMigrationRan = 'SMrn';

/**
 * A package is activated some time after its file arrived (and the server is not told when): the update is repeated for a while.
 * It does nothing when the ontologies are up to date.
 */
static const bigtime_t kPackageUpdateInterval = 4000000;
static const int32 kPackageUpdateCount = 8;

/** finds the ontology installer of the ontology packages */
static bool FindOntologyInstaller(BPath* path)
{
	static const directory_which places[] = {
		B_SYSTEM_BIN_DIRECTORY, B_USER_BIN_DIRECTORY, B_SYSTEM_NONPACKAGED_BIN_DIRECTORY, B_USER_NONPACKAGED_BIN_DIRECTORY
	};
	for (directory_which place : places) {
		if (find_directory(place, path) == B_OK && path->Append("sen_oni") == B_OK && BEntry(path->Path()).Exists())
			return true;
	}
	return false;
}

/** runs the installer, in the worker of the server (it talks to this server to relate the ontologies to their types); the message that it returns tells the server how it went */
static BMessage* RunOntologyUpdate(bool force)
{
	int32 result = 0;
	BPath installer;
	bool found = FindOntologyInstaller(&installer);
	BString ontologyLog;
	if (found) {
		// the output goes to a log that helps when ontologies do not show up
		BPath log;
		BString command;
		command << "'" << installer.Path() << "' --update";
		if (force)
			command << " --force";
		if (find_directory(B_USER_SETTINGS_DIRECTORY, &log) == B_OK && log.Append("sen/ontologies-update.log") == B_OK)
			command << " > '" << log.Path() << "' 2>&1";
		result = system(command.String());
		ontologyLog = log.Path();
	} else {
		spdlog::debug("no ontology installer (sen_oni) found, ontologies are not updated");
	}
	BMessage* done = new BMessage(kOntologiesUpdated);
	done->AddBool("installer", found);
	done->AddInt32("result", result);
	// the entity types that were installed (the installer says so for each): the server asks about the application of those that need it
	FILE* file = ontologyLog.IsEmpty() ? NULL : fopen(ontologyLog.String(), "r");
	if (file != NULL) {
		static const char* const kInstalled = "successfully installed MIME type ";
		char line[512];
		while (fgets(line, sizeof(line), file) != NULL) {
			BString text(line);
			if (!text.StartsWith(kInstalled))
				continue;
			text.Remove(0, strlen(kInstalled));
			text.Trim();
			if (text.EndsWith("."))
				text.Truncate(text.Length() - 1);
			if (text.StartsWith("entity/"))
				done->AddString("type", text);
		}
		fclose(file);
	}
	return done;
}

/**
 * The steps that make the data of the user what this version expects (migrations/Migrations.h), in the worker of the server: they look at all the SEN
 * objects, and the server is not held up.
 */
static BMessage* RunMigrations(SenConfigHandler* config)
{
	sen::migration::VersionStore store;
	store.read = [config]() -> int32 {
		BMessage settings;
		return config->GetConfig(&settings) == B_OK ? settings.GetInt32(sen::migration::kDataVersionKey, 0) : 0;
	};
	store.write = [config](int32 version) -> status_t {
		BMessage change;
		change.AddInt32(sen::migration::kDataVersionKey, version);
		return config->UpdateSettings(&change);
	};
	sen::migration::Run(store, false);

	// An optional step (it adds to what other programs keep) that has something to do is a question for the user, and the first one is asked now.
	BMessage settings;
	config->GetConfig(&settings);
	for (const sen::migration::OptionalStep& step : sen::migration::OptionalSteps()) {
		BString setting(sen::migration::kOptionalPrefix);
		setting << step.name;
		if (settings.GetInt32(setting.String(), sen::migration::kOptionalToAsk) != sen::migration::kOptionalToAsk)
			continue;
		sen::migration::Counts counts = step.run(true);
		if (counts.changed <= 0)
			continue;
		BMessage* question = new BMessage(kMigrationQuestion);
		question->AddString("step", step.name);
		question->AddInt32("count", counts.changed);
		return question;
	}
	return NULL;	// (no result to tell)
}

/** remembers what the user said about an optional step */
static void
RecordOptional(SenConfigHandler* config, const char* step, int32 state)
{
	BMessage change;
	change.AddInt32((BString(sen::migration::kOptionalPrefix) << step).String(), state);
	config->UpdateSettings(&change);
}

/** runs an optional step for real, in the worker; the message tells the server how many files it changed */
static BMessage*
RunOptionalStep(SenConfigHandler* config, BString name)
{
	for (const sen::migration::OptionalStep& step : sen::migration::OptionalSteps()) {
		if (name != step.name)
			continue;
		sen::migration::Counts counts = step.run(false);
		// (a step that could not change everything is asked again at the next start: what it did stays, a second run adds the rest)
		if (counts.failed == 0)
			RecordOptional(config, step.name, sen::migration::kOptionalDone);
		BMessage* done = new BMessage(kMigrationRan);
		done->AddString("step", name);
		done->AddInt32("changed", counts.changed);
		done->AddInt32("failed", counts.failed);
		return done;
	}
	return NULL;
}

int main(int argc, char* argv[])
{
	// the options that print information and exit (--version, --info, --types, --check): without starting the server
	int exitCode = RunCommandLine(argc, argv);
	if (exitCode >= 0)
		return exitCode;

	spdlog::set_pattern("[%H:%M:%S.%e] [%^%l%$] %v");
	sen::report::StartLog();
	if (const char* level = getenv("SEN_LOG_LEVEL"))
		spdlog::set_level(spdlog::level::from_str(level));

	SenServer* app = new(std::nothrow) SenServer();
    status_t status = app->InitCheck();
	if (status != B_OK) {
        fprintf(stderr, "failed to start SEN Server: %s\n", strerror(status));
		return status;
    }

	app->Run();

	delete app;
	return 0;
}

SenServer::SenServer() : BApplication(sen::kServerSignature)
{
	// setup feature-specific handlers for initializing SEN modules and later redirecting messages appropriately
    relationHandler  = new RelationHandler();
    senConfigHandler = new SenConfigHandler();
    relationHandler->SetConfig(senConfigHandler);
    fUi = new sen::ui::SenUi(senConfigHandler, relationHandler);
    fDeskbarRetry = NULL;
    fDeskbarTries = 0;
    fIdsWrittenRunner = NULL;
    fWorker = new sen::ui::Worker("sen server work", B_NORMAL_PRIORITY);
    fOntologyTimer = NULL;
    fOntologyUpdating = false;
    fOntologyPending = false;
    fOntologyForce = false;
    fTypesTimer = NULL;

	// watch all mounted volumes for new entries to ensure that copies get their own SEN:ID, and be told about volumes that
	// are mounted later
	BVolumeRoster volRoster;
	BVolume volume;
	while (volRoster.GetNextVolume(&volume) == B_OK)
		WatchVolume(volume.Device());

	watch_node(NULL, B_WATCH_MOUNT, this);

	// (the folders of the packages are on the boot volume, which is watched above)
	const directory_which packageFolders[] = { B_SYSTEM_PACKAGES_DIRECTORY, B_USER_PACKAGES_DIRECTORY };
	for (directory_which folder : packageFolders) {
		BPath packagesPath;
		node_ref packagesRef;
		if (find_directory(folder, &packagesPath) == B_OK && BDirectory(packagesPath.Path()).GetNodeRef(&packagesRef) == B_OK)
			fPackagesDirs.push_back(packagesRef);
	}
}

bool SenServer::IsPackagesDir(dev_t device, ino_t directory) const
{
	for (const node_ref& ref : fPackagesDirs) {
		if (ref.device == device && ref.node == directory)
			return true;
	}
	return false;
}

void SenServer::WatchVolume(dev_t device)
{
	BVolume volume(device);
	if (volume.InitCheck() != B_OK || ! volume.KnowsQuery() || ! volume.KnowsAttr() || volume.IsReadOnly())
		return;

	EnsureIndices(device);

	status_t result = watch_volume(device, B_WATCH_NAME | B_WATCH_ATTR, this);
	if (result != B_OK) {
		spdlog::error("failed to watch volume {}: {}", (int)device, strerror(result));
	}
}

void SenServer::EnsureIndices(dev_t device)
{
	// the type of a file is queried for the entities of a kind (the sticky classifications): Haiku has the index on its boot volume only
	if (fs_create_index(device, "BEOS:TYPE", B_STRING_TYPE, 0) == 0)
		spdlog::info("created index BEOS:TYPE on volume {}", (int)device);

	for (unsigned i = 0; i < sen::onto::core::kIndexCount; i++) {
		const sen::onto::core::Index& index = sen::onto::core::kIndices[i];
		if (fs_create_index(device, index.name, sen::IndexTypeOf(index.type), 0) == 0) {
			spdlog::info("created index {} on volume {}", index.name, (int)device);
		} else if (errno != B_FILE_EXISTS) {
			spdlog::error("failed to create index {} on volume {}: {}", index.name, (int)device, strerror(errno));
		}
	}
}

SenServer::~SenServer()
{
    fWorker->Finish();
    delete fDeskbarRetry;
    delete fIdsWrittenRunner;
    delete fOntologyTimer;
    delete fTypesTimer;
    delete fUi;
    spdlog::info("Goodbye:)");
    stop_watching(this);
}

void SenServer::ReadyToRun()
{
    status_t status = senConfigHandler->Init();
    if (status != B_OK) {
        // critical, abort
        spdlog::critical("critical error, aborting.");
        Quit();
    }

    fUi->RememberCurrentContext();

    // the data that older versions made: renamed relation types and the like
    fWorker->Post([config = senConfigHandler]() { return RunMigrations(config); }, BMessenger(this));

    // the relations that were installed before there was a navigator for them (or a navigator for all relations)
    relationHandler->AssignMissingNavigators();

    InstallDeskbarItem();
    UpdateFileTypesLink();

    // the launch daemon starts a server that crashed again right away: that is when to ask about it
    if (sen::report::FindNewCrash())
        fUi->AskToReport(true);

    // ontologies that came with packages while the server was not running
    ScheduleOntologyUpdate(2000000, 1);

    BApplication::ReadyToRun();
}

/** The FileTypes of SEN in the Preferences menu of the Deskbar if it is installed and wanted (also when packages come and go). */
void SenServer::UpdateFileTypesLink()
{
    BMessage settings;
    bool wanted = true;
    if (senConfigHandler->GetConfig(&settings) == B_OK)
        wanted = settings.GetBool(sen::key::kUseSenFileTypes, true);
    sen::ui::ApplyFileTypesLink(wanted);
}

void SenServer::InstallDeskbarItem()
{
    // (for tests: a server that is started next to the Deskbar of a system that has another version of it must not load a second image of its views into
    // the Deskbar)
    if (getenv("SEN_NO_DESKBAR") != NULL)
        return;

    BDeskbar deskbar;
    if (!deskbar.IsRunning()) {
        // the server can be started before the Deskbar (the launch daemon starts both): try again for a while
        if (fDeskbarRetry == NULL && fDeskbarTries == 0)
            fDeskbarRetry = new BMessageRunner(this, new BMessage(kRetryDeskbar), 3000000, 20);
        return;
    }
    delete fDeskbarRetry;
    fDeskbarRetry = NULL;
    fDeskbarTries = 0;
    // an item that is there is the one of a server that did not quit properly, or of an older version of the program: it is replaced
    if (deskbar.HasItem(sen::deskbar::kItemName))
        deskbar.RemoveItem(sen::deskbar::kItemName);

    // the item is loaded from this program (it has instantiate_deskbar_item), the Deskbar asks for the file
    app_info info;
    status_t status = GetAppInfo(&info);
    if (status == B_OK)
        status = deskbar.AddItem(&info.ref);
    if (status != B_OK)
        spdlog::warn("could not add the SEN item to the Deskbar: {}", strerror(status));
}

void SenServer::ScheduleOntologyUpdate(bigtime_t delay, int32 count)
{
    delete fOntologyTimer;
    fOntologyTimer = new BMessageRunner(this, new BMessage(kUpdateOntologies), delay, count);
}

void SenServer::AskAboutTypesLater()
{
    delete fTypesTimer;
    BMessage ask(kAskAboutTypes);
    fTypesTimer = new BMessageRunner(BMessenger(this), &ask, 15000000, 1);
}

void SenServer::StartOntologyUpdate()
{
    // (packages come and go: the FileTypes of SEN may have been installed or removed)
    UpdateFileTypesLink();
    if (fOntologyUpdating) {
        fOntologyPending = true;
        return;
    }
    const bool force = fOntologyForce;
    if (fWorker->Post([force]() { return RunOntologyUpdate(force); }, BMessenger(this)) != B_OK) {
        spdlog::warn("could not start the ontology update");
        return;
    }
    fOntologyUpdating = true;
    fOntologyPending = false;
    fOntologyForce = false;
}

void SenServer::NoteCreated(dev_t device, ino_t node)
{
    // (a build or an unpacked archive makes thousands of files: the list is kept short, and a copy of a big file can take many minutes to get its attributes)
    static const size_t kMaxCreated = 50000;
    static const bigtime_t kKeep = 30 * 60 * 1000000LL;
    const bigtime_t now = system_time();
    if (fCreatedNodes.size() >= kMaxCreated) {
        for (auto it = fCreatedNodes.begin(); it != fCreatedNodes.end();) {
            if (now - it->second > kKeep)
                it = fCreatedNodes.erase(it);
            else
                ++it;
        }
        if (fCreatedNodes.size() >= kMaxCreated)
            return;
    }
    fCreatedNodes[std::make_pair(device, node)] = now;
}

void SenServer::NoteIdWritten(dev_t device, ino_t directory, ino_t node)
{
    // (an id that the server gave a file itself, and what the repair of the indices writes again, is nobody's copy)
    if (sen::duplicates::TakeOwnIdWrite(device, node))
        return;
    if (sen::stats::RepairRunning())
        return;
    // Only a file that was made while we watched can be a copy that gets its attributes: this is the second half of that pair. (An id that is written to a file that was there
    // before could be the original being written again; nobody can tell, and Check & Repair names such duplicates.)
    auto created = fCreatedNodes.find(std::make_pair(device, node));
    if (created == fCreatedNodes.end())
        return;
    fCreatedNodes.erase(created);
    fIdsWritten.insert(std::make_tuple(device, directory, node));
    if (fIdsWrittenRunner == NULL) {
        BMessage tick(kIdsWritten);
        fIdsWrittenRunner = new BMessageRunner(BMessenger(this), &tick, 300000, 1);
    }
}

void SenServer::HandleIdsWritten()
{
    delete fIdsWrittenRunner;
    fIdsWrittenRunner = NULL;
    std::set<std::tuple<dev_t, ino_t, ino_t> > written;
    written.swap(fIdsWritten);
    if (written.empty())
        return;

    // The worker: finding a file by its node in its directory reads the directory, and every id is looked up on all volumes. One pass over a directory for all its files.
    fWorker->Post([written]() -> BMessage* {
        dev_t device = -1;
        ino_t directory = 0;
        std::map<ino_t, bool> wanted;
        std::vector<entry_ref> found;
        auto scan = [&]() {
            if (wanted.empty())
                return;
            node_ref dirRef;
            dirRef.device = device;
            dirRef.node = directory;
            BDirectory dir(&dirRef);
            if (dir.InitCheck() == B_OK) {
                char buffer[4096];
                int32 count;
                while ((count = dir.GetNextDirents((dirent*)buffer, sizeof(buffer), 100)) > 0 && !wanted.empty()) {
                    dirent* entry = (dirent*)buffer;
                    while (count-- > 0) {
                        if (wanted.erase(entry->d_ino) > 0)
                            found.push_back(entry_ref(device, directory, entry->d_name));
                        entry = (dirent*)((char*)entry + entry->d_reclen);
                    }
                }
            }
            wanted.clear();
        };
        for (const auto& item : written) {
            if (std::get<0>(item) != device || std::get<1>(item) != directory) {
                scan();
                device = std::get<0>(item);
                directory = std::get<1>(item);
            }
            wanted[std::get<2>(item)] = true;
        }
        scan();

        for (const entry_ref& ref : found)
            sen::duplicates::MakeCopyNew(ref);
        return NULL;
    }, BMessenger(this));
}

void SenServer::RemoveDeskbarItem()
{
    if (getenv("SEN_NO_DESKBAR") != NULL)
        return;

    // The Deskbar answers synchronously and there is no time limit in BDeskbar: a Deskbar that is busy or stuck in a menu kept the server here for good (and the
    // launch daemon waits for the server when it stops the service). A thread asks, the server waits for it a few seconds at most.
    auto done = std::make_shared<std::promise<void> >();
    std::future<void> finished = done->get_future();
    std::thread([done]() {
        BDeskbar deskbar;
        if (deskbar.IsRunning() && deskbar.HasItem(sen::deskbar::kItemName))
            deskbar.RemoveItem(sen::deskbar::kItemName);
        done->set_value();
    }).detach();
    if (finished.wait_for(std::chrono::seconds(3)) != std::future_status::ready)
        spdlog::warn("the Deskbar did not answer: quitting with the item of SEN still in it (it goes away with the Deskbar or at the next start)");
}

bool SenServer::QuitRequested()
{
    fUi->CloseWindows();
    const bool quit = BApplication::QuitRequested();
    if (quit) {
        // Nothing may keep the server alive from here on (a thread that is stuck in a query or a plugin, a lock that is never freed): after a time that is
        // plenty for the orderly end it leaves anyway. A server that does not quit was seen: the launch daemon waited for it, and so did the shell command.
        std::thread([]() {
            std::this_thread::sleep_for(std::chrono::seconds(15));
            spdlog::error("the server did not end 15 seconds after it was asked to quit: leaving");
            spdlog::shutdown();
            _exit(0);
        }).detach();
        sen::plugin::Finish();
        // (the knot stays when the server does not quit: nobody must find a server without its knot)
        RemoveDeskbarItem();
    }
    return quit;
}

BHandler* SenServer::ResolveSpecifier(BMessage* message, int32 index, BMessage* specifier, int32 form, const char* property)
{
	if (sen::scripting::Owns(message, index, specifier, form, property))
		return this;
	return BApplication::ResolveSpecifier(message, index, specifier, form, property);
}


status_t SenServer::GetSupportedSuites(BMessage* data)
{
	status_t status = sen::scripting::AddSuite(data);
	return status == B_OK ? BApplication::GetSupportedSuites(data) : status;
}


void SenServer::MessageReceived(BMessage* message)
{
	// scripting: the own suite, and what every application answers
	if (sen::scripting::Handle(message, relationHandler, senConfigHandler))
		return;
	if (message->what == B_GET_PROPERTY || message->what == B_SET_PROPERTY || message->what == B_COUNT_PROPERTIES
			|| message->what == B_GET_SUPPORTED_SUITES || message->what == B_EXECUTE_PROPERTY) {
		BApplication::MessageReceived(message);
		return;
	}

	if (message->what == kMigrationQuestion) {
		// (only the one step that there is for now: its question is told in words here)
		BString question;
		int32 count = message->GetInt32("count", 0);
		question << "SEN found " << (int) count << (count == 1 ? " contact" : " contacts") << " from the People app.\n\n"
			<< "SEN can add standard attributes (name, email, phone, homepage, and groups) so SEN and Shoji can work with them. "
			<< "Your existing People data stays untouched — People, Mail, and other apps will continue working as before.\n\n"
			<< "Add these attributes now?";
		BAlert* alert = new BAlert("SEN", question.String(), "Not now", "Never", "Add attributes", B_WIDTH_AS_USUAL, B_OFFSET_SPACING, B_INFO_ALERT);
		alert->SetShortcut(0, B_ESCAPE);
		BMessage* answer = new BMessage(kMigrationAnswer);
		answer->AddString("step", message->GetString("step", ""));
		alert->Go(new BInvoker(answer, BMessenger(this)));
		return;
	}
	if (message->what == kMigrationAnswer) {
		BString step(message->GetString("step", ""));
		int32 which = message->GetInt32("which", 0);
		if (which == 2) {
			fWorker->Post([config = senConfigHandler, step]() { return RunOptionalStep(config, step); }, BMessenger(this));
		} else if (which == 1) {
			RecordOptional(senConfigHandler, step.String(), sen::migration::kOptionalDeclined);
			spdlog::info("migration {}: declined, it is not asked again", step.String());
		} else {
			spdlog::info("migration {}: not now, it is asked again at the next start", step.String());
		}
		return;
	}
	if (message->what == kMigrationRan) {
		spdlog::info("migration {}: {} changed, {} failed", message->GetString("step", ""), (int) message->GetInt32("changed", 0),
			(int) message->GetInt32("failed", 0));
		return;
	}

	if (message->what == kIdsWritten) {
		HandleIdsWritten();
		return;
	}

	if (message->what == kRetryDeskbar) {
		fDeskbarTries++;
		InstallDeskbarItem();
		return;
	}

	if (message->what == kUpdateOntologies) {
		StartOntologyUpdate();
		return;
	}
	if (message->what == kOntologiesUpdated) {
		fOntologyUpdating = false;
		int32 result = message->GetInt32("result", -1);
		if (!message->GetBool("installer", false))
			spdlog::debug("ontology update skipped: no installer");	// (not an error, e.g. while developing)
		else if (result == 0)
			spdlog::debug("ontology update done");
		else
			spdlog::warn("the ontology update ended with {} (see sen/ontologies-update.log in the settings)", result);
		// (packages arrive one after the other and the update is repeated: the question waits until it is quiet)
		BString type;
		for (int32 i = 0; message->FindString("type", i, &type) == B_OK; i++) {
			if (!fNewTypes.HasString(type))
				fNewTypes.Add(type);
		}
		if (message->HasString("type"))
			AskAboutTypesLater();
		if (fOntologyPending)
			StartOntologyUpdate();
		return;
	}
	if (message->what == kAskAboutTypes) {
		if (fOntologyUpdating) {
			AskAboutTypesLater();
			return;
		}
		delete fTypesTimer;
		fTypesTimer = NULL;
		fUi->AskAboutTypeApps(fNewTypes);
		fNewTypes.MakeEmpty();
		return;
	}
	// the menu: now, not when a package changes
	// (the menu asks for the whole check: the installer does nothing when it finds that nothing changed since its last complete update, and a person who chooses Update wants it looked at)
	if (message->what == sen::cmd::kUiUpdateOntologies) {
		fOntologyForce = true;
		ScheduleOntologyUpdate(200000, 1);
		return;
	}

	// the menu in the Deskbar: windows, queries, quitting (no reply)
	if (fUi->Handle(message))
		return;

	BMessage* reply = new BMessage();
	status_t result;

	switch (message->what) {
		case sen::cmd::kCoreInfo:
		{
		 	result = B_OK;
		 	reply->what = sen::cmd::kReplyInfo;
		 	// get info from resource
            app_info appInfo;
            be_app->GetAppInfo(&appInfo);

            BFile file(&appInfo.ref, B_READ_ONLY);
            BAppFileInfo appFileInfo(&file);

            if (appFileInfo.InitCheck() == B_OK)
            {
                version_info versionInfo;
                if (appFileInfo.GetVersionInfo(&versionInfo, B_APP_VERSION_KIND) == B_OK) {
                    BString info(versionInfo.short_info);
                    BString version;
                    version << versionInfo.major << "." << versionInfo.middle << "." << versionInfo.minor;
                    // (the version as it is installed: 1.0.0-beta.7-6, with the stage and the revision of the package)
                    const BString full = sen::VersionText(versionInfo, appInfo.ref);
                    info << " " << full;
                    reply->AddString("versionText", full.String());

                    reply->AddString("info", info.String());
                    reply->AddString("shortDescription", versionInfo.short_info);
                    reply->AddString("longDescription", versionInfo.long_info);
                    reply->AddString("version", version);
                    reply->AddInt32("versionMajor", versionInfo.major);
                    reply->AddInt32("versionMiddle", versionInfo.middle);
                    reply->AddInt32("versionVariety", versionInfo.variety);
                    reply->AddInt32("versionInternal", versionInfo.internal);
                    break;
                }
            }
            reply->AddString(sen::key::kDetail, "Couldn't read app info from resource.");
		 	break;
		}
		case sen::cmd::kCoreStatus:
		{
		 	result = B_OK;
		 	reply->what = sen::cmd::kReplyStatus;

		 	reply->AddString("state", "operational");
		 	reply->AddBool("healthy", true);

		 	break;
		}
        case sen::cmd::kCoreTest:
		{
            result = B_OK;
            reply->what = sen::cmd::kCoreTest;

            spdlog::debug("TSID test...");
            BPath path;
            if (find_directory(B_SYSTEM_TEMP_DIRECTORY, &path) != B_OK)
            {
                spdlog::error("could not find user settings directory, falling back to /tmp.");
                path.SetTo("/tmp");
            }
            path.Append("sen");
            BDirectory outputDir;
            result = outputDir.CreateDirectory(path.Path(), NULL);
            if (result != B_OK && result != B_FILE_EXISTS) {
                spdlog::error("failed to set up test directory: {}", strerror(result));
                break;
            }
            outputDir.SetTo(path.Path());
            BFile file;
            int32 numFiles = message->GetInt32("count", 1000);

            // create some temp files and ensure they are unique
            for (int32 i = 0; i < numFiles; i++) {
                BString tsidString = relationHandler->GenerateId();
                const char* tsid = tsidString.String();
                spdlog::debug("TSID: {}", tsid);
                result = file.SetTo(&outputDir, tsid, B_CREATE_FILE);
                if (result == B_OK) {
                    result = file.Flush();
                } else {
                    if (result == B_FILE_EXISTS) {
                        spdlog::error("test FAILED, ID {} not unique!", tsid);
                    } else {
                        spdlog::error("aborting test, internal error: {}", strerror(result));
                    }
                    break;
                }
                file.Unset();
            }
            reply->AddBool("testPassed", result == B_OK);
            break;
        }
        case sen::cmd::kQueryRefForId:
        {
            result = B_OK;
            BString id;
            entry_ref ref;

            // TODO: support arrays like in sen::cmd::kQueryIdForRef, needs slight refactoring
            if ((result = message->FindString(sen::attr::kId, &id)) == B_OK) {
                if ((result = relationHandler->QueryForUniqueSenId(id.String(), &ref)) == B_OK) {
                    reply->AddRef("ref", new entry_ref(ref.device, ref.directory, ref.name));
                }
            }
            break;
        }
        case sen::cmd::kQueryIdForRef:
        {
            type_code   type;
            int32       count;

            result = message->GetInfo("refs", &type, &count);
            if (result != B_OK || type != B_REF_TYPE) {
                spdlog::error("unexpected type / missing refs parameter!");
                result = B_BAD_VALUE;
                break;
            }

            char        id[sen::id::kLength];
            entry_ref   ref;
            bool        createIfMissing = message->GetBool("createIfMissing");

            for (int i = 0; i < count; i++) {
                if ((result = message->FindRef("refs", i, &ref)) == B_OK) {
                    result = relationHandler->GetOrCreateId(&ref, id, createIfMissing);
                    if (result == B_OK) {
                        reply->AddString("ids", id);
                    }
                } // ignore not found or failed queries, caller will get valid result or no result
            }
            break;
        }
        case B_NODE_MONITOR:
        {
            result = B_OK;
            int32 opcode;

            if (message->FindInt32("opcode", &opcode) == B_OK) {
                switch (opcode) {
                    case B_DEVICE_MOUNTED: {
                        dev_t device;
                        if (message->FindInt32("new device", &device) == B_OK) {
                            spdlog::info("volume {} mounted", (int)device);
                            WatchVolume(device);
                        }
                        break;
                    }
                    case B_ATTR_CHANGED: {
                        // the id of a file is written (a copy gets the attributes of its original: Tracker, cp, a restored backup): is it shared?
                        if (strcmp(message->GetString("attr", ""), sen::attr::kId) == 0
                                && message->GetInt32("cause", B_ATTR_CHANGED) != B_ATTR_REMOVED) {
                            NoteIdWritten(message->GetInt32("device", -1), message->GetInt64("directory", 0), message->GetInt64("node", 0));
                        }
                        break;
                    }
                    case B_ENTRY_REMOVED: {
                        // a package that left can have brought an ontology
                        BString name = message->GetString("name", "");
                        if (IsPackagesDir(message->GetInt32("device", -1), message->GetInt64("directory", -1))
                                && name.EndsWith(".hpkg"))
                            ScheduleOntologyUpdate(kPackageUpdateInterval, kPackageUpdateCount);
                        break;
                    }
                    case B_ENTRY_MOVED: {
                        fUi->ContextEntryMoved(message);
                        // packages are moved into place when they have been downloaded or are changed
                        BString name = message->GetString("name", "");
                        dev_t device = message->GetInt32("device", -1);
                        if ((IsPackagesDir(device, message->GetInt64("to directory", -1))
                                    || IsPackagesDir(device, message->GetInt64("from directory", -1)))
                                && name.EndsWith(".hpkg"))
                            ScheduleOntologyUpdate(kPackageUpdateInterval, kPackageUpdateCount);
                        break;
                    }
                    case B_ENTRY_CREATED: {
                        fUi->ContextEntryCreated(message);
                        entry_ref ref;
                        BString name;

                        message->FindString("name", &name);
                        message->FindInt32("device", &ref.device);
                        message->FindInt64("directory", &ref.directory);
                        ref.set_name(name);

                        // a package that arrived can bring an ontology (it is active a moment later)
                        if (IsPackagesDir(ref.device, ref.directory)) {
                            if (name.EndsWith(".hpkg"))
                                ScheduleOntologyUpdate(kPackageUpdateInterval, kPackageUpdateCount);
                            break;
                        }

                        BNode node(&ref);
                        BPath path(&ref);

                        // The node of the new file is remembered: if a SEN:ID is written to it next, it is a copy (B_ATTR_CHANGED below; Tracker and cp make the file first and
                        // copy its attributes after it).
                        {
                            int64 createdNode = 0;
                            if (message->FindInt64("node", &createdNode) == B_OK)
                                NoteCreated(ref.device, (ino_t) createdNode);
                        }

                        // Every file that is made while a private context is current, or inside a restricted or private folder, is that, too (it is only ever raised: what came with
                        // a level keeps a stricter one). Folders are left as they are: a private folder makes all that is in it private, and the folders of a context and of its
                        // Library are made whenever they are first needed. The files of relation views stand for others and are not stamped.
                        if (node.IsFile() && !sen::views::IsInRelationViews(ref))
                            sen::privacy::Stamp(ref);

                        // A file that has an id the moment it appears was made with its attributes (a move from another volume, a restore): the same pair in one step.
                        char id[sen::id::kLength];
                        if (relationHandler->GetOrCreateId(&ref, id) != B_OK)
                            break;
                        sen::duplicates::MakeCopyNew(ref);
                        break;
                    }
                }
            }
            break;
        }
        // Config - redirect to SenConfigHandler, except for trivial case
        case sen::cmd::kConfigGet:
        {
            senConfigHandler->GetConfig(reply);
            break;
        }
        // the settings of the server, for the settings window (sen_settings)
        case sen::cmd::kCoreSettings:
        case sen::cmd::kCoreSettingsSet:
        {
            result = B_OK;
            // (the server's own settings, or what all plugins share)
            const char* scope = message->GetString(sen::key::kScope, sen::key::kScopeCore);
            const bool plugins = strcmp(scope, sen::key::kScopePlugins) == 0;
            const bool enrich = strcmp(scope, sen::key::kScopeEnrich) == 0;
            if (message->what == sen::cmd::kCoreSettingsSet) {
                BMessage changes;
                std::vector<std::string> refused;
                result = message->FindMessage(sen::settings::form::kFieldSettings, &changes);
                if (result == B_OK) {
                    result = plugins ? sen::core::ApplyPluginSettings(senConfigHandler, changes, &refused)
                        : enrich ? sen::core::ApplyEnrichSettings(senConfigHandler, changes, &refused)
                        : sen::core::ApplySettings(senConfigHandler, changes, &refused);
                }
                if (!refused.empty()) {
                    std::string detail = "Refused: ";
                    for (size_t i = 0; i < refused.size(); i++)
                        detail += (i > 0 ? ", " : "") + refused[i];
                    reply->AddString(sen::key::kDetail, detail.c_str());
                }
            }
            // (the answer has the settings as they are now, also after a change)
            BMessage settings, schema, defaults;
            if (plugins)
                sen::core::DescribePluginSettings(senConfigHandler, &settings, &schema, &defaults,
                    !message->GetBool(sen::key::kValuesOnly, false));
            else if (enrich)
                sen::core::DescribeEnrichSettings(senConfigHandler, &settings, &schema, &defaults);
            else
                sen::core::DescribeSettings(senConfigHandler, &settings, &schema, &defaults);
            reply->AddMessage(sen::settings::form::kFieldSettings, &settings);
            reply->AddMessage(sen::settings::form::kFieldSchema, &schema);
            reply->AddMessage(sen::settings::form::kFieldDefaults, &defaults);
            break;
        }
        // where a new entity goes: the Library of a context (SenLibrary.h)
        case sen::cmd::kContextLibrary:
        {
            BMessage settings;
            senConfigHandler->GetConfig(&settings);
            BPath folder;
            std::string context;
            result = sen::library::Resolve(settings, message->GetString(sen::key::kContext, ""), message->GetString(sen::key::kType, ""),
                message->GetBool(sen::key::kCreate, true), &folder, &context);
            if (result == B_OK && message->GetBool(sen::key::kCreate, true)) {
                // (the Library itself, asked for by the menu or a context that is new: an empty one gets the folders of the entity types)
                if (message->GetString(sen::key::kType, "")[0] == '\0') {
                    const status_t skeleton = sen::library::MakeSkeleton(folder);
                    if (skeleton != B_OK)
                        spdlog::warn("could not make the folders of the entity types in the Library of context '{}': {}", context, strerror(skeleton));
                }
                // (a context with a Library has the folders for its classifications as well, whatever made it)
                const status_t classifications = senConfigHandler->EnsureClassificationFolders(context.c_str());
                if (classifications != B_OK)
                    spdlog::warn("could not make the folders of the classifications of context '{}': {}", context, strerror(classifications));
            }
            if (result == B_OK) {
                entry_ref ref;
                // (a folder that was not made does not exist: no ref, the path is the answer)
                if (BEntry(folder.Path()).Exists() && get_ref_for_path(folder.Path(), &ref) == B_OK)
                    reply->AddRef("refs", &ref);
                else if (message->GetBool(sen::key::kCreate, true))
                    result = B_ENTRY_NOT_FOUND;
                reply->AddString(sen::key::kLibraryPath, folder.Path());
                reply->AddString(sen::key::kContext, context.c_str());
            }
            break;
        }
        case sen::cmd::kClassificationAdd:
        case sen::cmd::kClassificationGet:
        case sen::cmd::kClassificationFind:	// fallthrough
        {
            senConfigHandler->MessageReceived(message);
            return; // done
        }
        // Relations - redirect to separate RelationsHndler
        case sen::cmd::kRelationsGet:
        case sen::cmd::kRelationsGetAll:
        case sen::cmd::kRelationsGetSelf:
        case sen::cmd::kRelationsGetAllSelf:
        case sen::cmd::kRelationsMaterialise:
        case sen::cmd::kRelationsStoreItems:
        case sen::cmd::kRelationsGetCompatible:
        case sen::cmd::kRelationsGetCompatibleTypes:
		case sen::cmd::kRelationAdd:
		case sen::cmd::kRelationRemove:
		case sen::cmd::kRelationUpdate:
		case sen::cmd::kRelationsRemoveAll:
		case sen::cmd::kRelationsRemoveReferences:
		case sen::cmd::kRelationsRemoveMadeBy:
		case sen::cmd::kClassificationApplySticky: // fallthrough
        {
            relationHandler->MessageReceived(message);
            return; // done
        }
		// plugins: the server chooses the plugin for a file, for every client alike
		case sen::cmd::kEnrichRefs:
		{
			BString detail;
			result = sen::enrich::Handle(*message, &detail, relationHandler, reply);
			reply->AddString(sen::key::kDetail, detail);
			break;
		}
		// maintenance: make the damaged indices of SEN again (SenIndices.h). It takes seconds to minutes and writes attributes of many files, so it does not run in the
		// thread that answers every other request: a thread of its own answers when it is done. The message is detached from the looper for that: the looper answers a
		// message that was not answered when it is done with it ("no reply"), before the thread has anything to say; a detached one is deleted by whoever has it.
		case sen::cmd::kRepairIndices:
		{
			BMessage* request = Looper()->DetachCurrentMessage();
			if (request == NULL) {
				result = B_ERROR;
				break;
			}
			std::thread([request]() {
				sen::stats::RepairResult report;
				status_t status = sen::stats::RepairIndices(&report, request->GetBool(sen::key::kForce, false), request->GetBool(sen::key::kDeep, false));
				BMessage answer;
				answer.AddString(sen::key::kDetail, report.Report().String());
				answer.AddInt32(sen::key::kIndicesDamaged, report.indicesDamaged);
				answer.AddInt32(sen::key::kIndicesRepaired, report.indicesRepaired);
				answer.AddInt32(sen::key::kAttributesRewritten, report.attributesRewritten);
				// (the references to files that are gone: found by the check, removed by the server like when Akita deletes a file; the indices are in order now, so the
				// check can be trusted)
				int32 dangling = 0;
				if (status == B_OK) {
					sen::stats::CheckResult check = sen::stats::RunCheck();
					BMessenger self(be_app);
					for (const std::string& id : check.danglingIds) {
						BMessage remove(sen::cmd::kRelationsRemoveReferences);
						remove.AddString(sen::attr::kId, id.c_str());
						BMessage removed;
						if (self.SendMessage(&remove, &removed, 10000000, 10000000) == B_OK)
							dangling += removed.GetInt32(sen::key::kCount, 0);
					}
				}
				answer.AddInt32(sen::key::kDanglingRemoved, dangling);
				sen::reply::Finish(&answer, status);
				request->SendReply(&answer);
				delete request;
			}).detach();
			delete reply;
			return;	// answered by the thread
		}
		default:
		{
            result = B_UNSUPPORTED;
            spdlog::warn("SEN Server: unknown message '{}' received." B_UTF8_ELLIPSIS, message->what);
		}
	}

	sen::reply::Finish(reply, result);

	message->SendReply(reply);
}

