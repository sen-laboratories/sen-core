/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2024-2026 SEN Labs e.U.
 */

/**
 * @file RelationWrite.cpp
 * @brief Adding, changing and removing relations, and finding the relations that point to a file.
 *
 * A relation of a type is stored in the attribute `SEN:REL:<type>` of its source (see RelationSets.h), and the `SEN:ID` of
 * its target is in the list `SEN:TO` of the source (`SEN:META` for meta relations: classification and context, see
 * sen::mime::kAssociationRelation). Relations are bidirectional by default: the target stores the opposite direction
 * (same properties, the label of the opposite direction) and lists the source. Unidirectional relations (associations)
 * are stored with the file only, so that a label does not hold a link to everything it labels; what is labelled with
 * it is found with a query for the id in `SEN:META`.
 *
 * Every operation changes attributes of two files. It is all-or-nothing: what is changed is captured first
 * (AttrSnapshot) and put back if a step fails.
 */

#include <Application.h>
#include <Messenger.h>
#include <Node.h>
#include <OS.h>
#include <Roster.h>
#include <NodeInfo.h>
#include <Path.h>
#include <String.h>

#include <set>
#include <string>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include <sen/SenAccess.h>
#include <sen/Sen.h>
#include <sen/SenOntoCore.h>

#include "AttrSnapshot.h"
#include "IdListAttr.h"
#include "QueryUtil.h"
#include "RelationHandler.h"
#include "RelationSets.h"
#include "../server/Reply.h"

namespace {

/** Meta relations (classification and context) list their targets in SEN:META, all others in SEN:TO. */
bool
IsMetaRelation(const char* relationType)
{
    return strcmp(relationType, sen::mime::kAssociationRelation) == 0;
}

const char*
ListAttrFor(const char* relationType)
{
    return IsMetaRelation(relationType) ? sen::attr::kMeta : sen::attr::kTo;
}

/** the names of all attributes of a list, to capture them */
std::vector<std::string>
ListAttrNames(const char* base)
{
    std::vector<std::string> names;
    for (size_t i = 0; i < sen::idlist::kMaxChunks; i++)
        names.push_back(sen::idlist::ChunkName(base, i));
    return names;
}

bool
IsClassification(const BString& mimeType)
{
    return mimeType.StartsWith(sen::mime::kClassificationPrefix);
}

}   // namespace

//
// reading and writing the relations of a file
//

status_t RelationHandler::ReadRelationMessage(const entry_ref& ref, const char* relationType, BMessage* relations)
{
    relations->MakeEmpty();
    // (to be stored again: the pending items of a lazy relation stay in it)
    return ReadRelationsOfType(&ref, relationType, relations, NULL, NULL, NULL, true);
}

status_t RelationHandler::StoreRelationMessage(const entry_ref& ref, const char* relationType,
                                               const BMessage& relations, sen::AttrSnapshot* tx)
{
    BNode node(&ref);
    status_t status = node.InitCheck();
    if (status != B_OK)
        return status;

    BString attrName;
    GetAttributeNameForRelation(relationType, &attrName);
    tx->Capture(ref, {attrName.String()});

    // a file without relations of the type does not keep an empty attribute
    if (sen::relation::IsEmpty(relations)) {
        status = node.RemoveAttr(attrName.String());
        return (status == B_ENTRY_NOT_FOUND || status == B_NAME_NOT_FOUND) ? B_OK : status;
    }

    ssize_t size = relations.FlattenedSize();
    std::vector<char> buffer(size);
    status = relations.Flatten(buffer.data(), size);
    if (status != B_OK) {
        spdlog::error("failed to flatten relation {} of file {}: {}", relationType, ref.name, strerror(status));
        return status;
    }

    ssize_t written = node.WriteAttr(attrName.String(), B_MESSAGE_TYPE, 0, buffer.data(), size);
    if (written != size) {
        spdlog::error("failed to store relation {} for file {}: {}", relationType, ref.name,
            written < 0 ? strerror(written) : "short write");
        return written < 0 ? written : B_ERROR;
    }
    return B_OK;
}

status_t RelationHandler::ChangeTargetList(const entry_ref& ref, const char* relationType, const char* targetId,
                                           bool add, sen::AttrSnapshot* tx)
{
    BNode node(&ref);
    status_t status = node.InitCheck();
    if (status != B_OK)
        return status;

    const char* base = ListAttrFor(relationType);
    tx->Capture(ref, ListAttrNames(base));

    status = add ? sen::AddToIdList(node, base, targetId) : sen::RemoveFromIdList(node, base, targetId);
    if (status == B_BUFFER_OVERFLOW) {
        spdlog::error("the list {} of file {} is full ({} targets)", base, ref.name, sen::idlist::kMaxIds);
    }
    return status;
}

//
// add
//

bool RelationHandler::ShouldWriteInverse(const BMessage& relationConfig, const BString& sourceType, const BString& targetType)
{
    // relations are bidirectional by default (makes sense in 95% of cases). Unidirectional ones (associations) do not
    // overload the meta entities with links to everything they label: those are found by query. Between two
    // classification entities they stay bidirectional, to form classification networks.
    return relationConfig.GetBool(sen::conf::kBidirectional, true)
        || (IsClassification(sourceType) && IsClassification(targetType));
}

/**
 * What the end that a relation starts at stores: the properties and, unless the caller gave a label of its own, the label of this direction ("describes"). The other end gets the inverse
 * label ("described by"), see InverseProperties().
 */
static BMessage
ForwardProperties(const BMessage& relationConfig, const BMessage& properties)
{
    BMessage forward(properties);
    BMessage direction, kinds;
    const char* kind = properties.GetString(sen::attr::kRelationKind, "");
    if (forward.GetString(sen::attr::kRelationLabel, "")[0] == '\0' && relationConfig.FindMessage(sen::conf::kKindLabels, &kinds) == B_OK && kinds.HasString(kind)) {
        // a kind that is read its own way is the label of this direction ("lists")
        forward.RemoveName(sen::attr::kRelationLabel);
        forward.AddString(sen::attr::kRelationLabel, kind);
    } else if (forward.GetString(sen::attr::kRelationLabel, "")[0] == '\0' && relationConfig.FindMessage(sen::conf::kRelation, &direction) == B_OK) {
        const char* label = direction.GetString(sen::attr::kRelationLabel, "");
        if (label[0] != '\0') {
            forward.RemoveName(sen::attr::kRelationLabel);
            forward.AddString(sen::attr::kRelationLabel, label);
        }
    }
    return forward;
}

BMessage RelationHandler::InverseProperties(const BMessage& relationConfig, const BMessage& properties)
{
    BMessage inverse(properties);
    inverse.RemoveName(sen::key::kRelationId);

    // a kind that is read its own way ("lists") has its own words for the other direction ("listed in")
    BMessage kinds;
    const char* opposite = NULL;
    if (relationConfig.FindMessage(sen::conf::kKindLabels, &kinds) == B_OK && kinds.FindString(properties.GetString(sen::attr::kRelationKind, ""), &opposite) == B_OK) {
        inverse.RemoveName(sen::attr::kRelationLabel);
        inverse.AddString(sen::attr::kRelationLabel, opposite);
        inverse.RemoveName(sen::attr::kRelationKind);
        inverse.AddString(sen::attr::kRelationKind, opposite);
        return inverse;
    }

    BMessage inverseConfig;
    if (relationConfig.FindMessage(sen::conf::kInverse, &inverseConfig) == B_OK) {
        const char* label = inverseConfig.GetString(sen::attr::kRelationLabel, "");
        if (label[0] != '\0') {
            inverse.RemoveName(sen::attr::kRelationLabel);
            inverse.AddString(sen::attr::kRelationLabel, label);
            // (a relation whose kind is its label, "contains", has the label of the other direction as its kind at the other end, "contained in")
            BMessage forwardLabel;
            if (properties.HasString(sen::attr::kRelationKind) && relationConfig.FindMessage(sen::conf::kRelation, &forwardLabel) == B_OK
                    && strcmp(properties.GetString(sen::attr::kRelationKind, ""), forwardLabel.GetString(sen::attr::kRelationLabel, "")) == 0) {
                inverse.RemoveName(sen::attr::kRelationKind);
                inverse.AddString(sen::attr::kRelationKind, label);
            }
        }
    }
    return inverse;
}

/**
 * The signature of the program that sent a request: the creator of what the request makes (the provenance of a relation). A program that is not an
 * application (a shell command) has no signature, it is named by its command; a request that did not come from another team has none.
 */
BString RelationHandler::SenderOf(const BMessage* message)
{
    BString name;
    const BMessenger sender = message->ReturnAddress();
    const team_id team = sender.Team();
    if (!message->IsSourceRemote())
        return name;
    if (team < 0)
        return name;

    app_info info;
    if (be_roster->GetRunningAppInfo(team, &info) == B_OK && info.signature[0] != '\0')
        return BString(info.signature);

    team_info teamInfo;
    if (get_team_info(team, &teamInfo) == B_OK) {
        name = teamInfo.args;
        int32 space = name.FindFirst(' ');
        if (space > 0)
            name.Truncate(space);
        int32 slash = name.FindLast('/');
        if (slash >= 0)
            name.Remove(0, slash + 1);
    }
    return name;
}

status_t RelationHandler::AddRelationTx(const entry_ref& source, const entry_ref& target, const char* relationType,
                                        const BMessage& properties, const BMessage& relationConfig,
                                        sen::AttrSnapshot* tx, BString* relationId, bool* created,
                                        const BMessage* inverseProperties)
{
    *created = false;

    BString sourceType, targetType;
    entry_ref sourceCopy(source), targetCopy(target);
    GetTypeForRef(&sourceCopy, &sourceType);
    GetTypeForRef(&targetCopy, &targetType);

    char sourceId[sen::id::kLength], targetId[sen::id::kLength];
    status_t status = GetOrCreateId(&source, sourceId, true);
    if (status == B_OK)
        status = GetOrCreateId(&target, targetId, true);
    if (status != B_OK)
        return status;

    // the relation itself, stored with its source
    BMessage forward;
    status = ReadRelationMessage(source, relationType, &forward);
    if (status != B_OK)
        return status;

    // Note: we allow several relations of the same type to the same target (e.g. a note for the same text referencing
    // different places in the referenced text), see RelationSets.h
    const BMessage forwardSet = ForwardProperties(relationConfig, properties);
    status = sen::relation::AddSet(&forward, targetId, forwardSet, relationId);
    if (status == B_NAME_IN_USE) {
        spdlog::debug("relation {} to {} with the same properties exists already.", relationType, targetId);
        // one that was made before relations knew their creator learns it now (both directions); the one that has it keeps it
        // (and a higher estimate of how sure it is, in both directions: never a lower one, and never a change of a relation that a person made or confirmed)
        const bool filled = sen::relation::FillProvenance(&forward, targetId, forwardSet);
        const bool merged = sen::relation::MergeConfidence(&forward, targetId, forwardSet);
        if (filled || merged) {
            status = StoreRelationMessage(source, relationType, forward, tx);
            if (status == B_OK && ShouldWriteInverse(relationConfig, sourceType, targetType) && ! (source == target)) {
                BMessage inverse;
                status = ReadRelationMessage(target, relationType, &inverse);
                if (status == B_OK) {
                    const BMessage inverseProperties = InverseProperties(relationConfig, properties);
                    const bool inverseFilled = sen::relation::FillProvenance(&inverse, sourceId, inverseProperties);
                    const bool inverseMerged = sen::relation::MergeConfidence(&inverse, sourceId, inverseProperties);
                    if (inverseFilled || inverseMerged)
                        status = StoreRelationMessage(target, relationType, inverse, tx);
                }
            }
            return status;
        }
        return B_OK;
    }
    if (status != B_OK)
        return status;

    status = StoreRelationMessage(source, relationType, forward, tx);
    if (status == B_OK)
        status = ChangeTargetList(source, relationType, targetId, true, tx);
    if (status != B_OK)
        return status;

    // the opposite direction, stored with the target, in step with the relation (same position, same relation id)
    if (ShouldWriteInverse(relationConfig, sourceType, targetType) && ! (source == target)) {
        BMessage inverse;
        status = ReadRelationMessage(target, relationType, &inverse);
        if (status != B_OK)
            return status;

        BString inverseId;
        // the opposite direction gets what the relation says about it (its own label...), over what follows from the relation
        BMessage inverseSet = InverseProperties(relationConfig, properties);
        if (inverseProperties != NULL) {
            char* name;
            type_code type;
            for (int32 i = 0; inverseProperties->GetInfo(B_ANY_TYPE, i, &name, &type) == B_OK; i++) {
                const void* data;
                ssize_t size;
                if (inverseProperties->FindData(name, type, &data, &size) == B_OK) {
                    inverseSet.RemoveName(name);
                    inverseSet.AddData(name, type, data, size);
                }
            }
        }
        status = sen::relation::AddSet(&inverse, sourceId, inverseSet, &inverseId);
        if (status != B_OK && status != B_NAME_IN_USE)
            return status;

        int32 sets = sen::relation::CountSets(forward, targetId);
        if (sets == sen::relation::CountSets(inverse, sourceId)) {
            for (int32 i = 0; i < sets; i++) {
                BMessage set;
                if (sen::relation::GetSet(forward, targetId, i, &set) == B_OK)
                    sen::relation::SetRelationId(&inverse, sourceId, i, set.GetString(sen::key::kRelationId, ""));
            }
        } else {
            spdlog::warn("the opposite direction of relation {} between {} and {} is not in step with it ({} vs {} sets)",
                relationType, sourceId, targetId, sets, sen::relation::CountSets(inverse, sourceId));
        }

        status = StoreRelationMessage(target, relationType, inverse, tx);
        if (status == B_OK)
            status = ChangeTargetList(target, relationType, sourceId, true, tx);
        if (status != B_OK)
            return status;
    }

    *created = true;
    return B_OK;
}

status_t RelationHandler::AddRelation(const BMessage* message, BMessage* reply)
{
    entry_ref source, target;
    status_t status = GetMessageParameter(message, sen::key::kSourceRef, NULL, &source);
    if (status != B_OK)
        return status;

    BString relationTypeStr;
    if ((status = GetMessageParameter(message, sen::key::kRelationType, &relationTypeStr)) != B_OK)
        return status;
    const char* relationType = relationTypeStr.String();

    if ((status = GetMessageParameter(message, sen::key::kTargetRef, NULL, &target)) != B_OK)
        return status;

    BMessage relationConfig;
    if ((status = GetRelationConfig(relationType, &relationConfig)) != B_OK) {
        spdlog::error("failed to get relation config for type {}: {}", relationType, strerror(status));
        sen::reply::SetStatus(reply, sen::status::kErrUnknownRelationType);
        sen::reply::SetDetail(reply, (BString("unknown relation type '") << relationType << "'").String());
        return status;
    }

    // a relation that is worked out when it is asked for (the spatial ones) is stored nowhere: it cannot be made, only found
    if (relationConfig.GetBool(sen::conf::kDynamic, false) && !relationConfig.GetBool(sen::conf::kSelf, false)) {
        sen::reply::SetStatus(reply, sen::status::kErrForbidden);
        sen::reply::SetDetail(reply, (BString("relation '") << relationType << "' is computed on demand and can't be created manually").String());
        return B_NOT_ALLOWED;
    }

    // properties are optional
    BMessage properties;
    message->FindMessage(sen::key::kRelationProperties, &properties);

    // who made it: a program that says so keeps what it said, else the sender of the request (a relation that exists already keeps its first creator)
    if (!properties.HasString(sen::onto::core::attr::kRelProvenance)) {
        BString creator = SenderOf(message);
        // (nobody can be named when the program that sent the request has gone already, as the installer of the ontologies has when the server looks at who it was: the server keeps the
        // ontologies up to date and made it, so it signs it)
        if (creator.IsEmpty())
            creator = sen::kServerSignature;
        properties.AddString(sen::onto::core::attr::kRelProvenance, creator);
    }

    // what is related is put into the sticky classifications: the relation lists them (not those of the ontologies, and not the associations)
    if (!IsMetaRelation(relationType) && !properties.HasString(sen::key::kClassifications)
            && !properties.GetBool(sen::attr::kRelationReadOnly, false)) {
        std::vector<std::string> sticky;
        if (StickyClassificationIds(&sticky) == B_OK) {
            for (const std::string& id : sticky)
                properties.AddString(sen::key::kClassifications, id.c_str());
        }
    }

    // associations are stored with the file that is classified, never with the classification entity: if a label is
    // dropped on a file, it is the file that gets the relation to the label
    if (IsMetaRelation(relationType)) {
        BString sourceType, targetType;
        entry_ref sourceCopy(source), targetCopy(target);
        GetTypeForRef(&sourceCopy, &sourceType);
        GetTypeForRef(&targetCopy, &targetType);
        if (IsClassification(sourceType) && ! IsClassification(targetType))
            std::swap(source, target);
    }

    sen::AttrSnapshot tx;
    BString relationId;
    bool created = false;
    BMessage inverseProperties;
    bool hasInverseProperties = message->FindMessage(sen::key::kInverseProperties, &inverseProperties) == B_OK;
    status = AddRelationTx(source, target, relationType, properties, relationConfig, &tx, &relationId, &created,
        hasInverseProperties ? &inverseProperties : NULL);

    if (status != B_OK) {
        tx.Restore();
        BString detail("couldn't create relation '");
        detail << relationType << "' from " << source.name << " to " << target.name << ": " << strerror(status);
        sen::reply::SetDetail(reply, detail.String());
        return status;
    }

    if (! relationId.IsEmpty())
        reply->AddString(sen::key::kRelationId, relationId);

    BString detail(created ? "created relation '" : "relation '");
    detail << relationType << "' from " << source.name << " to " << target.name << (created ? "" : " already exists");
    sen::reply::SetDetail(reply, detail.String());
    sen::reply::SetStatus(reply, created ? sen::status::kCreated : sen::status::kOk);
    reply->what = sen::cmd::kReplyRelations;

    return B_OK;
}

//
// remove
//

status_t RelationHandler::StoreImportedRelation(const entry_ref& source, const char* targetId, const char* relationType, const BMessage& properties, bool* created)
{
    *created = false;
    sen::AttrSnapshot tx;
    BMessage forward;
    status_t status = ReadRelationMessage(source, relationType, &forward);
    BString relationId;
    if (status == B_OK)
        status = sen::relation::AddSet(&forward, targetId, properties, &relationId);
    if (status == B_NAME_IN_USE)
        return B_OK;
    if (status == B_OK)
        status = StoreRelationMessage(source, relationType, forward, &tx);
    if (status == B_OK)
        status = ChangeTargetList(source, relationType, targetId, true, &tx);
    if (status != B_OK) {
        tx.Restore();
        return status;
    }
    *created = true;
    return B_OK;
}

status_t RelationHandler::GetTargetIdParameter(const BMessage* message, BString* targetId)
{
    // the target is given by its entry_ref, or by its ID if it is gone (a relation to a target that does not exist any more)
    if (message->HasRef(sen::key::kTargetRef)) {
        entry_ref target;
        status_t status = GetMessageParameter(message, sen::key::kTargetRef, NULL, &target);
        if (status != B_OK)
            return status;

        char id[sen::id::kLength];
        status = GetOrCreateId(&target, id, false);
        if (status != B_OK)
            return status;
        targetId->SetTo(id);
        return B_OK;
    }

    return GetMessageParameter(message, sen::key::kTargetId, targetId);
}

/** a relation that is read-only (the property SEN:REL:readonly) can be changed only with the override of the sender */
static bool
IsReadOnly(const BMessage& properties)
{
    return properties.GetBool(sen::attr::kRelationReadOnly, false);
}

// An association is stored with the file that is classified (AddRelation turns it round when needed). One that is named from the side of the
// classification, as by the folder of what has a topic, is that of the file.
void RelationHandler::TurnToClassifiedFile(const char* relationType, entry_ref* source, BString* targetId)
{
    if (!IsMetaRelation(relationType))
        return;
    BString sourceType, targetType;
    entry_ref sourceCopy(*source), target;
    GetTypeForRef(&sourceCopy, &sourceType);
    if (!IsClassification(sourceType) || QueryForUniqueSenId(targetId->String(), &target, true) != B_OK)
        return;
    entry_ref targetCopy(target);
    GetTypeForRef(&targetCopy, &targetType);
    char classificationId[sen::id::kLength];
    if (IsClassification(targetType) || GetOrCreateId(source, classificationId, false) != B_OK)
        return;
    *source = target;
    targetId->SetTo(classificationId);
}

status_t RelationHandler::RemoveRelationTx(const entry_ref& source, const char* relationType, const char* targetId,
                                           const char* relationId, bool allSets, sen::AttrSnapshot* tx,
                                           BString* removedRelationId, bool allowReadOnly)
{
    BMessage forward;
    status_t status = ReadRelationMessage(source, relationType, &forward);
    if (status != B_OK)
        return status;

    int32 index = 0;
    if (! allSets) {
        status = sen::relation::FindSet(forward, targetId, relationId, &index);
        if (status != B_OK)
            return status;

        BMessage removed;
        if (sen::relation::GetSet(forward, targetId, index, &removed) == B_OK) {
            if (IsReadOnly(removed) && !allowReadOnly)
                return B_NOT_ALLOWED;
            removedRelationId->SetTo(removed.GetString(sen::key::kRelationId, ""));
        }
        status = sen::relation::RemoveSet(&forward, targetId, index);
    } else {
        int32 sets = sen::relation::CountSets(forward, targetId);
        if (sets == 0)
            return B_NAME_NOT_FOUND;
        for (int32 set = 0; set < sets && !allowReadOnly; set++) {
            BMessage each;
            if (sen::relation::GetSet(forward, targetId, set, &each) == B_OK && IsReadOnly(each))
                return B_NOT_ALLOWED;
        }
        status = forward.RemoveName(targetId);
    }
    if (status != B_OK)
        return status;

    status = StoreRelationMessage(source, relationType, forward, tx);
    if (status == B_OK && sen::relation::CountSets(forward, targetId) == 0)
        status = ChangeTargetList(source, relationType, targetId, false, tx);
    if (status != B_OK)
        return status;

    // the opposite direction at the target, if there is one: the same relation (same relation id, or the only one)
    // (a target in the Trash has it, too: it has to be in step when the file is restored)
    entry_ref target;
    char sourceId[sen::id::kLength];
    if (QueryForUniqueSenId(targetId, &target, true) != B_OK || target == source
            || GetOrCreateId(&source, sourceId, false) != B_OK) {
        return B_OK;    // the target is gone, or there is nothing to keep in step
    }

    BMessage inverse;
    if (ReadRelationMessage(target, relationType, &inverse) != B_OK || sen::relation::CountSets(inverse, sourceId) == 0)
        return B_OK;    // unidirectional, or never written

    if (allSets) {
        inverse.RemoveName(sourceId);
    } else {
        int32 inverseIndex = -1;
        if (sen::relation::FindSet(inverse, sourceId, removedRelationId->String(), &inverseIndex) != B_OK)
            return B_OK;
        status = sen::relation::RemoveSet(&inverse, sourceId, inverseIndex);
        if (status != B_OK)
            return status;
    }

    status = StoreRelationMessage(target, relationType, inverse, tx);
    if (status == B_OK && sen::relation::CountSets(inverse, sourceId) == 0)
        status = ChangeTargetList(target, relationType, sourceId, false, tx);
    return status;
}

status_t RelationHandler::RemoveRelationsMadeBy(const entry_ref& source, const char* provenance, sen::AttrSnapshot* tx, int32* removed,
                                                const std::set<std::string>* onlyTypes)
{
    if (provenance == NULL || provenance[0] == '\0')
        return B_BAD_VALUE;

    char sourceId[sen::id::kLength];
    if (GetOrCreateId(&source, sourceId, false) != B_OK)
        return B_OK;    // no ID: no relations, and nothing points to the file

    status_t failure = B_OK;
    // The sets of the relation `type` that `holder` has for the file with the ID `otherId` and that were made by the program, a set at a time (removing one writes the relations of the
    // type again, and with several sets for a target each has an ID). A set that is read-only, or one that cannot be told from the others, stays. @return how many were removed
    const auto removeSets = [&](const entry_ref& holder, const char* type, const char* otherId) -> int32 {
        int32 count = 0;
        if (onlyTypes != NULL && onlyTypes->count(type) == 0)
            return 0;
        for (int32 guard = 0; guard < 1000 && failure == B_OK; guard++) {
            BMessage current;
            if (ReadRelationMessage(holder, type, &current) != B_OK)
                break;
            const int32 sets = sen::relation::CountSets(current, otherId);
            int32 found = -1;
            BMessage set;
            for (int32 index = 0; index < sets && found < 0; index++) {
                if (current.FindMessage(otherId, index, &set) == B_OK
                        && strcmp(set.GetString(sen::onto::core::attr::kRelProvenance, ""), provenance) == 0 && !IsReadOnly(set)
                        // (a relation that was made restricted or private stays as it is: made again it would be open to everyone)
                        && sen::access::Parse(set.GetString(sen::access::kAttribute, "")) == sen::access::kPublic) {
                    found = index;
                }
            }
            if (found < 0)
                break;
            current.FindMessage(otherId, found, &set);
            const char* relationId = set.GetString(sen::key::kRelationId, "");
            if (sets > 1 && relationId[0] == '\0') {
                spdlog::warn("enrich: a relation '{}' of {} has no ID among several: it stays", type, holder.name);
                break;
            }
            BString removedId;
            const status_t status = RemoveRelationTx(holder, type, otherId, sets > 1 ? relationId : "", false, tx, &removedId);
            if (status != B_OK) {
                spdlog::warn("enrich: could not remove a relation '{}' of {} made by {}: {}", type, holder.name, provenance, strerror(status));
                failure = status;
                break;
            }
            count++;
        }
        return count;
    };

    std::set<std::string> types;    // (the types that lost a set at the file: a lazy one is worked out again when it is asked for)

    // what the file has: for each target the sets that the program made, and at the target the same relation, which is the opposite direction (it may be out of step: gone at the file, there still)
    BStringList names;
    if (ReadRelationNames(&source, &names) == B_OK) {
        for (int32 t = 0; t < names.CountStrings() && failure == B_OK; t++) {
            const char* type = names.StringAt(t).String();
            BMessage stored;
            if (ReadRelationMessage(source, type, &stored) != B_OK)
                continue;
            for (const std::string& targetId : sen::relation::TargetIds(stored)) {
                const int32 here = removeSets(source, type, targetId.c_str());
                if (here > 0)
                    types.insert(type);
                *removed += here;
                entry_ref target;
                if (failure == B_OK && QueryForUniqueSenId(targetId.c_str(), &target, true) == B_OK && !(target == source))
                    *removed += removeSets(target, type, sourceId);
            }
        }
    }

    // what other files have to the file (the authors of a paper keep the authorship when the opposite direction at the paper is gone)
    if (failure == B_OK) {
        BString predicate("(");
        predicate << sen::idlist::ContainsPredicate(sen::attr::kTo, sourceId).c_str() << ")";
        std::vector<entry_ref> holders;
        std::set<std::string> seen;
        if (sen::QueryAllVolumes(predicate.String(), &holders, NULL, true) == B_OK) {
            for (const entry_ref& holder : holders) {
                char holderId[sen::id::kLength];
                if (holder == source || GetOrCreateId(&holder, holderId, false) != B_OK || !seen.insert(holderId).second || strcmp(holderId, sourceId) == 0)
                    continue;
                BStringList holderTypes;
                ReadRelationNames(&holder, &holderTypes);
                for (int32 t = 0; t < holderTypes.CountStrings() && failure == B_OK; t++) {
                    const char* type = holderTypes.StringAt(t).String();
                    const int32 there = removeSets(holder, type, sourceId);
                    *removed += there;
                    if (there > 0 && failure == B_OK)
                        *removed += removeSets(source, type, holderId);
                }
            }
        }
    }

    // a relation that is worked out when it is asked for (the citations of a paper) is marked as worked out: it is no more, so it is worked out again, with what the plugin knows now
    for (const std::string& type : types)
        ForgetResolved(source, type.c_str(), tx);
    return failure;
}

void RelationHandler::ForgetResolved(const entry_ref& source, const char* relationType, sen::AttrSnapshot* tx)
{
    BMessage stored;
    if (ReadRelationMessage(source, relationType, &stored) == B_OK && stored.HasData(sen::key::kResolvedAt, B_TIME_TYPE)) {
        stored.RemoveName(sen::key::kResolvedAt);
        StoreRelationMessage(source, relationType, stored, tx);
    }
}

int32 RelationHandler::CountRelationsMadeBy(const entry_ref& source, const char* provenance)
{
    BStringList types;
    if (ReadRelationNames(&source, &types) != B_OK)
        return 0;
    int32 count = 0;
    for (int32 t = 0; t < types.CountStrings(); t++) {
        BMessage stored;
        if (ReadRelationMessage(source, types.StringAt(t).String(), &stored) != B_OK)
            continue;
        for (const std::string& targetId : sen::relation::TargetIds(stored)) {
            BMessage set;
            for (int32 index = 0; stored.FindMessage(targetId.c_str(), index, &set) == B_OK; index++) {
                if (strcmp(set.GetString(sen::onto::core::attr::kRelProvenance, ""), provenance) == 0)
                    count++;
            }
        }
    }
    return count;
}

status_t RelationHandler::RemoveMadeBy(const BMessage* message, BMessage* reply)
{
    entry_ref source;
    status_t status = GetMessageParameter(message, sen::key::kSourceRef, NULL, &source);
    if (status != B_OK)
        return status;

    BString provenance(message->GetString(sen::onto::core::attr::kRelProvenance, ""));
    if (provenance.IsEmpty())
        provenance = SenderOf(message);
    if (provenance.IsEmpty())
        return B_BAD_VALUE;

    std::set<std::string> types;
    BString type;
    for (int32 i = 0; message->FindString("types", i, &type) == B_OK; i++)
        types.insert(type.String());

    sen::AttrSnapshot tx;
    int32 removed = 0;
    status = RemoveRelationsMadeBy(source, provenance.String(), &tx, &removed, types.empty() ? NULL : &types);
    if (status != B_OK) {
        tx.Restore();
        sen::reply::SetDetail(reply, (BString("couldn't remove relations of ") << source.name << " created by " << provenance << ": " << strerror(status)).String());
        return status;
    }
    reply->what = sen::cmd::kReplyRelations;
    reply->AddInt32(sen::key::kCount, removed);
    return B_OK;
}

status_t RelationHandler::RemoveRelation(const BMessage* message, BMessage* reply)
{
    entry_ref source;
    status_t status = GetMessageParameter(message, sen::key::kSourceRef, NULL, &source);
    if (status != B_OK)
        return status;

    BString relationType;
    if ((status = GetMessageParameter(message, sen::key::kRelationType, &relationType)) != B_OK)
        return status;

    BString targetId;
    if ((status = GetTargetIdParameter(message, &targetId)) != B_OK)
        return status;

    // without a relation id all relations of the type to the target are meant if there is more than one
    BString relationId;
    message->FindString(sen::key::kRelationId, &relationId);
    bool allSets = message->GetBool(sen::key::kAllRelations, false);
    TurnToClassifiedFile(relationType.String(), &source, &targetId);

    sen::AttrSnapshot tx;
    BString removedId;
    status = RemoveRelationTx(source, relationType.String(), targetId.String(), relationId.String(), allSets, &tx, &removedId,
        message->GetBool(sen::key::kOverride, false));

    if (status != B_OK) {
        tx.Restore();
        if (status == B_BAD_VALUE)
            sen::reply::SetStatus(reply, sen::status::kErrAmbiguousRelation);
        else if (status == B_NAME_NOT_FOUND)
            sen::reply::SetStatus(reply, sen::status::kErrRelationNotFound);
        else if (status == B_NOT_ALLOWED)
            sen::reply::SetStatus(reply, sen::status::kErrForbidden);
        BString detail("couldn't remove relation '");
        detail << relationType << "' from " << source.name << " to " << targetId << ": " << strerror(status);
        sen::reply::SetDetail(reply, detail.String());
        return status;
    }

    reply->what = sen::cmd::kReplyRelations;
    sen::reply::SetDetail(reply, (BString("removed relation '") << relationType << "' from " << source.name
        << " to " << targetId).String());
    return B_OK;
}

status_t RelationHandler::RemoveIncomingRelations(const entry_ref& target, const char* onlyType, bool allowReadOnly,
                                                  sen::AttrSnapshot* tx, int32* removed)
{
    char targetId[sen::id::kLength];
    status_t status = GetOrCreateId(&target, targetId, false);
    if (status == B_ENTRY_NOT_FOUND || status == B_NAME_NOT_FOUND)
        return B_OK;    // no ID: nothing can point to the file
    if (status != B_OK)
        return status;
    return RemoveIncomingRelationsOfId(targetId, &target, onlyType, allowReadOnly, tx, removed);
}

status_t RelationHandler::RemoveIncomingRelationsOfId(const char* targetId, const entry_ref* target, const char* onlyType, bool allowReadOnly,
                                                      sen::AttrSnapshot* tx, int32* removed, bool resolveAgain)
{
    status_t status = B_OK;

    // the files that list the target: relations are in SEN:TO, associations and classifications in SEN:META
    std::vector<entry_ref> files;
    for (const char* list : {sen::attr::kTo, sen::attr::kMeta}) {
        BString predicate("(");
        predicate << sen::idlist::ContainsPredicate(list, targetId).c_str() << ")";
        std::vector<entry_ref> found;
        // (also the files in the Trash: what they keep of a file that is gone for good must go, or it is dangling when they are restored)
        if (sen::QueryAllVolumes(predicate.String(), &found, NULL, true) == B_OK)
            files.insert(files.end(), found.begin(), found.end());
    }

    // (a query can report a file more than once, and the same file for both lists: the SEN:ID is the identity)
    std::set<std::string> seen;
    for (const entry_ref& file : files) {
        if (target != NULL && file == *target)
            continue;
        char fileId[sen::id::kLength];
        if (GetOrCreateId(&file, fileId, false) != B_OK || !seen.insert(fileId).second || strcmp(fileId, targetId) == 0)
            continue;

        BStringList types;
        if (onlyType != NULL)
            types.Add(onlyType);
        else
            ReadRelationNames(&file, &types);

        for (int32 t = 0; t < types.CountStrings(); t++) {
            BMessage stored;
            if (ReadRelationMessage(file, types.StringAt(t).String(), &stored) != B_OK || sen::relation::CountSets(stored, targetId) == 0)
                continue;

            BString removedId;
            status = RemoveRelationTx(file, types.StringAt(t).String(), targetId, "", true, tx, &removedId, allowReadOnly);
            if (status == B_NOT_ALLOWED) {
                status = B_OK;      // read-only relations stay
                continue;
            }
            if (status != B_OK)
                return status;
            (*removed)++;
            // (what a lazy relation found is gone: it is worked out again when it is asked for, so that it is offered again)
            if (resolveAgain)
                ForgetResolved(file, types.StringAt(t).String(), tx);
        }
    }
    return B_OK;
}

status_t RelationHandler::RemoveReferences(const BMessage* message, BMessage* reply)
{
    BString id;
    if (message->FindString(sen::attr::kId, &id) != B_OK || id.IsEmpty())
        return B_BAD_VALUE;
    entry_ref gone;
    const bool hasGone = message->FindRef(sen::key::kSourceRef, &gone) == B_OK;

    // another file with the ID (a copy that is kept) is the file as well: what points to the ID stays
    std::vector<entry_ref> holders;
    if (QueryAllForSenId(id.String(), &holders) == B_OK) {
        for (const entry_ref& holder : holders) {
            if (!hasGone || !(holder == gone)) {
                spdlog::debug("references to {} are kept: {} has the ID as well", id.String(), holder.name);
                sen::reply::SetDetail(reply, "another file shares this ID — nothing removed");
                return B_OK;
            }
        }
    }

    sen::AttrSnapshot tx;
    int32 removed = 0;
    status_t status = RemoveIncomingRelationsOfId(id.String(), hasGone ? &gone : NULL, NULL, true, &tx, &removed, true);
    if (status != B_OK) {
        tx.Restore();
        sen::reply::SetDetail(reply, (BString("couldn't remove references to ") << id << ": " << strerror(status)).String());
        return status;
    }

    spdlog::debug("removed {} references to the deleted file {}", (int) removed, id.String());
    reply->what = sen::cmd::kReplyRelations;
    reply->AddInt32(sen::key::kCount, removed);
    return B_OK;
}

status_t RelationHandler::RemoveAllRelations(const BMessage* message, BMessage* reply)
{
    entry_ref source;
    status_t status = GetMessageParameter(message, sen::key::kSourceRef, NULL, &source);
    if (status != B_OK)
        return status;

    // all types, or one
    BStringList types;
    BString onlyType;
    if (message->FindString(sen::key::kRelationType, &onlyType) == B_OK)
        types.Add(onlyType);
    else
        ReadRelationNames(&source, &types);     // its result is the end of the attributes, not an error

    sen::AttrSnapshot tx;
    int32 removed = 0;
    bool staleOnly = message->GetBool(sen::key::kStaleOnly, false);

    for (int32 t = 0; t < types.CountStrings() && status == B_OK; t++) {
        const BString& type = types.StringAt(t);

        BMessage relations;
        status = ReadRelationMessage(source, type.String(), &relations);
        if (status != B_OK)
            break;

        // collect first: removing changes the message
        // (the targets: a pending item has none, it is not a relation to a file that is gone)
        std::vector<std::string> targets = sen::relation::TargetIds(relations);

        for (const std::string& targetId : targets) {
            // only what is stale, if asked: what is read-only (those of the ontologies) or points to a file that is gone, not the relations
            // that users made to files that are there
            if (staleOnly) {
                int32 sets = sen::relation::CountSets(relations, targetId.c_str());
                bool allReadOnly = sets > 0;
                for (int32 set = 0; set < sets && allReadOnly; set++) {
                    BMessage each;
                    allReadOnly = sen::relation::GetSet(relations, targetId.c_str(), set, &each) == B_OK && IsReadOnly(each);
                }
                entry_ref targetRef;
                // (gone is gone for good: a file in the Trash keeps its relations until the Trash is emptied)
                bool gone = QueryForUniqueSenId(targetId.c_str(), &targetRef, true) != B_OK;
                if (!allReadOnly && !gone)
                    continue;
            }

            BString removedId;
            status = RemoveRelationTx(source, type.String(), targetId.c_str(), "", true, &tx, &removedId,
                staleOnly || message->GetBool(sen::key::kOverride, false));
            if (status == B_NOT_ALLOWED) {
                status = B_OK;      // read-only relations stay
                continue;
            }
            if (status != B_OK)
                break;
            removed++;
            if (staleOnly)
                ForgetResolved(source, type.String(), &tx);
        }
    }

    // what other files have to this one and keep only with themselves (the one-way relations): not for a clean-up of stale relations, the file is there
    if (status == B_OK && !staleOnly)
        status = RemoveIncomingRelations(source, onlyType.IsEmpty() ? NULL : onlyType.String(), message->GetBool(sen::key::kOverride, false), &tx, &removed);

    if (status != B_OK) {
        tx.Restore();
        sen::reply::SetDetail(reply, (BString("couldn't remove relations of ") << source.name << ": " << strerror(status)).String());
        return status;
    }

    reply->what = sen::cmd::kReplyRelations;
    reply->AddInt32(sen::key::kCount, removed);
    sen::reply::SetDetail(reply, (BString("removed ") << removed << " relation target(s) of " << source.name).String());
    return B_OK;
}

//
// update
//

status_t RelationHandler::UpdateRelation(const BMessage* message, BMessage* reply)
{
    entry_ref source;
    status_t status = GetMessageParameter(message, sen::key::kSourceRef, NULL, &source);
    if (status != B_OK)
        return status;

    BString relationTypeStr;
    if ((status = GetMessageParameter(message, sen::key::kRelationType, &relationTypeStr)) != B_OK)
        return status;
    const char* relationType = relationTypeStr.String();

    BString targetId;
    if ((status = GetTargetIdParameter(message, &targetId)) != B_OK)
        return status;

    BString relationId;
    message->FindString(sen::key::kRelationId, &relationId);
    TurnToClassifiedFile(relationType, &source, &targetId);

    BMessage relationConfig;
    if ((status = GetRelationConfig(relationType, &relationConfig)) != B_OK) {
        sen::reply::SetStatus(reply, sen::status::kErrUnknownRelationType);
        return status;
    }

    sen::AttrSnapshot tx;

    BMessage newProperties;
    bool hasProperties = message->FindMessage(sen::key::kRelationProperties, &newProperties) == B_OK;

    // 1. new properties: replace them in the relation and its opposite direction
    BMessage forward;
    int32 index = 0;
    status = ReadRelationMessage(source, relationType, &forward);
    if (status == B_OK)
        status = sen::relation::FindSet(forward, targetId.String(), relationId.String(), &index);

    BMessage current;
    if (status == B_OK)
        status = sen::relation::GetSet(forward, targetId.String(), index, &current);
    if (status == B_OK)
        relationId.SetTo(current.GetString(sen::key::kRelationId, ""));
    if (status == B_OK && IsReadOnly(current) && !message->GetBool(sen::key::kOverride, false))
        status = B_NOT_ALLOWED;

    if (status == B_OK && hasProperties) {
        sen::relation::Touch(&newProperties);
        status = sen::relation::ReplaceSet(&forward, targetId.String(), index, ForwardProperties(relationConfig, newProperties));
        if (status == B_OK)
            status = StoreRelationMessage(source, relationType, forward, &tx);

        entry_ref target;
        char sourceId[sen::id::kLength];
        if (status == B_OK && QueryForUniqueSenId(targetId.String(), &target) == B_OK && ! (target == source)
                && GetOrCreateId(&source, sourceId, false) == B_OK) {
            BMessage inverse;
            int32 inverseIndex = -1;
            if (ReadRelationMessage(target, relationType, &inverse) == B_OK
                    && sen::relation::FindSet(inverse, sourceId, relationId.String(), &inverseIndex) == B_OK) {
                BMessage existing;
                sen::relation::GetSet(inverse, sourceId, inverseIndex, &existing);

                // the opposite direction keeps its own label
                BMessage inverseProperties = InverseProperties(relationConfig, newProperties);
                const char* label = existing.GetString(sen::attr::kRelationLabel, "");
                if (label[0] != '\0') {
                    inverseProperties.RemoveName(sen::attr::kRelationLabel);
                    inverseProperties.AddString(sen::attr::kRelationLabel, label);
                }
                status = sen::relation::ReplaceSet(&inverse, sourceId, inverseIndex, inverseProperties);
                if (status == B_OK)
                    status = StoreRelationMessage(target, relationType, inverse, &tx);
            }
        }
    }

    // 2. a new target or a new type: the relation moves (added at the new place, then removed from the old one)
    entry_ref newTarget;
    BString newTypeStr;
    bool hasNewTarget = message->FindRef(sen::key::kNewTargetRef, &newTarget) == B_OK;
    bool hasNewType = message->FindString(sen::key::kNewRelationType, &newTypeStr) == B_OK;

    if (status == B_OK && (hasNewTarget || hasNewType)) {
        const char* newType = hasNewType ? newTypeStr.String() : relationType;

        entry_ref oldTarget;
        if (! hasNewTarget && QueryForUniqueSenId(targetId.String(), &oldTarget) != B_OK) {
            status = B_ENTRY_NOT_FOUND;     // the target is gone and no new one given
        } else {
            entry_ref moveTo = hasNewTarget ? newTarget : oldTarget;
            char moveToId[sen::id::kLength];
            bool same = GetOrCreateId(&moveTo, moveToId, false) == B_OK && targetId == moveToId
                && strcmp(newType, relationType) == 0;

            if (! same) {
                BMessage newConfig;
                status = GetRelationConfig(newType, &newConfig);

                // carry the properties of the relation along (the updated ones)
                BMessage moved;
                if (status == B_OK)
                    status = ReadRelationMessage(source, relationType, &forward);
                if (status == B_OK)
                    status = sen::relation::FindSet(forward, targetId.String(), relationId.String(), &index);
                if (status == B_OK)
                    status = sen::relation::GetSet(forward, targetId.String(), index, &moved);
                if (status == B_OK) {
                    moved.RemoveName(sen::key::kRelationId);
                    // (it is written now)
                    moved.RemoveName(sen::onto::core::attr::kRelRefreshed);
                    // the label of the type that it leaves is not one of the new type
                    BMessage direction;
                    if (strcmp(newType, relationType) != 0 && relationConfig.FindMessage(sen::conf::kRelation, &direction) == B_OK
                            && strcmp(moved.GetString(sen::attr::kRelationLabel, ""), direction.GetString(sen::attr::kRelationLabel, "")) == 0)
                        moved.RemoveName(sen::attr::kRelationLabel);
                }

                BString addedId, removedId;
                bool created = false;
                if (status == B_OK)
                    status = AddRelationTx(source, moveTo, newType, moved, newConfig, &tx, &addedId, &created);
                if (status == B_OK)
                    status = RemoveRelationTx(source, relationType, targetId.String(), relationId.String(), false, &tx, &removedId,
                        true);      // the check was done above
                if (status == B_OK && ! addedId.IsEmpty())
                    reply->AddString(sen::key::kRelationId, addedId);
            }
        }
    }

    if (status != B_OK) {
        tx.Restore();
        if (status == B_BAD_VALUE)
            sen::reply::SetStatus(reply, sen::status::kErrAmbiguousRelation);
        else if (status == B_NAME_NOT_FOUND)
            sen::reply::SetStatus(reply, sen::status::kErrRelationNotFound);
        else if (status == B_NOT_ALLOWED)
            sen::reply::SetStatus(reply, sen::status::kErrForbidden);
        sen::reply::SetDetail(reply, (BString("couldn't update relation '") << relationType << "' of " << source.name
            << ": " << strerror(status)).String());
        return status;
    }

    reply->what = sen::cmd::kReplyRelations;
    sen::reply::SetDetail(reply, (BString("updated relation '") << relationType << "' of " << source.name).String());
    return B_OK;
}

//
// the relations that point to a file
//

bool RelationHandler::HasReverseRelations(const entry_ref* ref, const char* relationType)
{
    char sourceId[sen::id::kLength];
    if (GetOrCreateId(ref, sourceId, false) != B_OK)
        return false;       // no ID: nothing can point to the file

    std::vector<entry_ref> files;
    if (sen::QueryAllVolumes(sen::idlist::ContainsPredicate(ListAttrFor(relationType), sourceId).c_str(), &files) != B_OK)
        return false;
    // (the list of a file holds the targets of ALL its relations: only a file that has this type of relation to the file counts, or every type that is stored at one side only
    // would be offered for each file that something points to)
    for (const entry_ref& file : files) {
        if (file == *ref)
            continue;
        BMessage stored;
        if (ReadRelationMessage(file, relationType, &stored) == B_OK && sen::relation::CountSets(stored, sourceId) > 0)
            return true;
    }
    return false;
}

status_t RelationHandler::ResolveReverseRelations(const entry_ref* ref, const char* relationType,
                                                  const BMessage& relationConfig, BMessage* relations, BMessage* idToRef)
{
    char sourceId[sen::id::kLength];
    status_t status = GetOrCreateId(ref, sourceId, false);
    if (status == B_ENTRY_NOT_FOUND || status == B_NAME_NOT_FOUND)
        return B_OK;    // no ID: nothing can point to the file
    if (status != B_OK)
        return status;

    BString predicate("(");
    predicate << sen::idlist::ContainsPredicate(ListAttrFor(relationType), sourceId).c_str() << ")";

    std::vector<entry_ref> files;
    status = sen::QueryAllVolumes(predicate.String(), &files);
    if (status != B_OK)
        return status;

    BMessage inverseConfig;
    relationConfig.FindMessage(sen::conf::kInverse, &inverseConfig);
    const char* inverseLabel = inverseConfig.GetString(sen::attr::kRelationLabel, "");

    // (a query can report the same file more than once: the sets of a file are added once. The identity in the graph is the SEN:ID, which every file that is found has: it is
    // what the query was for, and what the relations are keyed by)
    std::set<std::string> seen;
    for (const entry_ref& file : files) {
        if (file == *ref)
            continue;

        char fileId[sen::id::kLength];
        BMessage stored;
        if (GetOrCreateId(&file, fileId, false) != B_OK || !seen.insert(fileId).second || ReadRelationMessage(file, relationType, &stored) != B_OK)
            continue;

        int32 sets = sen::relation::CountSets(stored, sourceId);
        for (int32 i = 0; i < sets; i++) {
            BMessage set;
            if (sen::relation::GetSet(stored, sourceId, i, &set) != B_OK)
                continue;
            if (inverseLabel[0] != '\0') {
                set.RemoveName(sen::attr::kRelationLabel);
                set.AddString(sen::attr::kRelationLabel, inverseLabel);
            }
            relations->AddMessage(fileId, &set);
        }
        if (sets > 0 && idToRef != NULL)
            idToRef->AddRef(fileId, &file);
    }

    return B_OK;
}
