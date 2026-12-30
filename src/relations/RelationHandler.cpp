/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2020-2026 SEN Labs e.U.
 */

#include "../server/Dump.h"
#include <AppFileInfo.h>
#include <cassert>
#include <Autolock.h>
#include <Locker.h>
#include <Mime.h>
#include <fs_attr.h>
#include <FindDirectory.h>
#include <Node.h>
#include <NodeInfo.h>
#include <Path.h>
#include <stdio.h>
#include <string>
#include <String.h>
#include <StringList.h>
#include <VolumeRoster.h>
#include <Volume.h>

#include "RelationHandler.h"
#include "LookupConsent.h"
#include "QueryUtil.h"
#include "RelationSets.h"
#include "SenDuplicates.h"
#include "../server/Reply.h"
#include "../plugins/PluginChannels.h"
#include <sen/Sen.h>
#include <spdlog/spdlog.h>

RelationHandler::RelationHandler()
    : BHandler("SenRelationHandler")
{
}

RelationHandler::~RelationHandler()
{
}

/** the files of a request (SEN:sourceRef, repeated) */
static std::vector<entry_ref>
SourcesOf(const BMessage* message)
{
    std::vector<entry_ref> sources;
    entry_ref ref;
    for (int32 index = 0; message->FindRef(sen::key::kSourceRef, index, &ref) == B_OK; index++)
        sources.push_back(ref);
    return sources;
}

static bool IsResolvedByPlugin(const BMessage& relationConfig);

BString RelationHandler::PluginSignatureFor(const BMessage* message)
{
    switch (message->what) {
        case sen::cmd::kRelationsGet:
        {
            if (message->GetBool(sen::key::kConfigOnly, false))
                return BString();       // (nothing is asked of a plugin: answered at once)
            // a dynamic relation is worked out by the navigator of its type
            BString relationType;
            BMessage config;
            if (message->FindString(sen::key::kRelationType, &relationType) != B_OK || GetRelationConfig(relationType.String(), &config) != B_OK)
                return BString();
            // (a lazy relation is worked out by the plugin of its type the first time, and its pending items are made into entities by it: a folder of the relation)
            if (config.GetBool(sen::conf::kLazy, false) && !IsResolvedByPlugin(config)) {
                entry_ref sourceRef;
                if (message->FindRef(sen::key::kSourceRef, &sourceRef) == B_OK && IsResolvedLazily(sourceRef, relationType.String())
                        && !message->GetBool(sen::key::kMaterialisePending, false))
                    return BString();
            } else if (!IsResolvedByPlugin(config)) {
                return BString();
            }
            char signature[B_MIME_TYPE_LENGTH];
            if (BMimeType(relationType.String()).GetPreferredApp(signature) == B_OK)
                return BString(signature);
            return BString("sen navigators");       // (no navigator is known yet: the one that is looked for in the request has this channel)
        }
        case sen::cmd::kRelationsGetSelf:
        {
            // a self relation is worked out by the extractor that the client chose, else the one that is looked for in the request
            BString plugin;
            if (message->FindString(sensei::key::kPlugin, &plugin) == B_OK && !plugin.IsEmpty())
                return plugin;
            return BString("sen extractors");
        }
        case sen::cmd::kRelationsMaterialise:
        {
            // the entities of the items are made by the plugin that the items name, else by the one of the relation (its preferred application)
            BMessage item;
            if (message->FindMessage(sen::key::kRelationProperties, &item) == B_OK && item.GetString(sen::conf::kMaterialiseBy, "")[0] != '\0')
                return BString(item.GetString(sen::conf::kMaterialiseBy, ""));
            BString relationType;
            char signature[B_MIME_TYPE_LENGTH];
            if (message->FindString(sen::key::kRelationType, &relationType) == B_OK && BMimeType(relationType.String()).GetPreferredApp(signature) == B_OK)
                return BString(signature);
            return BString();
        }
        default:
            return BString();
    }
}

void RelationHandler::MessageReceived(BMessage* message)
{
    // A request that needs a plugin is taken over by the channel of that plugin (a looper and thread of its own) and answered from there: the thread of the server, which
    // is the one that gets the messages of every client and of the plugins themselves, does not wait for the plugin.
    const BString plugin = PluginSignatureFor(message);
    if (!plugin.IsEmpty() && be_app != NULL && be_app->CurrentMessage() == message) {
        BMessage* detached = be_app->DetachCurrentMessage();
        if (detached != NULL) {
            const status_t queued = sen::plugin::Run(plugin.String(), [this, detached]() {
                HandleRequest(detached);
                delete detached;
            });
            if (queued != B_OK) {
                HandleRequest(detached);
                delete detached;
            }
            return;
        }
    }
    HandleRequest(message);
}

void RelationHandler::HandleRequest(BMessage* message)
{
    BMessage* reply = new BMessage(sen::cmd::kReplyRelations);
    status_t result = B_OK;
    // (what a plugin may be asked about restricted and private files while this request is worked on)
    sen::consent::Scope lookups(*message);

    spdlog::debug("RelationHandler got message:");
    sen::DumpMessage(message);

    // optionally get relation configs
    bool withConfigs = message->GetBool(sen::key::kWithConfigs);

    switch(message->what)
    {
        case sen::cmd::kRelationsGet:
        {
            std::vector<entry_ref> sources = SourcesOf(message);
            result = sources.size() > 1 ? GetRelationsOfTypeOfSelection(message, sources, reply) : GetRelationsOfType(message, reply);
            break;
        }
        case sen::cmd::kRelationsGetAll:
        {
            std::vector<entry_ref> sources = SourcesOf(message);
            result = sources.size() > 1 ? GetAllRelationsOfSelection(message, sources, reply) : GetAllRelations(message, reply);
            break;
        }
        case sen::cmd::kRelationsGetSelf:
        {
            result = GetSelfRelationsOfType(message, reply);
            break;
        }
        case sen::cmd::kRelationsGetAllSelf:
        {
            result = GetSelfRelations(message, reply);
            break;
        }
        case sen::cmd::kRelationsMaterialise:
        {
            result = MaterialiseItems(message, reply);
            break;
        }
        case sen::cmd::kRelationsStoreItems:
        {
            result = StoreItemsRequest(message, reply);
            break;
        }
        case sen::cmd::kRelationsGetCompatible:
        {
            // special case for associations, here we go straight to target types
            BString relationType;
            result = message->FindString(sen::key::kRelationType, &relationType);

            if (result == B_OK || result == B_NAME_NOT_FOUND) {     // e.g. for templates, search compatible relations
                if (relationType == sen::mime::kAssociationRelation) {      //      in that case, relationType is empty
                    spdlog::debug("resolving compatible targets...");
                    result = GetCompatibleTargetTypes(relationType, withConfigs, reply);
                } else {
                    spdlog::debug("resolving compatible relations...");
                    relationType = "<any>";
                    result = GetCompatibleRelations(message, reply);
                }
            }
            if (result != B_OK) {
                BString error("couldn't resolve compatible relations for type '");
                        error << relationType << "': " << strerror(result);
                reply->AddString(sen::key::kDetail, error.String());
            }
            break;
        }
        case sen::cmd::kRelationsGetCompatibleTypes:    // used e.g. for "New Related" Templates
        {
            BString relationType;
            result = message->FindString(sen::key::kRelationType, &relationType);
            if (result == B_OK) {
                result = GetCompatibleTargetTypes(relationType, withConfigs, reply);
            }
            break;
        }
        case sen::cmd::kRelationAdd:
        {
            result = AddRelation(message, reply);
            break;
        }
        case sen::cmd::kRelationRemove:
        {
            result = RemoveRelation(message, reply);
            break;
        }
        case sen::cmd::kRelationUpdate:
        {
            result = UpdateRelation(message, reply);
            break;
        }
        case sen::cmd::kRelationsRemoveAll:
        {
            result = RemoveAllRelations(message, reply);
            break;
        }
        case sen::cmd::kRelationsRemoveReferences:
        {
            result = RemoveReferences(message, reply);
            break;
        }
        case sen::cmd::kRelationsRemoveMadeBy:
        {
            result = RemoveMadeBy(message, reply);
            break;
        }
        case sen::cmd::kClassificationApplySticky:
        {
            result = ApplySticky(message, reply);
            break;
        }
        default:
        {
            spdlog::warn("RelationHandler: unkown message received: {}", message->what);
            reply->AddString(sen::key::kDetail, "can't handle this message.");
        }
    }

    if (result == B_OK) {
        spdlog::debug("RelationHandler sending successful reply with message:");
    } else {
        spdlog::error("RelationHandler encountered an error while processing the request: {}", strerror(result));
    }

    if (lookups.HeldBack())
        reply->AddBool(sen::key::kHeldBack, true);
    sen::reply::Finish(reply, result);
    sen::DumpMessage(reply);

    message->SendReply(reply);
}

static bool IsResolvedByPlugin(const BMessage& relationConfig);
static bool IsResolvedByPluginAt(const BMessage& relationConfig, const std::vector<BString>& sourceTypes, const entry_ref& source);
static bool MatchesSourceTypes(const BMessage& relationConfig, const std::vector<BString>& sourceTypes);

/**
 * A relation that is `SEN:inverseOnly` is offered from the side of its target only: the relations of a file that say its forward direction (the label of the relation: "contains") are left out,
 * the ones of the opposite direction ("contained in") are kept. The forward direction is what the self relation of the file shows ("Open contained").
 * @param relations target ID -> the properties of its relations (sets), as ReadRelationsOfType() gives them; the hidden ones are taken out of it
 * @return the number of sets that are left
 */
int32
DropHiddenDirection(const BMessage& relationConfig, BMessage* relations)
{
    char* name;
    type_code type;
    int32 count = 0;
    if (!relationConfig.GetBool(sen::conf::kInverseOnly, false))
        return relations->CountNames(B_MESSAGE_TYPE);
    BMessage forward;
    BString forwardLabel;
    if (relationConfig.FindMessage(sen::conf::kRelation, &forward) == B_OK)
        forwardLabel = forward.GetString(sen::attr::kRelationLabel, "");
    if (forwardLabel.IsEmpty())
        return relations->CountNames(B_MESSAGE_TYPE);

    // (the kinds that are read their own way, "lists", are of the forward direction too)
    BMessage kinds;
    relationConfig.FindMessage(sen::conf::kKindLabels, &kinds);

    BMessage kept;
    int32 sets = 0;
    for (int32 i = 0; relations->GetInfo(B_MESSAGE_TYPE, i, &name, &type, &count) == B_OK; i++) {
        for (int32 set = 0; set < count; set++) {
            BMessage properties;
            if (relations->FindMessage(name, set, &properties) != B_OK)
                continue;
            const char* kind = properties.GetString(sen::attr::kRelationKind, "");
            if (forwardLabel == kind || kinds.HasString(kind))
                continue;
            kept.AddMessage(name, &properties);
            sets++;
        }
    }
    *relations = kept;
    return sets;
}

status_t RelationHandler::GetAllRelations(const BMessage* message, BMessage* reply)
{
    entry_ref sourceRef;
    status_t  status;

    if ((status = GetMessageParameter(message, sen::key::kSourceRef, NULL, &sourceRef)) != B_OK) {
        return status;
    }

    bool withProperties = message->GetBool(sen::key::kWithProperties);
    bool withConfigs    = message->GetBool(sen::key::kWithConfigs, true);
    const bool showPrivate = ShowsPrivate(message);

    BStringList relationNames;
    status = ReadRelationNames(&sourceRef, &relationNames);

    // Unidirectional relation types (bidir = false in their config, the associations) are not stored with their target: a file that only has such relations
    // pointing to it (a label, a topic, a context...) has none stored itself. What points to it is found by query, as for the relations of one type
    // (ResolveReverseRelations): the types that have something that points to this file are added.
    BMessage installedTypes;
    BStringList installed;
    if (BMimeType::GetInstalledTypes(sen::mime::kRelationSupertype, &installedTypes) == B_OK && installedTypes.FindStrings("types", &installed) == B_OK) {
        for (int32 i = 0; i < installed.CountStrings(); i++) {
            const BString& type = installed.StringAt(i);
            BMessage config;
            if (relationNames.HasString(type) || GetRelationConfig(type.String(), &config) != B_OK)
                continue;
            if (config.GetBool(sen::conf::kBidirectional, true) || config.GetBool(sen::conf::kDynamic, false))
                continue;
            if (HasReverseRelations(&sourceRef, type.String())) {
                relationNames.Add(type);
                status = B_OK;
            }
        }
    }
    // Relations that are worked out when they are asked for (the spatial ones: within, touches...) are stored nowhere. They are offered for every file of the types that they start
    // at; what they find is asked of their navigator plugin when the user opens the relation (GetRelationsOfType), so nothing is worked out for a menu that is only shown.
    if (BMimeType::GetInstalledTypes(sen::mime::kRelationSupertype, &installedTypes) == B_OK && installedTypes.FindStrings("types", &installed) == B_OK) {
        std::vector<BString> sourceTypes = GetTypesForRef(&sourceRef);
        for (int32 i = 0; i < installed.CountStrings(); i++) {
            const BString& type = installed.StringAt(i);
            BMessage config;
            if (relationNames.HasString(type) || GetRelationConfig(type.String(), &config) != B_OK)
                continue;
            if (IsResolvedByPluginAt(config, sourceTypes, sourceRef)) {
                relationNames.Add(type);
                status = B_OK;
            }
            // (a lazy relation that was not worked out yet for the file: there is a plugin that does it the first time it is opened)
            BString navigator;
            if (config.GetBool(sen::conf::kLazy, false) && !IsResolvedByPlugin(config) && MatchesSourceTypes(config, sourceTypes)
                    && FindNamedNavigator(type.String(), &navigator)) {
                relationNames.Add(type);
                status = B_OK;
            }
        }
    }
    // a lazy relation that was worked out and has nothing (no target, no pending item) is not offered
    for (int32 i = relationNames.CountStrings() - 1; i >= 0; i--) {
        BMessage config, relations;
        if (GetRelationConfig(relationNames.StringAt(i).String(), &config) != B_OK || !config.GetBool(sen::conf::kLazy, false))
            continue;
        if (ReadRelationMessage(sourceRef, relationNames.StringAt(i).String(), &relations) == B_OK && relations.HasData(sen::key::kResolvedAt, B_TIME_TYPE)
                && sen::relation::CountTargets(relations) == 0 && sen::relation::CountPending(relations) == 0)
            relationNames.Remove(i);
    }
    // a relation that is offered from the side of its target only is not there for a file that has only the forward direction of it (the file contains the parts: Open contained shows them)
    for (int32 i = relationNames.CountStrings() - 1; i >= 0; i--) {
        BMessage config, relations;
        if (GetRelationConfig(relationNames.StringAt(i).String(), &config) != B_OK || !config.GetBool(sen::conf::kInverseOnly, false))
            continue;
        if (ReadRelationsOfType(&sourceRef, relationNames.StringAt(i).String(), &relations) == B_OK && DropHiddenDirection(config, &relations) == 0)
            relationNames.Remove(i);
    }
    // a type whose targets are all private is not offered while they are not shown
    for (int32 i = relationNames.CountStrings() - 1; !showPrivate && i >= 0; i--) {
        BMessage config;
        const BString type = relationNames.StringAt(i);
        if (GetRelationConfig(type.String(), &config) == B_OK && !IsResolvedByPlugin(config) && HasOnlyPrivateTargets(sourceRef, type.String(), config))
            relationNames.Remove(i);
    }
    if (relationNames.IsEmpty()) {
        return status;
    }

    if (withProperties) {
        // add all properties of all relations found above and add to result per type for lookup
        for (int i = 0; i < relationNames.CountStrings(); i++) {
            BString relation = relationNames.StringAt(i);
            spdlog::debug("adding properties of relation {}...", relation.String());

            BMessage relations;
            BMessage dynamicConfig;
            if (GetRelationConfig(relation.String(), &dynamicConfig) == B_OK && IsResolvedByPlugin(dynamicConfig)) {
                reply->AddMessage(relation.String(), &relations);    // (empty: worked out when it is opened)
                continue;
            }
            status = ReadRelationsOfType(&sourceRef, relation.String(), &relations);
            if (status != B_OK) {
                return status;
            }
            DropHiddenDirection(dynamicConfig, &relations);
            if (!showPrivate)
                DropPrivate(&relations, NULL);
            reply->AddMessage(relation.String(), new BMessage(relations));
        }
    }

    if (withConfigs) {
        // get relation configs and store keyed by type
        BMessage relationConfigs;
        status = GetRelationConfigs(&relationNames, &relationConfigs);
        if (status == B_OK) {
            reply->AddMessage(sen::key::kRelationConfigMap, &relationConfigs);
        }
    }

    reply->what = sen::cmd::kReplyRelations;
    reply->AddStrings(sen::key::kRelations, relationNames);
    reply->AddInt32(sen::key::kCount, relationNames.CountStrings());

    reply->AddString(sen::key::kDetail, BString("got ")
        << relationNames.CountStrings() << " relation(s) from " << sourceRef.name);

    return status;
}

/**
 * Whether a relation can be created at a file of this type. A relation that is resolved at run time (dynamic) is never created
 * by hand. A relation can name the types of files that it can start at (SEN:sourceTypes, without: any file) and the types that
 * it cannot start at (SEN:excludeSourceTypes, which wins). A type is a MIME type or the start of one, e.g. a supertype
 * ("audio"), like the filters for the templates of a new file (see TemplateUtils in Tracker).
 */
static bool MatchesSourceTypes(const BMessage& relationConfig, const std::vector<BString>& sourceTypes)
{
    // (a file has a technical type and may have a semantic one: it matches if either does)
    auto matches = [&](const char* field, int32* count) {
        bool found = false;
        const char* pattern;
        *count = 0;
        for (int32 index = 0; relationConfig.FindString(field, index, &pattern) == B_OK; index++) {
            (*count)++;
            for (const BString& type : sourceTypes)
                found = found || type.IStartsWith(pattern);
        }
        return found;
    };

    int32 includes, excludes;
    bool included = matches(sen::conf::kSourceTypes, &includes);
    bool excluded = matches(sen::conf::kExcludeSourceTypes, &excludes);

    return (includes == 0 || included) && !excluded;
}

static bool IsCompatibleWithSource(const BMessage& relationConfig, const std::vector<BString>& sourceTypes)
{
    if (relationConfig.GetBool(sen::conf::kDynamic, false))
        return false;
    return MatchesSourceTypes(relationConfig, sourceTypes);
}

/** A relation that is worked out when it is asked for by a navigator plugin: dynamic, and not a self relation (those are the parts of a file, resolved by extractors). */
static bool IsResolvedByPlugin(const BMessage& relationConfig)
{
    return relationConfig.GetBool(sen::conf::kDynamic, false) && !relationConfig.GetBool(sen::conf::kSelf, false);
}

/**
 * Whether a relation that is worked out when asked for is offered at a file of this type: the relation types are those of the ontologies, and one that names the types that it starts at
 * (SEN:sourceTypes) is offered only at those. The files themselves have no stored relation of it: it is there for every file of the type.
 */
static bool IsResolvedByPluginAt(const BMessage& relationConfig, const std::vector<BString>& sourceTypes, const entry_ref& source)
{
    if (!IsResolvedByPlugin(relationConfig))
        return false;
    const bool byTypes = relationConfig.HasString(sen::conf::kSourceTypes);
    const bool byAttributes = relationConfig.HasString(sen::conf::kSourceAttributes);
    if (!byTypes && !byAttributes)
        return false;
    if (byTypes && MatchesSourceTypes(relationConfig, sourceTypes))
        return true;
    if (!byAttributes)
        return false;

    // a file that has one of the attributes is a start of the relation, whatever its type (the temporal relations at anything that has a start); the excluded types still win
    BNode node(&source);
    if (node.InitCheck() != B_OK)
        return false;
    bool has = false;
    const char* attribute;
    for (int32 index = 0; !has && relationConfig.FindString(sen::conf::kSourceAttributes, index, &attribute) == B_OK; index++) {
        attr_info info;
        has = node.GetAttrInfo(attribute, &info) == B_OK;
    }
    if (!has)
        return false;
    BMessage withoutTypes(relationConfig);
    withoutTypes.RemoveName(sen::conf::kSourceTypes);
    return MatchesSourceTypes(withoutTypes, sourceTypes);
}

/**
 * Whether a relation can end at a file of this type: the types in SEN:targetTypes if it names any, else (a relation that is stored at the target, too, as
 * it is by default) the types that it can start at; not those that it excludes (SEN:excludeTargetTypes, and for such a relation SEN:excludeSourceTypes).
 */
static bool IsCompatibleWithTarget(const BMessage& relationConfig, const std::vector<BString>& targetTypes)
{
    auto matches = [&](const char* field, int32* count) {
        bool found = false;
        const char* pattern;
        *count = 0;
        for (int32 index = 0; relationConfig.FindString(field, index, &pattern) == B_OK; index++) {
            (*count)++;
            for (const BString& type : targetTypes)
                found = found || type.IStartsWith(pattern);
        }
        return found;
    };

    bool stored = relationConfig.GetBool(sen::conf::kBidirectional, true);
    int32 includes, excludes, inheritedIncludes = 0, inheritedExcludes = 0;
    bool included = matches(sen::conf::kTargetTypes, &includes);
    bool excluded = matches(sen::conf::kExcludeTargetTypes, &excludes);
    if (includes == 0 && stored)
        included = matches(sen::conf::kSourceTypes, &inheritedIncludes);
    if (stored)
        excluded = excluded || matches(sen::conf::kExcludeSourceTypes, &inheritedExcludes);

    return (includes + inheritedIncludes == 0 || included) && !excluded;
}

/**
 * What several files have in common, for the "Open related" menu of a selection: the relation types that every one of them has (the relations that exist), as
 * far as they fit all of them. A relation fits a file by the types that the type of the relation names (SEN:sourceTypes, SEN:targetTypes and what they exclude,
 * the same that decide which relations can be created): the file is at one of the ends of it, which is why it fits if it is a source or a target.
 */
status_t RelationHandler::GetAllRelationsOfSelection(const BMessage* message, const std::vector<entry_ref>& sources, BMessage* reply)
{
    BStringList names;
    BMessage configs;
    std::vector<std::vector<BString>> fileTypes;
    bool first = true;

    for (const entry_ref& source : sources) {
        BMessage single(*message);
        single.RemoveName(sen::key::kSourceRef);
        single.AddRef(sen::key::kSourceRef, &source);
        single.RemoveName(sen::key::kWithConfigs);
        single.AddBool(sen::key::kWithConfigs, true);

        std::vector<BString> types = GetTypesForRef(&source);
        if (types.empty())
            types.push_back(BString("application/octet-stream"));
        fileTypes.push_back(types);

        // (a file that has none, or cannot be read, has none in common with the others)
        BMessage one;
        BStringList found;
        if (GetAllRelations(&single, &one) == B_OK)
            one.FindStrings(sen::key::kRelations, &found);
        if (first) {
            names = found;
            first = false;
        } else {
            for (int32 index = names.CountStrings() - 1; index >= 0; index--) {
                if (!found.HasString(names.StringAt(index)))
                    names.Remove(index);
            }
        }
        BMessage map;
        if (one.FindMessage(sen::key::kRelationConfigMap, &map) == B_OK) {
            char* name;
            type_code code;
            for (int32 index = 0; map.GetInfo(B_MESSAGE_TYPE, index, &name, &code) == B_OK; index++) {
                BMessage config;
                if (!configs.HasMessage(name) && map.FindMessage(name, &config) == B_OK)
                    configs.AddMessage(name, &config);
            }
        }
    }

    BStringList fitting;
    BMessage fittingConfigs;
    for (int32 index = 0; index < names.CountStrings(); index++) {
        const BString& type = names.StringAt(index);
        BMessage config;
        bool hasConfig = configs.FindMessage(type.String(), &config) == B_OK;
        bool fits = true;
        if (hasConfig) {
            // (a relation that is resolved at run time is not created by hand, but a file has it: that is no reason to hide it)
            BMessage restrictions(config);
            restrictions.RemoveName(sen::conf::kDynamic);
            for (size_t file = 0; fits && file < fileTypes.size(); file++) {
                fits = IsCompatibleWithSource(restrictions, fileTypes[file])
                    || IsCompatibleWithTarget(restrictions, fileTypes[file]);
            }
        }
        if (!fits) {
            spdlog::debug("relation {} does not fit all {} files.", type.String(), sources.size());
            continue;
        }
        fitting.Add(type);
        if (hasConfig)
            fittingConfigs.AddMessage(type.String(), &config);
    }

    reply->what = sen::cmd::kReplyRelations;
    if (!fitting.IsEmpty())
        reply->AddStrings(sen::key::kRelations, fitting);
    if (message->GetBool(sen::key::kWithConfigs, true) && !fittingConfigs.IsEmpty())
        reply->AddMessage(sen::key::kRelationConfigMap, &fittingConfigs);
    reply->AddInt32(sen::key::kCount, fitting.CountStrings());
    reply->AddString(sen::key::kDetail, BString("got ") << fitting.CountStrings() << " matching relation(s) for " << (int) sources.size() << " files");
    return B_OK;
}

/** The targets of a relation type of several files: those of all of them, a target once (the first relation of it stays). */
status_t RelationHandler::GetRelationsOfTypeOfSelection(const BMessage* message, const std::vector<entry_ref>& sources, BMessage* reply)
{
    BMessage relations, idToRef, idToName, configMap;
    BString sourceId;
    status_t last = B_ENTRY_NOT_FOUND;
    int32 answered = 0;

    for (const entry_ref& source : sources) {
        BMessage single(*message);
        single.RemoveName(sen::key::kSourceRef);
        single.AddRef(sen::key::kSourceRef, &source);

        BMessage one;
        last = GetRelationsOfType(&single, &one);
        if (last != B_OK)
            continue;
        answered++;

        BMessage found;
        if (one.FindMessage(sen::key::kRelations, &found) == B_OK) {
            char* target;
            type_code code;
            int32 count;
            for (int32 index = 0; found.GetInfo(B_MESSAGE_TYPE, index, &target, &code, &count) == B_OK; index++) {
                if (relations.HasMessage(target))
                    continue;
                for (int32 set = 0; set < count; set++) {
                    BMessage properties;
                    if (found.FindMessage(target, set, &properties) == B_OK)
                        relations.AddMessage(target, &properties);
                }
            }
        }
        BMessage map;
        if (one.FindMessage(sen::key::kIdToRefMap, &map) == B_OK) {
            char* id;
            type_code code;
            entry_ref ref;
            for (int32 index = 0; map.GetInfo(B_REF_TYPE, index, &id, &code) == B_OK; index++) {
                if (!idToRef.HasRef(id) && map.FindRef(id, &ref) == B_OK)
                    idToRef.AddRef(id, &ref);
            }
        }
        BMessage names;
        if (one.FindMessage(sen::key::kIdToNameMap, &names) == B_OK) {
            char* id;
            type_code code;
            const char* name;
            for (int32 index = 0; names.GetInfo(B_STRING_TYPE, index, &id, &code) == B_OK; index++) {
                if (!idToName.HasString(id) && names.FindString(id, &name) == B_OK)
                    idToName.AddString(id, name);
            }
        }
        if (configMap.IsEmpty())
            one.FindMessage(sen::key::kRelationConfigMap, &configMap);
        if (sourceId.IsEmpty())
            sourceId = one.GetString(sen::key::kSourceId, "");
    }

    if (answered == 0)
        return last;

    reply->what = sen::cmd::kReplyRelations;
    reply->AddMessage(sen::key::kRelations, &relations);
    if (!configMap.IsEmpty())
        reply->AddMessage(sen::key::kRelationConfigMap, &configMap);
    if (!sourceId.IsEmpty())
        reply->AddString(sen::key::kSourceId, sourceId);
    if (message->GetBool(sen::key::kIdToRefMap, false)) {
        reply->AddMessage(sen::key::kIdToRefMap, &idToRef);
        reply->AddMessage(sen::key::kIdToNameMap, &idToName);
    }
    int32 targets = relations.CountNames(B_MESSAGE_TYPE);
    reply->AddInt32("count", targets);
    reply->AddString(sen::key::kDetail, BString("retrieved ") << targets << " relations from " << (int) sources.size() << " files");
    return B_OK;
}

/**
 * The relations that can be created between files. With one or more source files (SEN:sourceRef, repeated) these are the relations
 * that all of them can start at. With target files, too (SEN:targetRef, repeated: the files that something is dropped onto), the
 * relations that can be created between each source and each target: a relation that is bidirectional (the default) is also
 * stored at the targets, so they have to fit as well; an association is offered only between a classification (a label) and a
 * file, any other relation only between two files or two classifications.
 */
status_t RelationHandler::GetCompatibleRelations(const BMessage* message, BMessage* reply)
{
    entry_ref sourceRef;
    status_t  status;

    // (the first source: with the error reply if there is none)
    if ((status = GetMessageParameter(message, sen::key::kSourceRef, NULL, &sourceRef)) != B_OK) {
        return status;
    }

    std::vector<std::vector<BString>> sourceTypes, targetTypes;    // (for each file: its technical and its semantic type)
    entry_ref ref;
    for (int32 index = 0; message->FindRef(sen::key::kSourceRef, index, &ref) == B_OK; index++) {
        BNode node(&ref);
        status = node.InitCheck();
        if (status != B_OK) {
            spdlog::error("could not resolve entryRef '{}': {}", ref.name, strerror(status));
            return status;
        }
        // a file without a type: what the MIME database makes of its name and content
        std::vector<BString> types = GetTypesForRef(&ref);
        if (types.empty())
            types.push_back(BString("application/octet-stream"));
        sourceTypes.push_back(types);
    }
    for (int32 index = 0; message->FindRef(sen::key::kTargetRef, index, &ref) == B_OK; index++) {
        std::vector<BString> types = GetTypesForRef(&ref);
        if (types.empty())
            types.push_back(BString("application/octet-stream"));
        targetTypes.push_back(types);
    }
    bool betweenFiles = !targetTypes.empty();
    spdlog::debug("searching for relations compatible with {} source(s) and {} target(s), first source {}...",
        sourceTypes.size(), targetTypes.size(), sourceTypes[0][0].String());

    BMessage relationTypes;
    status = BMimeType::GetInstalledTypes(sen::mime::kRelationSupertype, &relationTypes);
    if (status != B_OK) {
        spdlog::error("could not get installed MIME types: {}", strerror(status));
        return status;
    }

    BStringList installed;
    relationTypes.FindStrings("types", &installed);  // as per MimeType API spec

    // the configs tell which relations fit this file (and are handed on if wanted)
    BMessage allConfigs;
    status_t configStatus = GetRelationConfigs(&installed, &allConfigs);
    if (configStatus != B_OK) {
        spdlog::error("could not get relation configs for compatible relations: {}", strerror(configStatus));
    }

    auto isClassification = [](const BString& type) { return type.StartsWith(sen::mime::kClassificationPrefix); };

    BStringList types;
    BMessage relationConfigs;
    for (int32 index = 0; index < installed.CountStrings(); index++) {
        const BString& type = installed.StringAt(index);
        BMessage config;
        bool hasConfig = allConfigs.FindMessage(type.String(), &config) == B_OK;
        bool compatible = true;

        // a relation without a config (not registered yet) has no restrictions
        if (hasConfig) {
            for (size_t s = 0; compatible && s < sourceTypes.size(); s++)
                compatible = IsCompatibleWithSource(config, sourceTypes[s]);
            // (the opposite direction is stored at the target, too, unless the relation says it is not: see IsCompatibleWithTarget)
            if (compatible && betweenFiles) {
                for (size_t t = 0; compatible && t < targetTypes.size(); t++)
                    compatible = IsCompatibleWithTarget(config, targetTypes[t]);
            }
        }

        if (compatible && betweenFiles) {
            bool association = type == sen::mime::kAssociationRelation;
            for (size_t s = 0; compatible && s < sourceTypes.size(); s++) {
                for (size_t t = 0; compatible && t < targetTypes.size(); t++) {
                    bool sourceLabel = isClassification(sourceTypes[s][0]), targetLabel = isClassification(targetTypes[t][0]);
                    compatible = association ? sourceLabel != targetLabel : sourceLabel == targetLabel;
                }
            }
        }

        if (!compatible) {
            spdlog::debug("relation {} is not compatible with {}.", type.String(), sourceTypes[0][0].String());
            continue;
        }
        types.Add(type);
        if (!config.IsEmpty())
            relationConfigs.AddMessage(type.String(), &config);
    }

    // optionally get relation configs
    if (message->GetBool(sen::key::kWithConfigs, true) && configStatus == B_OK)
        reply->AddMessage(sen::key::kRelationConfigMap, &relationConfigs);

    reply->what = sen::cmd::kReplyRelations;
    reply->AddStrings(sen::key::kRelations, types);
    reply->AddString(sen::key::kDetail, BString("got ")
                    << types.CountStrings() << " relation(s) compatible with " << sourceTypes[0][0] << " from " << sourceRef.name);

    return B_OK;
}

status_t RelationHandler::GetCompatibleTargetTypes(const BString& relationType, bool withConfigs, BMessage* reply)
{
    spdlog::debug("searching for types compatible with relation {}...", relationType.String());
    BMessage targetTypes;
    status_t status;

    // associations are meta relations and handled slightly differently, here we always take the meta/ types only
    if ((relationType == sen::mime::kAssociationRelation) || (relationType.StartsWith(sen::mime::kClassificationPrefix)) ) {
        spdlog::debug("resolving compatible association types...");

        status = BMimeType::GetInstalledTypes(sen::mime::kClassificationSupertype, &targetTypes);

        if (status != B_OK) {
            spdlog::error("error getting installed types from MIME db, falling back to any type: {}",
                strerror(status));
        }
    } else {
        // the templates of "New related": the types that the relation can end at, and not those that it cannot (as the types and the start of types: the
        // file manager matches the templates by them). Without a config, or without types in it: all.
        spdlog::debug("using available template types allowed by relation.");
        BMessage config;
        if (GetRelationConfig(relationType.String(), &config) == B_OK) {
            BStringList includes, excludes;
            config.FindStrings(sen::conf::kTargetTypes, &includes);
            if (includes.IsEmpty() && config.GetBool(sen::conf::kBidirectional, true))
                config.FindStrings(sen::conf::kSourceTypes, &includes);
            config.FindStrings(sen::conf::kExcludeTargetTypes, &excludes);
            if (config.GetBool(sen::conf::kBidirectional, true)) {
                BStringList sourceExcludes;
                config.FindStrings(sen::conf::kExcludeSourceTypes, &sourceExcludes);
                excludes.Add(sourceExcludes);
            }
            if (!includes.IsEmpty())
                reply->AddStrings(sen::key::kTargetType, includes);
            if (!excludes.IsEmpty())
                reply->AddStrings(sen::key::kExcludeTypes, excludes);
        }
    }

    BStringList types;
    targetTypes.FindStrings("types", &types);   // as per MimeType API spec

    if (withConfigs) {
        BMessage relationConfigs;
        status = GetRelationConfigs(&types, &relationConfigs);
        if (status == B_OK) {
            reply->AddMessage(sen::key::kRelationConfigMap, &relationConfigs);
        } else {
            spdlog::error("could not get relation configs for compatible relations: {}", strerror(status));
        }
    }

    reply->what = sen::cmd::kReplyRelations;
    reply->AddString(sen::key::kFilter, sen::filter::kCompatible);
    // (for the association these are the types of the classifications that are installed; for the others the types that the relation can end at, above)
    if (types.CountStrings() > 0)
        reply->AddStrings(sen::key::kTargetType, types);
    reply->AddString(sen::key::kDetail, BString("got ") << types.CountStrings()
                 << " compatible target(s) for " << relationType.String());

    return status;
}

/**
 * Leaves out of the targets of a relation the ones that are only another form of another target (SEN:foldedBy), as the file of a work that is listed itself.
 * @param relations target ID -> the properties of its relations (sets); the folded ones are taken out of it, and out of @p resolved (target ID -> ref)
 */
void RelationHandler::FoldTargets(const BMessage& relationConfig, BMessage* relations, BMessage* resolved)
{
    BString foldType = relationConfig.GetString(sen::conf::kFoldedBy, "");
    BMessage foldConfig;
    if (foldType.IsEmpty() || relations->CountNames(B_MESSAGE_TYPE) < 2 || GetRelationConfig(foldType.String(), &foldConfig) != B_OK)
        return;

    // (the relation is stored at both ends: only a target that the other relation can start at is a form of something)
    auto isForm = [&](const entry_ref& ref) { return MatchesSourceTypes(foldConfig, GetTypesForRef(&ref)); };

    std::vector<BString> folded;
    char* name;
    type_code type;
    for (int32 i = 0; relations->GetInfo(B_MESSAGE_TYPE, i, &name, &type) == B_OK; i++) {
        entry_ref ref;
        BMessage forms;
        if (resolved->FindRef(name, &ref) != B_OK || !isForm(ref) || ReadRelationsOfType(&ref, foldType.String(), &forms) != B_OK)
            continue;
        char* otherId;
        type_code otherType;
        for (int32 j = 0; forms.GetInfo(B_MESSAGE_TYPE, j, &otherId, &otherType) == B_OK; j++) {
            entry_ref other;
            if (relations->HasMessage(otherId) && resolved->FindRef(otherId, &other) == B_OK && !isForm(other)) {
                folded.push_back(name);
                break;
            }
        }
    }
    for (const BString& id : folded) {
        relations->RemoveName(id.String());
        resolved->RemoveName(id.String());
    }
}

status_t RelationHandler::GetRelationsOfType(const BMessage* message, BMessage* reply)
{
    entry_ref sourceRef;
    status_t  status;

    if ((status = GetMessageParameter(message, sen::key::kSourceRef, NULL, &sourceRef))  != B_OK) {
        return status;
    }

    BString relationTypeStr;
    if ((status = GetMessageParameter(message, sen::key::kRelationType, &relationTypeStr))  != B_OK) {
        return status;
    }
    const char *relationType = relationTypeStr.String();

    // filled in id_to_ref map if it was passed in
    BMessage idToRefMap;
    bool returnIdToRefMap = message->GetBool(sen::key::kIdToRefMap, false);

    BStringList types;
    types.Add(relationType);

    // contains configs for all compatible relations found
    BMessage relationConfigMap;
    // config for the requested relation
    BMessage relationConfig;

    // currently there will be only 1 type but to be consistent, we use the collection variant
    // also later, n-ary relations might need more than 1 config.
    status = GetRelationConfigs(&types, &relationConfigMap);
    if (status == B_OK) {
        reply->AddMessage(sen::key::kRelationConfigMap, &relationConfigMap);
        status = relationConfigMap.FindMessage(relationType, &relationConfig);
    }

    // only the config is wanted (the file manager makes the folder of a slow relation first and asks for its targets then)
    if (status == B_OK && message->GetBool(sen::key::kConfigOnly, false)) {
        char sourceId[sen::id::kLength];
        if (GetOrCreateId(&sourceRef, sourceId, false) == B_OK)
            reply->AddString(sen::key::kSourceId, sourceId);
        return B_OK;
    }

    // A lazy relation is worked out by the plugin of its type when it is first asked for, and stored (what was found once is read later). Its pending items (works that are no
    // entities yet) become entities when the relation is opened as a folder. Neither stops the answer: what is stored is shown.
    if (status == B_OK && relationConfig.GetBool(sen::conf::kLazy, false) && !IsResolvedByPlugin(relationConfig)) {
        status_t lazy = B_OK;
        if (!IsResolvedLazily(sourceRef, relationType))
            lazy = ResolveLazily(sourceRef, relationType, relationConfig);
        if (lazy == B_OK && message->GetBool(sen::key::kMaterialisePending, false))
            lazy = MaterialisePending(sourceRef, relationType, relationConfig, NULL, NULL);
        if (lazy != B_OK)
            spdlog::warn("the lazy relation {} of {} could not be worked out: {}", relationType, sourceRef.name, strerror(lazy));
    }

    BMessage relations;
    // the pending items of a lazy relation (what has no file yet): answered on their own, next to the targets, when they are asked for
    BMessage pending;
    // the targets are resolved always: a target that cannot be resolved is marked as missing (dangling relation)
    BMessage resolved;
    if (IsResolvedByPlugin(relationConfig))
        status = ResolveDynamicRelationsWithPlugin(&sourceRef, relationType, &relations, &resolved);    // (a dynamic relation is stored nowhere: its navigator works it out now)
    else
        status = ReadRelationsOfType(&sourceRef, relationType, &relations, &resolved, NULL, &pending);
    const bool showPrivate = ShowsPrivate(message);
    // (before the folding: a public file of a private work stays)
    if (status == B_OK && !showPrivate)
        DropPrivate(&relations, &resolved);
    if (status == B_OK && !IsResolvedByPlugin(relationConfig)) {
        // (what is offered from the side of the target only: the part that the file contains is left out, with the files that it resolved)
        DropHiddenDirection(relationConfig, &relations);
        char* resolvedName;
        type_code resolvedType;
        for (int32 i = resolved.CountNames(B_REF_TYPE) - 1; i >= 0; i--) {
            if (resolved.GetInfo(B_REF_TYPE, i, &resolvedName, &resolvedType) == B_OK && !relations.HasMessage(resolvedName))
                resolved.RemoveName(resolvedName);
        }
        FoldTargets(relationConfig, &relations, &resolved);
    }
    if (status == B_OK) {
        char* targetName;
        type_code targetType;
        for (int32 i = 0; relations.GetInfo(B_MESSAGE_TYPE, i, &targetName, &targetType) == B_OK; i++) {
            if (resolved.HasRef(targetName))
                continue;
            int32 sets = sen::relation::CountSets(relations, targetName);
            for (int32 s = 0; s < sets; s++) {
                BMessage set;
                if (sen::relation::GetSet(relations, targetName, s, &set) == B_OK) {
                    set.RemoveName(sen::key::kTargetMissing);
                    set.AddBool(sen::key::kTargetMissing, true);
                    relations.ReplaceMessage(targetName, s, &set);
                }
            }
        }
        if (returnIdToRefMap || !showPrivate)
            idToRefMap = resolved;
    }

    if (status == B_OK) {
        // unidirectional relations (associations) are not stored with their target: what points to this file is found by query
        if (! relationConfig.GetBool(sen::conf::kBidirectional, true)) {
            status = ResolveReverseRelations(&sourceRef, relationType, relationConfig, &relations,
                                             returnIdToRefMap || !showPrivate ? &idToRefMap : NULL);
            if (status == B_OK && !showPrivate)
                DropPrivate(&relations, &idToRefMap);
        }
    }

    const int32 numberOfRelations = relations.CountNames(B_MESSAGE_TYPE);

    if (status != B_OK) {
        BString error("couldn't retrieve relations of type ");
                error << relationType;
        reply->AddString(sen::key::kDetail, strerror(status));

        return status;
    }

    reply->what = sen::cmd::kReplyRelations;
    reply->AddMessage(sen::key::kRelations, &relations);
    if (message->GetBool(sen::key::kResolvePending, false))
        PendingForReply(pending, reply);

    // the ID of the source, so clients can name it without a second request
    char sourceId[sen::id::kLength];
    if (GetOrCreateId(&sourceRef, sourceId, false) == B_OK)
        reply->AddString(sen::key::kSourceId, sourceId);

    // hand back filled in id_to_ref map if it was passed in, with the names to show for the targets
    if (returnIdToRefMap) {
        reply->AddMessage(sen::key::kIdToRefMap, &idToRefMap);

        BMessage idToNameMap;
        char* targetId;
        type_code targetType;
        entry_ref targetRef;
        for (int32 i = 0; idToRefMap.GetInfo(B_REF_TYPE, i, &targetId, &targetType) == B_OK; i++) {
            if (idToRefMap.FindRef(targetId, &targetRef) == B_OK)
                idToNameMap.AddString(targetId, DisplayNameOf(targetRef));
        }
        reply->AddMessage(sen::key::kIdToNameMap, &idToNameMap);
    }

    reply->AddInt32("count", numberOfRelations);
    reply->AddString(sen::key::kDetail, BString("retrieved ") << numberOfRelations
                 << " relations from " << sourceRef.name);

    sen::DumpMessage(reply);

    return B_OK;
}

//
// private methods
//

status_t RelationHandler::ReadRelationsOfType(
    const entry_ref* sourceRef,
    const char* relationType,
    BMessage* relations,
    BMessage* idToRefMap,
    BStringList* targetIds,
    BMessage* pending,
    bool keepPending)
{
    if (pending != NULL)
        pending->MakeEmpty();
    BNode node(sourceRef);
    status_t status;

    if ((status = node.InitCheck()) != B_OK) {
        spdlog::error("failed to initialize node for ref {}: {}", sourceRef->name, strerror(status));
        return status;
    }

    // read relation config as message from respective relation attribute
    BString attrName;
    GetAttributeNameForRelation(relationType, &attrName);
    spdlog::debug("checking file '{}' for relation {} in atttribute {}", sourceRef->name, relationType, attrName.String());

    attr_info attrInfo;
    if ((status = node.GetAttrInfo(attrName.String(), &attrInfo)) != B_OK) {
        // if attribute not found, e.g. new relation, this is OK, else it's a real ERROR
        if (status != B_ENTRY_NOT_FOUND) {
            spdlog::error("failed to get attribute info for ref {}: {}", sourceRef->name, strerror(status));
            return status;
        }
        spdlog::debug("no existing relation of type {} found.", relationType);
        return B_OK;
    }

    // read relation properties message
    char* relation_attr_value = new char[attrInfo.size + 1];
    ssize_t result = node.ReadAttr(
            attrName.String(),
            B_MESSAGE_TYPE,
            0,
            relation_attr_value,
            attrInfo.size);

    if (result == 0) {          // result is bytes read
        spdlog::debug("no relations of type {} found for path {}.", relationType, sourceRef->name);
        return B_OK;
    } else if (result < 0) {    // result is an error code
        spdlog::error("failed to read relation {} of file {}: {}", relationType, sourceRef->name, strerror(result));
        return result;
    }

    BMessage relationProperties;
    relationProperties.Unflatten(relation_attr_value);
    delete[] relation_attr_value;
    // (what has no target yet is not resolved: it is handed over only when it is asked for, see the lazy relations)
    if (!keepPending)
        sen::relation::TakePending(&relationProperties, pending);

    // optionally add targetIds list
    if (targetIds != NULL) {
        status = ResolveRelationPropertyTargetIds(&relationProperties, targetIds);

        if (result == B_OK) {
            const char* ids = targetIds->Join(",").String();
            spdlog::debug("got ids: {}", ids);
        } else {
            spdlog::error("failed to resolve relation target IDs for relation {} of file {}: {}",
                relationType, sourceRef->name, strerror(result));

            return status;
        }
    }

    // optionally add target refs
    if (idToRefMap != NULL) {
        // targetIds might have not been requested but we need them here now
        if (targetIds != NULL) {
            status = ResolveRelationTargets(targetIds, idToRefMap);
        } else {
            BStringList tids;
            status = ResolveRelationPropertyTargetIds(&relationProperties, &tids);
            if (status == B_OK) {
                status = ResolveRelationTargets(&tids, idToRefMap);
            }
        }

        if (status == B_OK) {
            spdlog::debug("got {} unique relation targets for type {} and file {}, resolving entries...",
                idToRefMap->CountNames(B_REF_TYPE), relationType, sourceRef->name);
        } else {
            spdlog::error("failed to resolve relation target refs for relation {} of file {}.", relationType, sourceRef->name);
            return status;
        }
    }

    // A target in the Trash is not resolved (it is as good as gone), but it is not "missing" either: the relation is kept with it, and the answer leaves it out until it is
    // restored, or the menus would list it as a file that is not there. Only a target that is not found at all stays (a broken link, which the user can see and delete).
    if (idToRefMap != NULL) {
        std::vector<std::string> trashed;
        char* name;
        type_code type;
        for (int32 i = 0; relationProperties.GetInfo(B_MESSAGE_TYPE, i, &name, &type) == B_OK; i++) {
            entry_ref found;
            if (!idToRefMap->HasRef(name) && QueryForUniqueSenId(name, &found, true) == B_OK && sen::trash::IsInTrash(found))
                trashed.push_back(name);
        }
        for (const std::string& id : trashed) {
            relationProperties.RemoveName(id.c_str());
            if (targetIds != NULL) {
                for (int32 i = targetIds->CountStrings() - 1; i >= 0; i--) {
                    if (targetIds->StringAt(i) == id.c_str())
                        targetIds->Remove(i);
                }
            }
        }
    }

    // add properties associated with a given targetId (nested messages for each relation to the same target)
    relations->Append(relationProperties);

    return status;
}

/*
 * private methods
 */

status_t RelationHandler::ReadRelationNames(const entry_ref* ref, BStringList* relations)
{
    BNode node(ref);
    status_t result;

    if ((result = node.InitCheck()) != B_OK) {
        spdlog::error("failed to read from {}", ref->name);
        return result;
    }

    char attrName[B_ATTR_NAME_LENGTH];
    BString relationAttr;

    while (node.GetNextAttrName(attrName) == B_OK) {
        relationAttr = attrName;
        // is it a SEN relation? The properties of a relation have the same prefix (SEN:REL:Label, SEN:REL:ID,... on the file that
        // stands for a relation in a view): the relations are the types of the relation supertype in the MIME database
        // (and a relation is a message, which a property is not: a type that was installed by mistake does not make a property one)
        attr_info attrInfo;
        if (relationAttr.StartsWith(sen::attr::kRelationPrefix) && node.GetAttrInfo(attrName, &attrInfo) == B_OK
                && attrInfo.type == B_MESSAGE_TYPE) {
            // the full SEN relation name (= supertype + attribute name) without the SEN:REL prefix
            BString relationType(sen::mime::kRelationPrefix);
            relationType.Append(relationAttr.String() + sen::attr::kRelationPrefixLength);
            if (BMimeType(relationType.String()).IsInstalled())
                relations->Add(relationType);
        }
    }

    return result;
}

status_t RelationHandler::ResolveRelationPropertyTargetIds(const BMessage* relationProperties, BStringList* ids)
{
    char*       idKey;
    type_code   typeCode;
    int32       propCount;
    status_t    result = B_OK;

    spdlog::debug("extracting targetIds from relation properties:");
    sen::DumpMessage(relationProperties);

    for (int i = 0; i < relationProperties->CountNames(B_MESSAGE_TYPE); i++){
        result = relationProperties->GetInfo(B_MESSAGE_TYPE, i, &idKey, &typeCode, &propCount);
        if (result == B_OK && typeCode == B_MESSAGE_TYPE) {
            ids->Add(BString(idKey));
        }
    }

    return result;
}

/**
 * The name to show for a file in a menu or a folder of relations: its title (dc:title) where it has one; for the type of a
 * MIME database (a file there), the short description of the type, not the name of the type; else the name of the file.
 * A retracted work is said so after its title, which has no mark (bibo:status says it).
 */
BString RelationHandler::DisplayNameOf(const entry_ref& ref)
{
    BNode node(&ref);
    BString name;
    if (node.InitCheck() == B_OK) {
        for (const char* attribute : {"dc:title", "META:S:DESC"}) {
            if (node.ReadAttrString(attribute, &name) == B_OK && !name.IsEmpty()) {
                BString status;
                if (node.ReadAttrString("bibo:status", &status) == B_OK && status == "retracted" && !name.EndsWith(" (retracted)"))
                    name << " (retracted)";
                return name;
            }
        }
    }
    return BString(ref.name);
}

status_t RelationHandler::ResolveRelationTargets(BStringList* ids, BMessage *idsToRefs)
{
    spdlog::debug("resolving ids from list with {} targets...", ids->CountStrings());

    entry_ref ref;
    status_t status;
    for (int i = 0; i < ids->CountStrings(); i++) {
        BString senId = ids->StringAt(i);
        if ((status = QueryForUniqueSenId(senId.String(), &ref)) == B_OK) {
            idsToRefs->AddRef(senId, new entry_ref(ref.device, ref.directory, ref.name));
        } else {
            if (status == B_ENTRY_NOT_FOUND) {
                spdlog::debug("ignoring stale target reference with ID {}.", senId.String());
                continue;
            } else {
                return B_ERROR;
            }
        }
    }

    return B_OK;
}

//
// utility functions
//
status_t RelationHandler::GetMessageParameter(
    const BMessage* message,
    const char* param,
    BString* buffer,
    entry_ref* ref,     // todo: make this a BEntryList or a vector<entry_ref*>
    bool mandatory)
{
    type_code type;
    int32     count;

    status_t status = message->GetInfo(param, &type, &count);
    if (status != B_OK) {
        if (mandatory) {
            if (status == B_NAME_NOT_FOUND)
                spdlog::error("missing required parameter {}", param);
            else
                spdlog::error("could not read message parameter {}: {}", param, strerror(status));
        }
        return status;
    }

    // possibly support int32 later
    switch (type) {
        case B_STRING_TYPE: {
            const char* value = NULL;
            status = message->FindString(param, &value);
            if (status != B_OK)
                break;

            if (buffer != NULL) {
                buffer->SetTo(value);
            } else if (ref != NULL) {
                // a path (e.g. from a script) where an entry_ref is wanted
                BEntry entry(value, true);
                status = entry.InitCheck();
                if (status == B_OK)
                    status = entry.GetRef(ref);
            } else {
                status = B_BAD_VALUE;
            }
            break;
        }
        case B_REF_TYPE: {
            if (ref == NULL) {
                status = B_BAD_VALUE;
                break;
            }
            status = message->FindRef(param, ref);
            if (status == B_OK) {
                // a symbolic link is the same object as its target: relations are found, shown and written the same way
                BEntry entry(ref, true);
                if (entry.InitCheck() == B_OK)
                    entry.GetRef(ref);
            }
            break;
        }
        default:
            status = B_NOT_SUPPORTED;
    }

    if (status != B_OK)
        spdlog::error("failed to get parameter {}: {}", param, strerror(status));

    return status;
}

status_t RelationHandler::GetRelationConfigs(const BStringList* relations, BMessage* relationConfigs) {
    for (int i = 0; i < relations->CountStrings(); i++) {
        BString relation = relations->StringAt(i);
        BMessage relationConf;

        status_t status = GetRelationConfig(relation.String(), &relationConf);

        spdlog::debug("got relation config for type {}:", relation.String());
        sen::DumpMessage(relationConf);

        if (status != B_OK) {
            // A config that cannot be read now (the MIME database is being written by the installer of the ontologies, say) must not take the others with it, nor leave the type without
            // a name: the menus show what the name says. The type is named by its description, else by the last part of its name; the rest is what the config says when it can be read.
            spdlog::error("failed to get relation config for type {}: {}, naming it only", relation.String(), strerror(status));
            relationConf = BMessage();
            char shortName[B_MIME_TYPE_LENGTH];
            shortName[0] = '\0';
            BMimeType(relation.String()).GetShortDescription(shortName);
            if (shortName[0] == '\0') {
                const char* dot = strrchr(relation.String(), '.');
                strlcpy(shortName, dot != NULL ? dot + 1 : relation.String(), sizeof(shortName));
                if (shortName[0] >= 'a' && shortName[0] <= 'z')
                    shortName[0] = (char)(shortName[0] - 'a' + 'A');
            }
            relationConf.AddString(sen::key::kRelationName, shortName);
        }
        relationConfigs->AddMessage(relation.String(), &relationConf);
    }

    spdlog::debug("collected relation configs in msg:");
    sen::DumpMessage(relationConfigs);

    // (a type that could not be read has its name; the answer has the configs that there are)
    return B_OK;
}

status_t RelationHandler::GetRelationConfig(const char* mimeType, BMessage* relationConfig)
{
    BString relation(mimeType);
    BMimeType relationType(relation);
    BMessage relationInfo;

    status_t result = relationType.InitCheck();
    if (result == B_OK && ! relationType.IsValid()) {
        result = B_BAD_VALUE;
    }
    if (result == B_OK) {
        // we need to get this from the MIME DB directly as it is not part of
        // the MimeType but stored as a custom attribute in the file system.
        BPath path;
        result = find_directory(B_USER_SETTINGS_DIRECTORY, &path);
        if (result != B_OK) {
            spdlog::error("could not find user settings directory: {}", strerror(result));
            return result;
        }

        path.Append("mime_db");
        path.Append(relation.String());

        BNode mimeNode(path.Path());
        status_t mimeNodeStatus = mimeNode.InitCheck();

        if (mimeNodeStatus != B_OK) {
            // relation subtype was never registered in the MIME DB - this
            // happens for any dynamically defined relation type (e.g. one
            // declared by a plugin's SEN:type_mapping) that has never been
            // used before. Register it now: this is also what makes the
            // type show up under BMimeType::GetInstalledTypes(sen::mime::kRelationSupertype, ...),
            // which GetCompatibleRelations() relies on to enumerate relation
            // types at all - without it, that call fails with B_NAME_NOT_FOUND
            // because the "relation" supertype itself was never created.
            status_t installStatus = relationType.Install();
            if (installStatus != B_OK) {
                spdlog::error("could not install relation type {} in MIME DB: {}",
                    mimeType, strerror(installStatus));
            } else {
                // also assign a preferred app so self relations can be opened:
                // TTracker::HandleSenMessage's self-relation branch looks up
                // the relation type's preferred app via BMimeType::GetPreferredApp()
                // to find the navigator to launch (see TrackerSen.cpp). Nothing
                // else ever sets this, even though navigator plugins already
                // declare the relation types they support via their own
                // file_types resource (e.g. SenTextReferenceNavigator declares support
                // for this exact type) - so without this, GetPreferredApp()
                // fails and the self-relation click silently aborts.
                status_t navStatus = AssignPreferredNavigator(&relationType);
                if (navStatus != B_OK) {
                    spdlog::debug("no installed navigator plugin declares support for relation type {}: {}",
                        mimeType, strerror(navStatus));
                }
            }
            spdlog::debug("no MIME type file found at '{}' ({}), using defaults for type {}.",
                path.Path(), strerror(mimeNodeStatus), mimeType);

            relationInfo.AddBool(sen::conf::kBidirectional, true);
            relationInfo.AddBool(sen::conf::kDynamic, false);
            relationInfo.AddBool(sen::conf::kSelf, false);
        } else {
            // FIXME: we need to take into account the default relation config from the supertype!
            //        BMessage::Append() will not overwrite existing properties but append them,
            //        but we need a real merge with overwriting config from super in subtypes!
            attr_info attrInfo;
            result = mimeNode.GetAttrInfo(sen::attr::kRelationConfig, &attrInfo);

            if (result != B_OK) {
                // this attribute is optional for relation subtypes, just add defaults
                if (result == B_ENTRY_NOT_FOUND) {
                    spdlog::debug("no relation config found for type {}, using defaults.", mimeType);

                    // quick hack to add defaults here, see above
                    relationInfo.AddBool(sen::conf::kBidirectional, true);
                    relationInfo.AddBool(sen::conf::kDynamic, false);
                    relationInfo.AddBool(sen::conf::kSelf, false);

                    result = B_OK;  // we fixed it:)
                } else {
                    spdlog::error("could not get attrInfo for sen relation config for type {}: {}", mimeType, strerror(result));
                    return result;
                }
            } else {
                // read config msg from fs attr
                char buffer[attrInfo.size];

                size_t sizeResult = mimeNode.ReadAttr(
                    sen::attr::kRelationConfig, B_MESSAGE_TYPE, 0, buffer, attrInfo.size);

                if (sizeResult < attrInfo.size) {
                    if (sizeResult < 0)
                        result = sizeResult;
                    else
                        result = B_ERROR;

                    spdlog::error("error reading SEN:CONFIG attribute from MIME type file '{}': {}", path.Path(), strerror(result));
                    return result;
                }

                // materialize the flattened message
                result = relationInfo.Unflatten(buffer);
            }
        }
    }

    if (result != B_OK) {
        spdlog::error("could not get relation config for type {}: {}", mimeType, strerror(result));
    }

    // get base attributes last (not to be overwritten by Unflatten above:)
    char shortName[B_MIME_TYPE_LENGTH];
    result = relationType.GetShortDescription(shortName);

    if (result != B_OK) {
        // relation type has no short description installed in the MIME DB
        // (e.g. never registered via BMimeType::Install()) - fall back to
        // the type name itself rather than losing the config gathered above.
        spdlog::error("could not get short name for MIME type {}, falling back to type name: {}", mimeType, strerror(result));
        strlcpy(shortName, mimeType, sizeof(shortName));
        result = B_OK;
    }

    relationInfo.AddString(sen::key::kRelationName, shortName);
    spdlog::debug("local relationInfo:");
    sen::DumpMessage(relationInfo);

    relationConfig->Append(relationInfo);

    return result;
}

status_t RelationHandler::AssignPreferredNavigator(BMimeType* relationType)
{
    std::vector<entry_ref> plugins;
    status_t result = sen::FindPlugins(sensei::feature::kNavigate, &plugins);
    if (result != B_OK) {
        return result;
    }

    // a navigator that declares the type itself, else one that declares the supertype ("relation"): the default for the relations that
    // have no navigator of their own. (The roster does not look at the supertype for a file, so it is assigned to the type.)
    BString supertype;
    {
        BMimeType super;
        if (relationType->GetSupertype(&super) == B_OK)
            supertype.SetTo(super.Type());
    }

    for (int pass = 0; pass < 2; pass++) {
        const char* wanted = pass == 0 ? relationType->Type() : supertype.String();
        if (wanted[0] == '\0')
            continue;

        for (const entry_ref& pluginRef : plugins) {
            BFile pluginFile(&pluginRef, B_READ_ONLY);
            BAppFileInfo appInfo(&pluginFile);
            if (appInfo.InitCheck() != B_OK) {
                continue;
            }

            BMessage supportedTypes;
            if (appInfo.GetSupportedTypes(&supportedTypes) != B_OK) {
                continue;
            }

            BString type;
            for (int i = 0; supportedTypes.FindString("types", i, &type) == B_OK; i++) {
                if (type == wanted) {
                    char signature[B_MIME_TYPE_LENGTH];
                    if (appInfo.GetSignature(signature) == B_OK) {
                        spdlog::info("assigning {} as preferred app for relation type {} (navigator {})",
                            signature, relationType->Type(), pluginRef.name);
                        return relationType->SetPreferredApp(signature);
                    }
                }
            }
        }
    }

    return B_NAME_NOT_FOUND;
}

void RelationHandler::AssignMissingNavigators()
{
    BMessage installed;
    if (BMimeType::GetInstalledTypes(sen::mime::kRelationSupertype, &installed) != B_OK)
        return;

    const char* type;
    for (int32 index = 0; installed.FindString("types", index, &type) == B_OK; index++) {
        BMimeType relationType(type);
        char signature[B_MIME_TYPE_LENGTH];
        if (relationType.InitCheck() != B_OK || relationType.GetPreferredApp(signature) == B_OK)
            continue;
        status_t result = AssignPreferredNavigator(&relationType);
        if (result != B_OK)
            spdlog::debug("no navigator for relation type {}: {}", type, strerror(result));
    }
}

status_t RelationHandler::GetSubtype(const BString* mimeTypeStr, BString* subType) {
    BMimeType mimeType(mimeTypeStr->String());

    // MIME type will be invalid if only subtype is given, unless it is *only* a supertype (handled below)
    status_t status = mimeType.InitCheck();
    if (status == B_OK) {
        if (mimeType.IsSupertypeOnly()) {
            subType->SetTo("");     // only supertype, empty subtype
            return B_OK;
        }
        // else, extract subtype
        BMimeType superType;
        status = mimeType.GetSupertype(&superType);
        if (status == B_OK) {
            subType->SetTo(mimeType.Type());
            subType->RemoveFirst(superType.Type());
            subType->RemoveFirst("/");
        }
    } else {
        // check if we got a valid subtype or something is off
        BString testTypeStr("test/");
        testTypeStr.Prepend(mimeTypeStr->String());

        BMimeType testType(testTypeStr.String());
        status = testType.InitCheck();
        if (status == B_OK) {
            subType->SetTo(*mimeTypeStr);   // take valid subtype
        }
    }
    // error from above due to processing or we really just got a subtype, so no change needed
    return status;
}

//
// ID handling
//
BString RelationHandler::GenerateId() {
    char text[sen::id::kLength];
    sen::id::New(text);
    return BString(text);
}

/**
 * retrieve existing SEN:ID from entry, or generate a new one if not existing.
 */
status_t RelationHandler::GetOrCreateId(const entry_ref *ref, char* id, bool createIfMissing)
{
    // (a file gets its ID once: the server and the channels of the plugins make them at the same time)
    static BLocker idLock("sen ids");
    BAutolock idAutolock(idLock);

    status_t result;
    BNode node(ref);

    // make sure to always initialize target ID so it is empty in case of error
    *id = '\0';

    if ((result = node.InitCheck()) != B_OK) {
        spdlog::error("failed to initialize node for path {}: {}", ref->name, strerror(result));
        return result;
    }

    BString idStr;
    result = node.ReadAttrString(sen::attr::kId, &idStr);
    if (result == B_ENTRY_NOT_FOUND) {
        if (! createIfMissing) {
            return result;
        }
        strlcpy(id, GenerateId().String(), sen::id::kLength);

        if (*id != '\0') {
            spdlog::info("generated new ID {} for path {}", id, ref->name);
            // (the attribute event of this write is the server's own: the watcher must not take it for a copy that gets the id of its original)
            node_ref written;
            if (node.GetNodeRef(&written) == B_OK)
                sen::duplicates::NoteOwnIdWrite(written.device, written.node);
            BString idValue(id);
            if ((result = node.WriteAttrString(sen::attr::kId, &idValue)) != B_OK) {
                spdlog::error("failed to create ID for path {}: {}", ref->name, strerror(result));
                return result;
            }
            return B_OK;
        } else {
            spdlog::error("failed to create ID for path {}", ref->name);
            return B_ERROR;
        }
    } else if (result != B_OK) {
        // (pipes and other nodes without attributes are no objects of SEN: not an error)
        // (a volume without attributes, e.g. the temporary files in RAMFS, says B_UNSUPPORTED, the pipes B_NOT_SUPPORTED: both are "Operation not supported")
        if (result == B_NOT_SUPPORTED || result == B_UNSUPPORTED)
            spdlog::debug("no ID for {}: {}", ref->name, strerror(result));
        else
            spdlog::error("failed to read ID from path {}: {}", ref->name, strerror(result));
        return result;
    } else {
        strncpy(id, idStr.String(), sen::id::kLength);
        spdlog::debug("got existing ID {} for path {}", id, ref->name);
    }
    return B_OK;
}

status_t RelationHandler::QueryAllForSenId(const char* senId, std::vector<entry_ref>* refs)
{
    BString predicate(BString(sen::attr::kId) << "==" << senId);
    return sen::QueryAllVolumes(predicate.String(), refs, NULL, true);
}

status_t RelationHandler::QueryForUniqueSenId(const char* sourceId, entry_ref* refFound, bool includeTrash)
{
    BString predicate(BString(sen::attr::kId) << "==" << sourceId);

    std::vector<entry_ref> refs;
    status_t result = sen::QueryAllVolumes(predicate.String(), &refs, NULL, includeTrash);
    if (includeTrash && refs.size() > 1) {
        // (a file in the Trash and one that is not: the one that is not is the file, the other is a copy that was thrown away)
        std::vector<entry_ref> live;
        for (const entry_ref& ref : refs) {
            if (!sen::trash::IsInTrash(ref))
                live.push_back(ref);
        }
        if (!live.empty())
            refs.swap(live);
    }
    if (result != B_OK) {
        spdlog::error("could not execute query for {} == {}: {}", sen::attr::kId, sourceId, strerror(result));
        return result;
    }

    if (refs.empty()) {
        spdlog::debug("no matching file found for ID {}", sourceId);
        return B_ENTRY_NOT_FOUND;
    }

    if (refs.size() > 1) {
        // The SEN:ID must be unique. Files that share it are copies that were made while the server did not run: which of them is the original cannot be told (Check & Repair
        // of the SEN menu lists them), so none is taken.
        spdlog::error("Critical error SEN:ID {} is NOT unique, found {} files!", sourceId, refs.size());
        return B_DUPLICATE_REPLY;
    }

    *refFound = refs.front();
    spdlog::debug("found entry {}", refFound->name);

    return B_OK;
}

// used to resolve inverse relations where we need to go from target->source
// todo: offer a live query (passing around a dest messenger) when querying large number of targets,
//       e.g. for inverse relations with Classification entities!
status_t RelationHandler::QueryForTargetsById(const char* sourceId, BMessage* idToRef)
{
    spdlog::debug("query for inverse relation targets with sourceId {}", sourceId);

    // query for files with a SEN:TO attr containing our sourceId
    BString predicate("(");
    predicate << sen::idlist::ContainsPredicate(sen::attr::kTo, sourceId).c_str() << ") || ("
              << sen::idlist::ContainsPredicate(sen::attr::kMeta, sourceId).c_str() << ")";

    std::vector<entry_ref> refs;
    status_t result = sen::QueryAllVolumes(predicate.String(), &refs);
    if (result != B_OK) {
        spdlog::error("could not execute query for the targets of {}: {}", sourceId, strerror(result));
        return result;
    }

    for (const entry_ref& refFound : refs) {
        char senId[sen::id::kLength];
        result = GetOrCreateId(&refFound, senId);
        if (result != B_OK) {
            // unexpected error, abort
            spdlog::error("error resolving SEN:ID for entry {}, aborting: {}", refFound.name, strerror(result));
            return result;
        }
        idToRef->AddRef(senId, new entry_ref(refFound));
    }

    return B_OK;
}

//
// Relation helpers
//
void RelationHandler::GetAttributeNameForRelation(const char* relationType, BString* attrName)
{
    BString attrNameStr(relationType);

    // strip possible relation supertype
    if (attrNameStr.StartsWith(sen::mime::kRelationPrefix)) {
        attrNameStr.RemoveFirst(sen::mime::kRelationPrefix);
    }
    // add SEN:REL prefix if not there already
    if (! attrNameStr.StartsWith(sen::attr::kRelationPrefix)) {
        attrNameStr.Prepend(sen::attr::kRelationPrefix);
    }

    *attrName = attrNameStr;
}

status_t RelationHandler::GetTypeForRef(entry_ref* ref, BString* typeName)
{
    BNode srcNode(ref);
    status_t status = srcNode.InitCheck();
    if (status != B_OK) {
        spdlog::error("could not get source node for ref {}: {}", ref->name, strerror(status));
        return status;
    }

    BNodeInfo srcInfo(&srcNode);
    char srcType[B_MIME_TYPE_LENGTH];

    status = srcInfo.GetType(srcType);
    if (status == B_ENTRY_NOT_FOUND) {      // no type yet: not an error
        typeName->SetTo("");
        return B_OK;
    }
    if (status != B_OK) {
        spdlog::error("could not get type info for ref {}: {}",
                ref->name, strerror(status));
        return status;
    }

    typeName->SetTo(srcType);
    return B_OK;
}
