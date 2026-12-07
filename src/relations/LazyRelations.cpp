/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * Lazy relations (a relation type with `SEN:lazy`, sen::conf::kLazy: the citations of a paper). They are worked out once, by the plugin of the type, and stored at the source like any other
 * relation; what does not change is not asked again. An item whose target is a file already (found by a local query) is a relation to it at once; an item that stands for a file that is not
 * there yet (a cited work that is no entity yet) is kept as a pending item in the same attribute (RelationSets.h: a field named by the key of the item, its sets marked pending), compact, and becomes an entity (`SEN:materialiseAs`) and a relation to it
 * only when it is asked for: when the relation is opened as a folder, or one item is opened from the menu. Resolved in stages: IDs and flat data first, entities on demand.
 */

#include <time.h>
#include <string.h>

#include <string>
#include <utility>
#include <vector>

#include <Entry.h>
#include <Node.h>
#include <String.h>
#include <StringList.h>
#include <fs_attr.h>

#include "RelationHandler.h"
#include "AttrSnapshot.h"
#include "RelationSets.h"
#include <sen/Sen.h>
#include <sen/Sensei.h>
#include <sen/SenOntoCore.h>
#include <spdlog/spdlog.h>

namespace {

/** the properties of a relation that an item becomes: what the item says, without what only names it (its key, the name in the menus) */
BMessage
PropertiesOfItem(const BMessage& item, const char* provenance)
{
    BMessage properties(item);
    properties.RemoveName(sen::key::kTargetRef);
    properties.RemoveName(sen::key::kTargetId);
    properties.RemoveName(sen::key::kItemId);
    properties.RemoveName(sen::key::kPending);
    properties.RemoveName(sen::key::kRelationId);
    properties.RemoveName(sensei::key::kName);
    if (provenance != NULL && provenance[0] != '\0' && !properties.HasString(sen::onto::core::attr::kRelProvenance))
        properties.AddString(sen::onto::core::attr::kRelProvenance, provenance);
    return properties;
}


/**
 * What the target says of itself (the title, authors and ids of a cited work, which the pending item carried so that its entity could be made) is no property of the relation to it:
 * it would name the relation after one wording of the citation, and make two places that are alike look different.
 */
void
DropWhatTheTargetSays(const entry_ref& target, BMessage* properties)
{
    BNode node(&target);
    std::vector<BString> said;
    char* name;
    type_code type;
    attr_info info;
    for (int32 index = 0; properties->GetInfo(B_STRING_TYPE, index, &name, &type) == B_OK; index++) {
        if (strncmp(name, "SEN:REL:", 8) != 0 && strncmp(name, "prov:", 5) != 0 && node.GetAttrInfo(name, &info) == B_OK)
            said.push_back(name);
    }
    for (const BString& each : said)
        properties->RemoveName(each.String());
}

}   // namespace


status_t RelationHandler::StoreItems(const entry_ref& sourceRef, const char* relationType, const BMessage& relationConfig, const BMessage& items,
                                     const char* provenance, bool markResolved, int32* stored)
{
    *stored = 0;
    BStringList keys;                       // the keys of what is stored now: the items that were pending for them before go
    std::vector<std::pair<std::string, BMessage>> pending;     // the items that are no files yet: key, properties

    // the items that are files are relations to them (each its own transaction: one that fails is kept as a pending item, if it has a key)
    BMessage item;
    for (int32 index = 0; items.FindMessage(sensei::key::kTargets, index, &item) == B_OK; index++) {
        const char* key = item.GetString(sen::key::kItemId, "");
        entry_ref targetRef;
        const bool hasTarget = item.FindRef(sen::key::kTargetRef, &targetRef) == B_OK && BEntry(&targetRef).Exists();
        if (key[0] == '\0' && !hasTarget) {
            spdlog::warn("an item of {} for {} has neither a file nor a key: not stored", relationType, sourceRef.name);
            continue;
        }
        if (key[0] != '\0' && !keys.HasString(key))
            keys.Add(key);
        if (hasTarget && targetRef == sourceRef)
            continue;           // (a work that cites itself)
        if (hasTarget) {
            sen::AttrSnapshot tx;
            BString relationId;
            bool created = false;
            BMessage properties = PropertiesOfItem(item, provenance);
            if (relationConfig.GetBool(sen::conf::kLazy, false))
                DropWhatTheTargetSays(targetRef, &properties);
            if (AddRelationTx(sourceRef, targetRef, relationType, properties, relationConfig, &tx, &relationId, &created) == B_OK) {
                (*stored)++;
                continue;
            }
            tx.Restore();
            spdlog::warn("could not store the relation {} from {} to {}", relationType, sourceRef.name, targetRef.name);
            if (key[0] == '\0')
                continue;
        }
        // (the key names the item: it is not a property of it)
        BMessage pendingItem(item);
        pendingItem.RemoveName(sen::key::kTargetRef);
        pendingItem.RemoveName(sen::key::kItemId);
        if (provenance != NULL && provenance[0] != '\0' && !pendingItem.HasString(sen::onto::core::attr::kRelProvenance))
            pendingItem.AddString(sen::onto::core::attr::kRelProvenance, provenance);
        pending.push_back({key, pendingItem});
    }

    // the pending items: read again (the relations above changed the attribute), the ones of the keys of now replace the earlier ones
    if (pending.empty() && keys.IsEmpty() && !markResolved)
        return B_OK;
    BMessage forward;
    status_t status = ReadRelationMessage(sourceRef, relationType, &forward);
    if (status != B_OK)
        return status;
    for (int32 i = 0; i < keys.CountStrings(); i++)
        sen::relation::RemovePending(&forward, keys.StringAt(i).String());
    for (const auto& each : pending) {
        if (sen::relation::AddPending(&forward, each.first.c_str(), each.second) == B_OK)
            (*stored)++;
    }
    if (markResolved) {
        const time_t now = time(NULL);
        forward.RemoveName(sen::key::kResolvedAt);
        forward.AddData(sen::key::kResolvedAt, B_TIME_TYPE, &now, sizeof(now));
    }
    sen::AttrSnapshot tx;
    status = StoreRelationMessage(sourceRef, relationType, forward, &tx);
    if (status != B_OK)
        tx.Restore();
    spdlog::debug("stored {} item(s) of {} for {} ({} pending)", *stored, relationType, sourceRef.name, sen::relation::CountPending(forward));
    return status;
}


status_t RelationHandler::StoreItemsRequest(const BMessage* message, BMessage* reply)
{
    entry_ref sourceRef;
    BString relationType;
    if (message->FindRef(sen::key::kSourceRef, &sourceRef) != B_OK || message->FindString(sen::key::kRelationType, &relationType) != B_OK)
        return B_BAD_VALUE;
    BMessage config;
    status_t status = GetRelationConfig(relationType.String(), &config);
    if (status != B_OK)
        return status;

    int32 stored = 0;
    status = StoreItems(sourceRef, relationType.String(), config, *message, SenderOf(message).String(), config.GetBool(sen::conf::kLazy, false), &stored);
    reply->AddInt32(sen::key::kCount, stored);
    return status;
}


bool RelationHandler::IsResolvedLazily(const entry_ref& sourceRef, const char* relationType)
{
    BMessage forward;
    return ReadRelationMessage(sourceRef, relationType, &forward) == B_OK && forward.HasData(sen::key::kResolvedAt, B_TIME_TYPE);
}


status_t RelationHandler::ResolveLazily(const entry_ref& sourceRef, const char* relationType, const BMessage& relationConfig)
{
    BMessage pluginReply;
    BString pluginSig;
    status_t status = AskNavigator(&sourceRef, relationType, &pluginReply, &pluginSig);
    if (status == B_NAME_NOT_FOUND)
        return B_OK;            // (no plugin works the relation out: nothing is stored, and it is asked again when there is one)
    if (status != B_OK)
        return status;
    int32 stored = 0;
    return StoreItems(sourceRef, relationType, relationConfig, pluginReply, pluginSig.String(), true, &stored);
}


status_t RelationHandler::MaterialisePending(const entry_ref& sourceRef, const char* relationType, const BMessage& relationConfig, const BStringList* keys, BMessage* reply)
{
    BMessage forward;
    status_t status = ReadRelationMessage(sourceRef, relationType, &forward);
    if (status != B_OK)
        return status;

    // the plugin is asked once for each key (the first of its sets: several sets of a key are several places that cite one work)
    std::vector<std::string> pendingKeys;
    BMessage items;
    char* field;
    type_code fieldType;
    for (int32 index = 0; forward.GetInfo(B_MESSAGE_TYPE, index, &field, &fieldType) == B_OK; index++) {
        BMessage first;
        if (!sen::relation::IsPending(forward, field) || (keys != NULL && !keys->HasString(field)) || forward.FindMessage(field, 0, &first) != B_OK)
            continue;
        pendingKeys.push_back(field);
        first.RemoveName(sen::key::kPending);
        first.RemoveName(sen::key::kRelationId);
        first.RemoveName(sen::key::kItemId);
        first.AddString(sen::key::kItemId, field);
        items.AddMessage(sensei::key::kItems, &first);
    }
    if (pendingKeys.empty())
        return keys != NULL ? B_ENTRY_NOT_FOUND : B_OK;

    BMessage pluginReply;
    BString pluginSig;
    status = AskPluginToMaterialise(sourceRef, relationType, relationConfig, items, NULL, &pluginReply, &pluginSig);
    if (status != B_OK)
        return status;

    // each item of a key that has an entity now is a relation to it, with the inverse (cited by)
    BStringList done;
    BMessage target;
    for (int32 index = 0; pluginReply.FindMessage(sensei::key::kTargets, index, &target) == B_OK; index++) {
        entry_ref targetRef;
        const char* key = target.GetString(sen::key::kItemId, "");
        if (target.FindRef(sen::key::kTargetRef, &targetRef) != B_OK || !BEntry(&targetRef).Exists() || !forward.HasMessage(key)
                || !sen::relation::IsPending(forward, key) || done.HasString(key))
            continue;
        bool stored = true;
        for (int32 set = 0; targetRef != sourceRef && set < sen::relation::CountSets(forward, key); set++) {
            BMessage item;
            if (forward.FindMessage(key, set, &item) != B_OK)
                continue;
            sen::AttrSnapshot tx;
            BString relationId;
            bool created = false;
            BMessage properties = PropertiesOfItem(item, pluginSig.String());
            DropWhatTheTargetSays(targetRef, &properties);
            if (AddRelationTx(sourceRef, targetRef, relationType, properties, relationConfig, &tx, &relationId, &created) != B_OK) {
                tx.Restore();
                stored = false;
                spdlog::warn("could not store the relation {} from {} to the entity {}", relationType, sourceRef.name, targetRef.name);
            }
        }
        if (!stored)
            continue;
        done.Add(key);
        if (reply != NULL) {
            char targetId[sen::id::kLength];
            BMessage answer;
            answer.AddRef(sen::key::kTargetRef, &targetRef);
            answer.AddString(sen::key::kItemId, key);
            if (GetOrCreateId(&targetRef, targetId, true) == B_OK)
                answer.AddString(sen::key::kTargetId, targetId);
            reply->AddMessage(sensei::key::kTargets, &answer);
        }
    }

    // what has its entity is no longer pending (read again: the relations above changed the attribute)
    if (done.IsEmpty())
        return B_OK;
    status = ReadRelationMessage(sourceRef, relationType, &forward);
    if (status != B_OK)
        return status;
    for (int32 i = 0; i < done.CountStrings(); i++)
        sen::relation::RemovePending(&forward, done.StringAt(i).String());
    sen::AttrSnapshot tx;
    status = StoreRelationMessage(sourceRef, relationType, forward, &tx);
    if (status != B_OK)
        tx.Restore();
    spdlog::debug("made {} of {} pending item(s) of {} for {} into relations", done.CountStrings(), (int)pendingKeys.size(), relationType, sourceRef.name);
    return status;
}


void RelationHandler::PendingForReply(const BMessage& pending, BMessage* reply)
{
    char* key;
    type_code type;
    for (int32 index = 0; pending.GetInfo(B_MESSAGE_TYPE, index, &key, &type) == B_OK; index++) {
        BMessage item;
        if (pending.FindMessage(key, 0, &item) != B_OK)
            continue;
        item.RemoveName(sen::key::kPending);
        item.RemoveName(sen::key::kRelationId);
        item.AddString(sen::key::kItemId, key);
        reply->AddMessage(sen::key::kPendingItems, &item);
    }
}
