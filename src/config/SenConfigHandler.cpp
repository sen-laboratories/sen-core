/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2020-2026 SEN Labs e.U.
 */
#include <sen/SenPrivacy.h>
#include <sen/SenOntoCore.h>
#include "../server/Dump.h"
#include "Library.h"
#include "SenConfigHandler.h"
#include <sen/Sen.h>
#include <sen/SenContexts.h>

#include <AppFileInfo.h>
#include <Autolock.h>
#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <Mime.h>
#include <Message.h>
#include <NodeInfo.h>
#include <Path.h>
#include <Resources.h>
#include <fs_attr.h>
#include <string.h>
#include <spdlog/spdlog.h>
#include "../server/Reply.h"

SenConfigHandler::SenConfigHandler()
    : BHandler("SenConfigHandler")
{
    fSettingsDir = new BDirectory();
    fSettingsMsg = new BMessage();
}

SenConfigHandler::~SenConfigHandler()
{
    delete fSettingsDir;
    delete fSettingsMsg;
}

// incrementally build up a consistent configuration
status_t SenConfigHandler::Init()
{
    status_t status = LoadSettings(fSettingsMsg);

    if (status != B_OK) {
        spdlog::error("failed to read settings: {}", strerror(status));
    }

    return status;
}

status_t SenConfigHandler::LoadSettings(BMessage* settingsMessage)
{
    BPath path;
    status_t status = find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	if (status != B_OK) {
        spdlog::error("could not find user settings directory: {}", strerror(status));
		return status;
    }

    path.Append("sen");
    // set global settings directory here
    fSettingsDir->SetTo(path.Path());

    // read or create and init settings file
    BEntry settingsDirEntry(path.Path());
    BEntry settingsFileEntry(fSettingsDir, sen::config::kSettingsFile);

    if (! settingsDirEntry.Exists() || ! settingsFileEntry.Exists()) {
        status = InitDefaultSettings(&path, settingsMessage);
        if (status == B_OK) {
            spdlog::info("successfully initialized settings.");
            status = SaveSettings(settingsMessage);
        } else {
            spdlog::error("failed to initialize settings: {}", strerror(status));
            return status;
        }
    } else {
        spdlog::info("reading exising settings from {}" B_UTF8_ELLIPSIS, path.Path());
        BFile settingsFile(&settingsFileEntry, B_READ_WRITE);

        status = settingsFile.InitCheck();
        if (status == B_OK) {
            status = settingsMessage->Unflatten(&settingsFile);
        }
        if (status != B_OK) {
            spdlog::error("could not retrieve settings: {}", strerror(status));
            return status;
        }
    }
    // the default context was called "global": its folder gets the new name, and the settings follow
    bool changed = MigrateDefaultContext(path, settingsMessage);
    // (the paths are where the folders are: settings of an older version name them with other keys, or not at all)
    changed = EnsurePaths(path, settingsMessage) || changed;
    if (changed)
        SaveSettings(settingsMessage);
    MigrateLegacyTypes(path);

    spdlog::debug("successfully retrieved settings:");
    sen::DumpMessage(settingsMessage);

    return status;
}

/** Renames the folder of the old default context ("global") and corrects what the settings say about it. @return true if the settings changed. */
bool SenConfigHandler::MigrateDefaultContext(const BPath& settingsPath, BMessage* settings)
{
    BPath contexts(settingsPath);
    contexts.Append(sen::config::kContextsDir);
    BPath legacy(contexts), current(contexts);
    legacy.Append(sen::config::kContextGlobalLegacy);
    current.Append(sen::config::kContextDefault);

    bool changed = false;
    BEntry legacyEntry(legacy.Path());
    if (legacyEntry.Exists() && !BEntry(current.Path()).Exists()) {
        if (legacyEntry.Rename(sen::config::kContextDefault) == B_OK) {
            spdlog::info("the context \"{}\" is now called \"{}\"", sen::config::kContextGlobalLegacy, sen::config::kContextDefault);
            changed = true;
        } else {
            spdlog::error("could not rename the context \"{}\"", sen::config::kContextGlobalLegacy);
        }
    }

    // (the settings name the folder of the classifications by path and by ref)
    BPath classifications(current);
    classifications.Append(sen::config::kClassificationsDir);
    BEntry classificationsEntry(classifications.Path());
    entry_ref classificationsRef;
    if (changed && classificationsEntry.Exists() && classificationsEntry.GetRef(&classificationsRef) == B_OK) {
        settings->RemoveName(sen::key::kClassificationPath);
        settings->AddString(sen::key::kClassificationPath, classifications.Path());
        settings->RemoveName(sen::key::kClassificationPathRef);
        settings->AddRef(sen::key::kClassificationPathRef, &classificationsRef);
    }

    if (strcmp(settings->GetString(sen::key::kCurrentContext, ""), sen::config::kContextGlobalLegacy) == 0) {
        settings->RemoveName(sen::key::kCurrentContext);
        settings->AddString(sen::key::kCurrentContext, sen::config::kContextDefault);
        changed = true;
    }
    return changed;
}

/**
 * The contexts and the classifications that were made by a version before classifications were called so have the types "association/..." (which no ontology
 * defines any more: no icon, no description). They get the types of the classifications. @return the number of types that were changed.
 */
int32 SenConfigHandler::MigrateLegacyTypes(const BPath& settingsPath)
{
    static const char kLegacyPrefix[] = "association/";
    int32 changed = 0;

    auto migrate = [&](const BPath& path) {
        BNode node(path.Path());
        char type[B_MIME_TYPE_LENGTH];
        if (node.InitCheck() != B_OK || BNodeInfo(&node).GetType(type) != B_OK || strncmp(type, kLegacyPrefix, strlen(kLegacyPrefix)) != 0)
            return;
        BString migrated(sen::mime::kClassificationPrefix);
        migrated << (type + strlen(kLegacyPrefix));
        if (BNodeInfo(&node).SetType(migrated.String()) == B_OK) {
            spdlog::info("the type of {} is now {} (it was {})", path.Path(), migrated.String(), type);
            changed++;
        }
    };

    BPath contexts(settingsPath);
    if (contexts.Append(sen::config::kContextsDir) != B_OK)
        return 0;
    BDirectory contextsDir(contexts.Path());
    BEntry context;
    while (contextsDir.GetNextEntry(&context) == B_OK) {
        BPath contextPath;
        if (!context.IsDirectory() || context.GetPath(&contextPath) != B_OK)
            continue;
        migrate(contextPath);

        // (the classifications of the context: a folder for each type, with a file for each classification)
        BPath classifications(contextPath);
        if (classifications.Append(sen::config::kClassificationsDir) != B_OK)
            continue;
        BDirectory typesDir(classifications.Path());
        BEntry typeFolder;
        while (typesDir.GetNextEntry(&typeFolder) == B_OK) {
            BDirectory files(&typeFolder);
            BEntry file;
            while (typeFolder.IsDirectory() && files.GetNextEntry(&file) == B_OK) {
                BPath filePath;
                if (file.GetPath(&filePath) == B_OK)
                    migrate(filePath);
            }
        }
    }
    return changed;
}

/**
 * The settings name the folders of the contexts and of the classifications of the default context by path and by ref. They follow from the settings folder, so
 * they are made again when they are missing or differ (settings of an older version had other keys, the contexts could not be found then: nothing could be
 * classified). The keys of those versions are removed. @return true if the settings changed.
 */
bool SenConfigHandler::EnsurePaths(const BPath& settingsPath, BMessage* settings)
{
    BPath contexts(settingsPath);
    contexts.Append(sen::config::kContextsDir);
    BPath defaultContext(contexts);
    defaultContext.Append(sen::config::kContextDefault);
    BPath classifications(defaultContext);
    classifications.Append(sen::config::kClassificationsDir);

    bool changed = false;
    // (the folders are made if they are not there; the context is a folder with its own type)
    if (!BEntry(contexts.Path()).Exists())
        create_directory(contexts.Path(), 0755);
    // (the window of the folder is titled for people, as those of the classifications of a type are)
    BDirectory contextsDir(contexts.Path());
    attr_info info;
    if (contextsDir.InitCheck() == B_OK && contextsDir.GetAttrInfo(sen::attr::kFolderName, &info) != B_OK) {
        BString title("Contexts");
        contextsDir.WriteAttrString(sen::attr::kFolderName, &title);
    }
    if (!BEntry(defaultContext.Path()).Exists()) {
        create_directory(defaultContext.Path(), 0755);
        BDirectory contextDir(defaultContext.Path());
        BNodeInfo(&contextDir).SetType(sen::mime::kContext);
    }
    if (!BEntry(classifications.Path()).Exists())
        create_directory(classifications.Path(), 0755);

    const struct { const char* pathKey; const char* refKey; const BPath* path; } paths[] = {
        {sen::key::kContextPath, sen::key::kContextPathRef, &contexts},
        {sen::key::kClassificationPath, sen::key::kClassificationPathRef, &classifications},
    };
    for (const auto& each : paths) {
        entry_ref ref;
        if (BEntry(each.path->Path()).GetRef(&ref) != B_OK)
            continue;
        entry_ref current;
        if (strcmp(settings->GetString(each.pathKey, ""), each.path->Path()) != 0
                || settings->FindRef(each.refKey, &current) != B_OK || current != ref) {
            settings->RemoveName(each.pathKey);
            settings->AddString(each.pathKey, each.path->Path());
            settings->RemoveName(each.refKey);
            settings->AddRef(each.refKey, &ref);
            changed = true;
        }
    }
    if (strcmp(settings->GetString(sen::key::kConfigPath, ""), settingsPath.Path()) != 0) {
        settings->RemoveName(sen::key::kConfigPath);
        settings->AddString(sen::key::kConfigPath, settingsPath.Path());
        changed = true;
    }

    // the keys of the versions before the prefix SEN:
    for (const char* legacy : {"configPath", "contextPath", "contextPathRef", "classificationPath", "classificationPathRef"}) {
        if (settings->RemoveName(legacy) == B_OK)
            changed = true;
    }
    return changed;
}

status_t SenConfigHandler::InitDefaultSettings(BPath* settingsPath, BMessage* settingsMessage)
{
    status_t status;

    spdlog::info("setting up default settings in {}" B_UTF8_ELLIPSIS, settingsPath->Path());

    // checking and building sen settings directories incrementally
    BEntry settingsDirEntry(settingsPath->Path());
    BDirectory settingsDir(&settingsDirEntry);

	if (! settingsDirEntry.Exists())
		status = settingsDir.CreateDirectory(settingsPath->Path(), NULL);

	if (status != B_OK) {
        spdlog::error("could not access settings path '{}': {}", settingsPath->Path(), strerror(status));
        return status;
    }

    BPath path(*settingsPath);    // working path for setting up directories

    settingsMessage->AddString(sen::key::kConfigPath, path.Path());
    settingsDir.SetTo(path.Path());

    // set up context directories
    path.Append(sen::config::kContextsDir);
    settingsDirEntry.SetTo(path.Path());

    if (! settingsDirEntry.Exists()) {
        status = settingsDir.CreateDirectory(path.Leaf(), NULL);
        if (status != B_OK) {
            spdlog::error("failed to set up context base path: {}", strerror(status));
            return status;
        }
    }
    settingsDir.SetTo(path.Path());
    settingsMessage->AddString(sen::key::kContextPath, path.Path());

    entry_ref contextBaseRef;
    settingsDirEntry.GetRef(&contextBaseRef);
    settingsMessage->AddRef(sen::key::kContextPathRef, &contextBaseRef);

    // create the default context
    // Note: we do this manually here since CreateContext() rightfully relies on setup to be completed.
    // set up context directories
    path.Append(sen::config::kContextDefault);
    settingsDirEntry.SetTo(path.Path());

    if (! settingsDirEntry.Exists()) {
        status = settingsDir.CreateDirectory(path.Leaf(), NULL);
        if (status == B_OK) {
            // set SEN Context FileType
            BDirectory contextDir(path.Path());
            BNodeInfo contextDirInfo(&contextDir);

            status = contextDirInfo.SetType(sen::mime::kContext);
        }
        if (status != B_OK) {
            spdlog::error("failed to set up the default context: {}", strerror(status));
            return status;
        }
    }
    settingsDir.SetTo(path.Path());

    // set up the classification directory of the default context
    path.Append(sen::config::kClassificationsDir);
    settingsDirEntry.SetTo(path.Path());

    if (! settingsDirEntry.Exists()) {
        status = settingsDir.CreateDirectory(path.Leaf(), NULL);
        if (status != B_OK) {
            spdlog::error("failed to set up classification base path: {}", strerror(status));
            return status;
        }
    }

    settingsMessage->AddString(sen::key::kClassificationPath, path.Path());
    entry_ref classBaseRef;
    settingsDirEntry.GetRef(&classBaseRef);
    settingsMessage->AddRef(sen::key::kClassificationPathRef, &classBaseRef);

    return status;
}

status_t SenConfigHandler::SaveSettings(const BMessage* message)
{
    BFile settingsFile(fSettingsDir, sen::config::kSettingsFile, B_CREATE_FILE | B_ERASE_FILE | B_READ_WRITE);

    status_t status = message->Flatten(&settingsFile);
    if (status == B_OK) {
        // set new Haiku Archived Message FileType
        BAppFileInfo fileInfo(&settingsFile);
        status = fileInfo.SetType("application/x-vnd.Haiku-BMessage");
    } else {
        spdlog::error("failed to write default settings to file: {}", strerror(status));
    }

    return status;
}

void SenConfigHandler::MessageReceived(BMessage* message)
{
    BMessage reply;
	status_t status = B_OK;

    spdlog::debug("in SEN ConfigHandler::MessageReceived");
    sen::DumpMessage(message);

    // for now, we always need these same parameters for context
    // if optional context is empty, use the default context
    const char* context = message->GetString(sen::key::kContext, sen::config::kContextDefault);
    const BString name = message->GetString(sen::key::kName, "");
    const BString type = message->GetString(sen::key::kType, "");

    switch(message->what)
    {
        case sen::cmd::kClassificationAdd:
            status = AddClassification(context, name, type, &reply);
            break;
        case sen::cmd::kClassificationGet:
            status = GetClassification(context, name.String(), type.String(), &reply);
            break;
        case sen::cmd::kClassificationFind:
        {
            BMessage settings;
            GetConfig(&settings);
            status = FindClassification(context, &name, &type, &reply,
                sen::contexts::ShowsPrivate(*message, settings.GetString(sen::key::kCurrentContext, sen::config::kContextDefault)));
            break;
        }
        default:
            spdlog::warn("SenConfigHandler: unknown config message received.");
    }

    sen::reply::Finish(&reply, status);

    spdlog::debug("SEN ConfigHandler sending reply:");
    sen::DumpMessage(&reply);

	message->SendReply(&reply);
}

status_t SenConfigHandler::GetConfig(BMessage* settingsMsg)
{
    BAutolock lock(fSettingsLock);
    if (settingsMsg == NULL || fSettingsMsg->IsEmpty())
        return B_NOT_INITIALIZED;

    return settingsMsg->Append(*fSettingsMsg);
}

status_t SenConfigHandler::UpdateSettings(const BMessage* changes)
{
    BAutolock lock(fSettingsLock);

    char* name;
    type_code type;
    int32 count;
    for (int32 field = 0; changes->GetInfo(B_ANY_TYPE, field, &name, &type, &count) == B_OK; field++) {
        bool fixedSize = true;
        changes->GetInfo(name, &type, &fixedSize);
        fSettingsMsg->RemoveName(name);
        for (int32 item = 0; item < count; item++) {
            const void* data;
            ssize_t size;
            status_t status = changes->FindData(name, type, item, &data, &size);
            if (status == B_OK)
                status = fSettingsMsg->AddData(name, type, data, size, fixedSize);
            if (status != B_OK) {
                spdlog::error("could not change setting {}: {}", name, strerror(status));
                return status;
            }
        }
    }
    return SaveSettings(fSettingsMsg);
}

/** a name that is one file or folder: not empty, no path, not this folder or the one above */
static bool
IsFileName(const char* name)
{
    return name != NULL && name[0] != '\0' && strchr(name, '/') == NULL && strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
}

status_t SenConfigHandler::AddClassification(const char* context, const char* name, const char* type, BMessage* reply)
{
    // a context is not classified in a context: it is a folder of its own in the contexts folder (like the default one)
    if (strcmp(type, sen::mime::kContext) == 0) {
        entry_ref contextRef;
        status_t created = CreateContext(name, &contextRef);
        if (created == B_OK)
            created = reply->AddRef("refs", &contextRef);
        return created;
    }
    if (!IsFileName(name))
        return B_BAD_VALUE;

    entry_ref classDirRef;
    status_t status = GetClassificationDir(context, type, &classDirRef, true);
    BPath classPath;
    if (status == B_OK)
        status = classPath.SetTo(&classDirRef);
    if (status == B_OK)
        status = classPath.Append(name);

    // one that is there already is given back as it is (the file manager asks for the same "New ..." again)
    if (status == B_OK && !BEntry(classPath.Path()).Exists()) {
        BFile classFile(classPath.Path(), B_CREATE_FILE | B_READ_WRITE);
        status = classFile.InitCheck();
        if (status == B_OK)
            status = BNodeInfo(&classFile).SetType(type);
        // (what is made in a private context is private)
        entry_ref made;
        if (status == B_OK && get_ref_for_path(classPath.Path(), &made) == B_OK)
            sen::privacy::Stamp(made);
    }

    entry_ref classFileRef;
    if (status == B_OK)
        status = BEntry(classPath.Path()).GetRef(&classFileRef);
    if (status == B_OK)
        status = reply->AddRef("refs", &classFileRef);
    if (status != B_OK) {
        spdlog::error("could not create classification entity '{}' of type '{}' in context '{}': {}",
              name, type, context, strerror(status));
    }
    return status;
}

status_t SenConfigHandler::GetClassification(const char* context, const char* name, const char* type, BMessage* reply)
{
    if (strcmp(type, sen::mime::kContext) == 0) {
        entry_ref contextRef;
        status_t found = GetContextDir(name, &contextRef);
        if (found == B_OK)
            found = reply->AddRef("refs", &contextRef);
        return found;
    }
    if (!IsFileName(name))
        return B_BAD_VALUE;

    entry_ref classDirRef;
    status_t status = GetClassificationDir(context, type, &classDirRef, false);
    BPath classPath;
    if (status == B_OK)
        status = classPath.SetTo(&classDirRef);
    if (status == B_OK)
        status = classPath.Append(name);
    BEntry classEntry;
    if (status == B_OK)
        status = classEntry.SetTo(classPath.Path());
    if (status == B_OK && !classEntry.Exists())
        status = B_ENTRY_NOT_FOUND;

    entry_ref classFileRef;
    if (status == B_OK)
        status = classEntry.GetRef(&classFileRef);
    if (status == B_OK)
        status = reply->AddRef("refs", &classFileRef);
    if (status != B_OK) {
        spdlog::error("could not read classification entity '{}' of type '{}' in context '{}': {}",
              name, type, context, strerror(status));
    }
    return status;
}

status_t SenConfigHandler::FindClassification(
    const char* context,
    const BString* name,
    const BString* type,
    BMessage *reply,
    bool showPrivate)
{
    // the contexts are the folders in the contexts folder
    if (*type == sen::mime::kContext) {
        entry_ref contextBase;
        BAutolock lock(fSettingsLock);
        status_t listed = fSettingsMsg->FindRef(sen::key::kContextPathRef, &contextBase);
        lock.Unlock();
        BDirectory contexts(&contextBase);
        if (listed == B_OK)
            listed = contexts.InitCheck();
        BEntry contextEntry;
        while (listed == B_OK && contexts.GetNextEntry(&contextEntry) == B_OK) {
            entry_ref contextRef;
            if (contextEntry.IsDirectory() && (name->IsEmpty() || *name == contextEntry.Name()) && contextEntry.GetRef(&contextRef) == B_OK) {
                reply->AddString("types", sen::mime::kContext);
                reply->AddRef("refs", &contextRef);
            }
        }
        if (listed != B_OK)
            reply->AddString(sen::key::kDetail, strerror(listed));
        return listed;
    }

    entry_ref classtRef;
    status_t status = GetClassificationDir(context, type->String(), &classtRef, false);

    spdlog::debug("searching for classification with name {} and type {}...",
        name->IsEmpty() ? "*" : name->String(),
        type->IsEmpty() ? "*" : type->String());

    if (status == B_OK) {
        BDirectory classDir(&classtRef);
        BEntry     classEntry;
        BNode      classNode;
        BNodeInfo  classNodeInfo;
        bool       includeRef;
        entry_ref  classRef;
        char       classType[B_MIME_TYPE_LENGTH];

        if (classDir.InitCheck() == B_OK) {
            // iterate directory and filter by optional params name and type
            while ((status = classDir.GetNextEntry(&classEntry)) == B_OK) {
                // apply optional filters, be optimistic:)
                includeRef = true;

                // filter by optional name
                if (!name->IsEmpty() && *name != classEntry.Name())
                    includeRef = false;

                // filter by optional type
                status = classNode.SetTo(&classEntry);
                if (status == B_OK)
                    status = classNodeInfo.SetTo(&classNode);
                if (status == B_OK)
                    status = classNodeInfo.GetType(classType);
                if (status != B_OK) {
                    spdlog::error("  > skipping entry '{}', error resolving node(info/type): {}.",
                            classEntry.Name(), strerror(status));
                    continue;
                }

                if (!type->IsEmpty() && *type != classType)
                    includeRef = false;

                if (includeRef) {
                    spdlog::debug("found matching classification entity {}, addding to list.", classEntry.Name());
                    status = classEntry.GetRef(&classRef);
                    if (status == B_OK && (showPrivate || !sen::contexts::IsPrivate(classRef))) {
                        // add refs and types separately under common names so they can be easier consumed
                        reply->AddString("types", classType);
                        reply->AddRef("refs", &classRef);
                    }
                }
            } // while
            // check for errors besides the obvious B_ENTRY_NOT_FOUND
            if (status != B_ENTRY_NOT_FOUND) {
                spdlog::error("search encountered an error, result may be incomplete.");
            } else {
                status = B_OK;
            }
        }
    }

    if (status != B_OK) {
        reply->AddString(sen::key::kDetail, strerror(status));
    }

    return status;
}

//
// helper methods
//

status_t SenConfigHandler::ContextPath(const char* context, BPath* path)
{
    if (!IsFileName(context))
        return B_BAD_VALUE;

    // (the settings are changed from other threads, see UpdateSettings())
    BAutolock lock(fSettingsLock);
    entry_ref contexts;
    status_t status = fSettingsMsg->FindRef(sen::key::kContextPathRef, &contexts);
    // (a missing setting is the error, not the empty path that follows from it)
    if (status == B_OK)
        status = path->SetTo(&contexts);
    if (status == B_OK)
        status = path->Append(context);
    return status;
}

status_t SenConfigHandler::GetContextDir(const char* context, entry_ref* ref)
{
    BPath path;
    status_t status = ContextPath(context, &path);
    if (status == B_OK && !BEntry(path.Path(), true).IsDirectory())
        status = B_ENTRY_NOT_FOUND;
    if (status == B_OK)
        status = BEntry(path.Path()).GetRef(ref);
    if (status != B_OK)
        spdlog::error("no folder for context {}: {}", context != NULL ? context : "(none)", strerror(status));
    return status;
}

status_t SenConfigHandler::GetClassificationDir(const char* context, const char* type, entry_ref* ref, bool create)
{
    entry_ref contextRef;

    status_t status = GetContextDir(context, &contextRef);
    if (status == B_OK) {
        BPath classPathBase(&contextRef);

        if (status == B_OK && classPathBase.InitCheck() == B_OK) {
            classPathBase.Append(sen::config::kClassificationsDir);

            // use MIME type for grouping classifications by type and context
            BMimeType mimeClass(type);
            status = mimeClass.InitCheck();

            if (status == B_OK) {
                // for valid MIME types, check we only get a classification type and then use just the subtype
                BString typeName(type);
                if (! typeName.StartsWith(sen::mime::kClassificationPrefix)) {
                    spdlog::error("unsupported type for classification: {}", type);
                    return B_BAD_VALUE;
                }
                BPath classPath(classPathBase);
                status = classPath.InitCheck();

                if (status == B_OK) {
                    // API does not have BMimeType.Subtype() sadly
                    typeName.RemoveFirst(sen::mime::kClassificationPrefix);
                    classPath.Append(typeName.String());

                    status = classPath.InitCheck();
                    if (status == B_OK) {
                        spdlog::debug("found classifications dir '{}' for context '{}' and type '{}'.",
                            classPath.Path(), context, type);

                        BEntry classEntry(classPath.Path());

                        if (create && ! classEntry.Exists()) {
                            spdlog::debug("creating new classification directory '{}'.", classPath.Path());

                            // (a context that was made by hand or by an older version may have no folder for the classifications yet)
                            create_directory(classPathBase.Path(), 0755);
                            BDirectory classDir(classPathBase.Path());
                            status = classDir.CreateDirectory(classPath.Leaf(), NULL);

                            if (status == B_OK) {
                                // write a friendly name for use in UI's like Tracker;
                                // real name is the full and unique context MIME type.
                                classDir.SetTo(classPath.Path());

                                char shortName[B_MIME_TYPE_LENGTH];
                                BString folderName;

                                status = mimeClass.GetShortDescription(shortName);
                                if (status == B_OK) {
                                    folderName = shortName;
                                    folderName.Append("s"); // quick hack, todo: move to MIME Type config
                                } else {
                                    spdlog::error("failed to get short description for type {}, falling back to type name: {}.",
                                          typeName.String(), strerror(status));
                                    folderName = typeName;
                                }

                                status = classDir.WriteAttrString(sen::attr::kFolderName, &folderName);
                            }
                        }

                        if (status == B_OK) {
                            status = classEntry.GetRef(ref);
                        }
                    }
                }
            }
        }
    }
    if (status != B_OK) {
        spdlog::error("failed to get dir for classification with context '{}' and type '{}': {}",
                context, type, strerror(status));
    }
    return status;

}

status_t SenConfigHandler::EnsureClassificationFolders(const char* context)
{
    entry_ref contextRef;
    status_t status = GetContextDir(context, &contextRef);
    if (status != B_OK)
        return status;
    if (!BEntry(&contextRef).IsDirectory())
        return B_ENTRY_NOT_FOUND;

    // (a context that was made by hand or by an older version may have no folder for the classifications yet)
    BPath classifications(&contextRef);
    if (classifications.Append(sen::config::kClassificationsDir) != B_OK)
        return B_ERROR;
    status = create_directory(classifications.Path(), 0755);
    if (status != B_OK && status != B_FILE_EXISTS)
        return status;

    static const char* const kKinds[] = {
        sen::onto::core::mime::kLabel, sen::onto::core::mime::kTopic, sen::onto::core::mime::kConcept, sen::onto::core::mime::kCollection};
    status_t result = B_OK;
    for (const char* kind : kKinds) {
        entry_ref folder;
        status = GetClassificationDir(context, kind, &folder, true);
        if (status != B_OK && status != B_FILE_EXISTS)
            result = status;
    }
    return result;
}

status_t SenConfigHandler::CreateContext(const char* name, entry_ref* ref)
{
    if (name == NULL || name[0] == '\0' || strchr(name, '/') != NULL || name[0] == '.')
        return B_BAD_VALUE;

    BPath path;
    status_t status = ContextPath(name, &path);
    if (status != B_OK)
        return status;

    // a context is a folder with the type of a context (like the default one), which holds the classifications that are made in it;
    // it must not exist already
    if (BEntry(path.Path()).Exists()) {
        spdlog::error("context '{}' exists already", name);
        return B_FILE_EXISTS;
    }
    status = create_directory(path.Path(), 0755);
    if (status == B_OK) {
        BDirectory contextDir(path.Path());
        status = contextDir.InitCheck();
        if (status == B_OK)
            status = BNodeInfo(&contextDir).SetType(sen::mime::kContext);
        BPath classifications(path);
        if (status == B_OK && classifications.Append(sen::config::kClassificationsDir) == B_OK)
            create_directory(classifications.Path(), 0755);
    }
    if (status != B_OK) {
        spdlog::error("could not create the folder of context '{}': {}", name, strerror(status));
        return status;
    }
    // the folders of the kinds of classifications, as the default context has them (not fatal: they are made when they are needed)
    const status_t folders = EnsureClassificationFolders(name);
    if (folders != B_OK)
        spdlog::warn("could not make the folders of the classifications of context '{}': {}", name, strerror(folders));
    // and its Library, so that the context has a place for what is made in it from the start (a rename of the context moves it, see SenUi::ContextEntryMoved)
    {
        BMessage settings;
        GetConfig(&settings);
        BPath library;
        status_t made = sen::library::Resolve(settings, name, NULL, true, &library, NULL);
        if (made == B_OK)
            made = sen::library::MakeSkeleton(library);
        if (made != B_OK)
            spdlog::warn("could not make the Library of context '{}': {}", name, strerror(made));
    }

    // optionally return the ref to the newly created context
    if (ref != NULL)
        status = BEntry(path.Path()).GetRef(ref);
    return status;
}
