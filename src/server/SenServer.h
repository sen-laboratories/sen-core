/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2024-2026 SEN Labs e.U.
 */
#pragma once

#include "../config/SenConfigHandler.h"
#include "../relations/RelationHandler.h"
#include "../ui/SenUi.h"
#include "../ui/Worker.h"

#include <StringList.h>
#include <Application.h>
#include <MessageRunner.h>
#include <File.h>
#include <Node.h>

#include <map>
#include <set>
#include <tuple>
#include <vector>

class SenServer : public BApplication {

public:		SenServer();
virtual		~SenServer();

virtual	void ReadyToRun();
virtual	void MessageReceived(BMessage* message);
/** the scripting suite (Scripting.h) */
virtual	BHandler* ResolveSpecifier(BMessage* message, int32 index, BMessage* specifier, int32 form, const char* property);
virtual	status_t GetSupportedSuites(BMessage* data);
virtual	bool QuitRequested();

private:
    /**
     * @brief A `SEN:ID` was written to a file (B_ATTR_CHANGED of the volume). A copy is made first and its attributes come after it (Tracker and cp do it so): the file is
     * CREATED (B_ENTRY_CREATED names its node), then it gets the `SEN:ID` of its original, which is the event named here with the same node (cause B_ATTR_CREATED). That pair is what
     * makes it a copy for certain (see SenDuplicates.h); an id that the server wrote itself, or on a file that was not made while the server watched, is not looked at. The event names
     * the directory and the node, not the name: the ids written in the last 300 ms are collected, then a thread of the worker finds the files in their directories and has each made
     * a new object if another file has its id (sen::duplicates::MakeCopyNew).
     */
    void                NoteIdWritten(dev_t device, ino_t directory, ino_t node);
    void                HandleIdsWritten();
    /** @brief A file was made (B_ENTRY_CREATED): its node is remembered for a while, to relate the attribute event that follows to it. */
    void                NoteCreated(dev_t device, ino_t node);
    /** @brief Watch a volume for new entries (copies must not share a `SEN:ID`) and make sure it has the SEN indices. */
    void                WatchVolume(dev_t device);
    /** @brief Create the BFS indices that SEN queries need on a volume; existing ones are left alone. */
    void                EnsureIndices(dev_t device);

    /** @brief Put the item of SEN in the Deskbar (the knot with the menu), like the mail server; and take it out again when the server quits. */
    void                UpdateFileTypesLink();
    void                InstallDeskbarItem();
    void                RemoveDeskbarItem();

    /**
     * @brief Have the installer sen_oni make the ontologies in the MIME database match the ontology packages: soon (a package
     * is activated some time after its file arrived: the update is repeated @a count times). Runs one update at a time, in its own thread.
     */
    void                ScheduleOntologyUpdate(bigtime_t delay, int32 count);
    void                StartOntologyUpdate();
    /** @brief Ask (in a while) which application opens the entity types of fNewTypes. */
    void                AskAboutTypesLater();
    bool                IsPackagesDir(dev_t device, ino_t directory) const;

    RelationHandler*    relationHandler;
    SenConfigHandler*   senConfigHandler;
    sen::ui::SenUi*     fUi;
    /** @brief While the Deskbar is not there yet (at the start of a session): tries again now and then, to add the item of SEN. */
    BMessageRunner*     fDeskbarRetry;
    int32               fDeskbarTries;
    /** @brief The files whose `SEN:ID` was written lately (device, directory, node): collected for a moment, then looked at together. Only the thread of the application uses it. */
    std::set<std::tuple<dev_t, ino_t, ino_t> > fIdsWritten;
    BMessageRunner*     fIdsWrittenRunner;
    /** @brief The nodes of the files that were made lately (device, node) and when. Only the thread of the application uses it. */
    std::map<std::pair<dev_t, ino_t>, bigtime_t> fCreatedNodes;

    /** @brief The folders of the packages (system and user): new and removed packages can bring or take ontologies. */
    std::vector<node_ref> fPackagesDirs;
    /** the work that takes long (the installer of the ontologies, the migrations of the data): one at a time, off the thread of the server */
    sen::ui::Worker*    fWorker;
    BMessageRunner*     fOntologyTimer;
    bool                fOntologyUpdating;
    /** @brief Packages changed while an update was running: another one follows. */
    bool                fOntologyPending;
    bool                fOntologyForce;        ///< the next update is the whole check, also when nothing seems to have changed (the menu: Update)
    /** @brief The entity types that the updates installed lately, and the wait before the user is asked about them. */
    BStringList         fNewTypes;
    BMessageRunner*     fTypesTimer;
};
