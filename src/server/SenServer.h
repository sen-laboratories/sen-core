/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2024-2026 SEN Labs e.U.
 */
#pragma once

#include "../config/SenConfigHandler.h"
#include "../relations/RelationHandler.h"
#include "../ui/SenUi.h"
#include "../ui/Worker.h"

#include <Application.h>
#include <MessageRunner.h>
#include <File.h>
#include <Node.h>

#include <vector>

class SenServer : public BApplication {

public:		SenServer();
virtual		~SenServer();

virtual	void ReadyToRun();
virtual	void MessageReceived(BMessage* message);
virtual	bool QuitRequested();

private:
    /**
     * @brief A file that was made just now has no `SEN:ID` yet when a copy is made (the file comes first, its attributes after it, in Tracker and in cp):
     * it is looked at again after 2 and after 20 seconds, and if it carries an id by then that is shared with an older file, it is a copy (sen::duplicates::Resolve).
     */
    void                RememberCreated(const entry_ref& ref);
    void                RecheckCreated();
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
    bool                IsPackagesDir(dev_t device, ino_t directory) const;

    RelationHandler*    relationHandler;
    SenConfigHandler*   senConfigHandler;
    sen::ui::SenUi*     fUi;
    /** @brief While the Deskbar is not there yet (at the start of a session): tries again now and then, to add the item of SEN. */
    BMessageRunner*     fDeskbarRetry;
    int32               fDeskbarTries;
    /** @brief New files that had no id when they were made: the entry, and when to look at them (bigtime_t, system time), twice. */
    struct PendingFile { entry_ref ref; bigtime_t due; int32 round; };
    std::vector<PendingFile> fPendingCreated;
    BMessageRunner*     fPendingRunner;

    /** @brief The folders of the packages (system and user): new and removed packages can bring or take ontologies. */
    std::vector<node_ref> fPackagesDirs;
    /** the work that takes long (the installer of the ontologies, the migrations of the data): one at a time, off the thread of the server */
    sen::ui::Worker*    fWorker;
    BMessageRunner*     fOntologyTimer;
    bool                fOntologyUpdating;
    /** @brief Packages changed while an update was running: another one follows. */
    bool                fOntologyPending;
    bool                fOntologyForce;        ///< the next update is the whole check, also when nothing seems to have changed (the menu: Update)
};
