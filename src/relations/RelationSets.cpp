/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#include "RelationSets.h"

#include <string.h>
#include <time.h>

#include <vector>

#include <sen/Sen.h>
#include <sen/SenAccess.h>
#include <sen/SenConfidence.h>
#include <sen/SenOntoCore.h>

namespace sen {
namespace relation {

namespace {

/** the properties without the relation id: what is stored */
BMessage
WithoutId(const BMessage& set)
{
    BMessage copy(set);
    copy.RemoveName(key::kRelationId);
    return copy;
}

/** the properties that make two sets the same: without the relation id, and without the provenance, the confidence and the access level (who made a relation, how sure it is and who may see
 *  it do not make it another one) */
BMessage
Identity(const BMessage& set)
{
    BMessage copy(WithoutId(set));
    copy.RemoveName(onto::core::attr::kRelProvenance);
    copy.RemoveName(onto::core::attr::kRelOrigin);
    copy.RemoveName(onto::core::attr::kRelConfidence);
    copy.RemoveName(onto::core::attr::kRelRefreshed);
    copy.RemoveName(access::kAttribute);
    return copy;
}

void
StoreId(BMessage* relations, const char* targetId, int32 index, const char* relationId)
{
    BMessage set;
    if (relations->FindMessage(targetId, index, &set) != B_OK)
        return;

    set.RemoveName(key::kRelationId);
    if (relationId != NULL && relationId[0] != '\0')
        set.AddString(key::kRelationId, relationId);
    relations->ReplaceMessage(targetId, index, &set);
}

}   // namespace

int32
CountSets(const BMessage& relations, const char* targetId)
{
    type_code type;
    int32 count = 0;
    if (relations.GetInfo(targetId, &type, &count) != B_OK || type != B_MESSAGE_TYPE)
        return 0;
    return count;
}

int32
CountTargets(const BMessage& relations)
{
    return (int32)TargetIds(relations).size();
}

bool
IsEmpty(const BMessage& relations)
{
    return CountTargets(relations) == 0 && CountPending(relations) == 0 && !relations.HasData(key::kResolvedAt, B_TIME_TYPE);
}

bool
IsPending(const BMessage& relations, const char* field)
{
    BMessage first;
    return relations.FindMessage(field, 0, &first) == B_OK && first.GetBool(key::kPending, false);
}

int32
CountPending(const BMessage& relations)
{
    int32 count = 0;
    char* name;
    type_code type;
    for (int32 index = 0; relations.GetInfo(B_MESSAGE_TYPE, index, &name, &type) == B_OK; index++)
        count += IsPending(relations, name);
    return count;
}

std::vector<std::string>
TargetIds(const BMessage& relations)
{
    std::vector<std::string> ids;
    char* name;
    type_code type;
    for (int32 index = 0; relations.GetInfo(B_MESSAGE_TYPE, index, &name, &type) == B_OK; index++) {
        if (!IsPending(relations, name))
            ids.push_back(name);
    }
    return ids;
}

status_t
AddPending(BMessage* relations, const char* field, const BMessage& properties)
{
    if (field[0] == '\0' || (relations->HasMessage(field) && !IsPending(*relations, field)))
        return B_BAD_VALUE;
    BMessage marked(properties);
    marked.RemoveName(key::kPending);
    marked.AddBool(key::kPending, true);
    BString relationId;
    return AddSet(relations, field, marked, &relationId);
}

bool
RemovePending(BMessage* relations, const char* field)
{
    if (!IsPending(*relations, field))
        return false;
    relations->RemoveName(field);
    return true;
}

void
TakePending(BMessage* relations, BMessage* pending)
{
    if (pending != NULL)
        pending->MakeEmpty();
    std::vector<std::string> fields;
    char* name;
    type_code type;
    for (int32 index = 0; relations->GetInfo(B_MESSAGE_TYPE, index, &name, &type) == B_OK; index++) {
        if (IsPending(*relations, name))
            fields.push_back(name);
    }
    for (const std::string& field : fields) {
        BMessage set;
        for (int32 each = 0; pending != NULL && relations->FindMessage(field.c_str(), each, &set) == B_OK; each++)
            pending->AddMessage(field.c_str(), &set);
        relations->RemoveName(field.c_str());
    }
    const void* data;
    ssize_t size;
    if (pending != NULL && relations->FindData(key::kResolvedAt, B_TIME_TYPE, &data, &size) == B_OK)
        pending->AddData(key::kResolvedAt, B_TIME_TYPE, data, size);
    relations->RemoveName(key::kResolvedAt);
}

void
Touch(BMessage* set)
{
    const time_t now = time(NULL);
    set->RemoveName(onto::core::attr::kRelRefreshed);
    set->AddData(onto::core::attr::kRelRefreshed, B_TIME_TYPE, &now, sizeof(now));
}

bool
FillProvenance(BMessage* relations, const char* targetId, const BMessage& properties)
{
    const char* creator = properties.GetString(onto::core::attr::kRelProvenance, "");
    if (creator[0] == '\0')
        return false;

    const BMessage wanted = Identity(properties);
    const int32 count = CountSets(*relations, targetId);
    for (int32 i = 0; i < count; i++) {
        BMessage existing;
        if (relations->FindMessage(targetId, i, &existing) != B_OK || existing.HasString(onto::core::attr::kRelProvenance))
            continue;
        if (Identity(existing).HasSameData(wanted)) {
            existing.AddString(onto::core::attr::kRelProvenance, creator);
            Touch(&existing);
            return relations->ReplaceMessage(targetId, i, &existing) == B_OK;
        }
    }
    return false;
}

bool
MergeConfidence(BMessage* relations, const char* targetId, const BMessage& properties)
{
    float incoming;
    if (properties.FindFloat(onto::core::attr::kRelConfidence, &incoming) != B_OK)
        return false;

    const BMessage wanted = Identity(properties);
    const int32 count = CountSets(*relations, targetId);
    for (int32 i = 0; i < count; i++) {
        BMessage existing;
        if (relations->FindMessage(targetId, i, &existing) != B_OK || !Identity(existing).HasSameData(wanted))
            continue;
        float stored;
        // (a relation without a value was made or confirmed by a person, or by a source that states it: it stays so)
        if (existing.FindFloat(onto::core::attr::kRelConfidence, &stored) != B_OK)
            return false;
        const float merged = (float)confidence::Merge(stored, incoming);
        if (merged == stored)
            return false;
        existing.ReplaceFloat(onto::core::attr::kRelConfidence, merged);
        Touch(&existing);
        return relations->ReplaceMessage(targetId, i, &existing) == B_OK;
    }
    return false;
}

status_t
AddSet(BMessage* relations, const char* targetId, const BMessage& properties, BString* relationId)
{
    relationId->SetTo("");

    const BMessage wanted = WithoutId(properties);
    int32 count = CountSets(*relations, targetId);

    for (int32 i = 0; i < count; i++) {
        BMessage existing;
        if (relations->FindMessage(targetId, i, &existing) != B_OK)
            continue;
        if (Identity(existing).HasSameData(Identity(wanted))) {
            relationId->SetTo(existing.GetString(key::kRelationId, ""));
            return B_NAME_IN_USE;
        }
    }

    BMessage added(wanted);
    // (a set that brings its time, from an import, keeps it)
    if (!added.HasData(onto::core::attr::kRelRefreshed, B_TIME_TYPE))
        Touch(&added);
    if (count >= 1) {
        // several relations of one type between the same two files: each needs an identity now
        for (int32 i = 0; i < count; i++) {
            BMessage existing;
            if (relations->FindMessage(targetId, i, &existing) == B_OK && ! existing.HasString(key::kRelationId))
                StoreId(relations, targetId, i, id::New().c_str());
        }
        relationId->SetTo(id::New().c_str());
        added.AddString(key::kRelationId, relationId->String());
    }

    return relations->AddMessage(targetId, &added);
}

status_t
FindSet(const BMessage& relations, const char* targetId, const char* relationId, int32* index)
{
    int32 count = CountSets(relations, targetId);
    if (count == 0)
        return B_NAME_NOT_FOUND;

    if (relationId == NULL || relationId[0] == '\0') {
        if (count > 1)
            return B_BAD_VALUE;
        *index = 0;
        return B_OK;
    }

    for (int32 i = 0; i < count; i++) {
        BMessage set;
        if (relations.FindMessage(targetId, i, &set) == B_OK && strcmp(set.GetString(key::kRelationId, ""), relationId) == 0) {
            *index = i;
            return B_OK;
        }
    }
    return B_NAME_NOT_FOUND;
}

status_t
GetSet(const BMessage& relations, const char* targetId, int32 index, BMessage* properties)
{
    return relations.FindMessage(targetId, index, properties);
}

status_t
ReplaceSet(BMessage* relations, const char* targetId, int32 index, const BMessage& properties)
{
    BMessage existing;
    status_t status = relations->FindMessage(targetId, index, &existing);
    if (status != B_OK)
        return status;

    BMessage replacement = WithoutId(properties);
    const char* relationId = NULL;
    if (existing.FindString(key::kRelationId, &relationId) == B_OK)
        replacement.AddString(key::kRelationId, relationId);

    return relations->ReplaceMessage(targetId, index, &replacement);
}

status_t
RemoveSet(BMessage* relations, const char* targetId, int32 index)
{
    int32 count = CountSets(*relations, targetId);
    if (index < 0 || index >= count)
        return B_BAD_INDEX;

    status_t status = relations->RemoveData(targetId, index);
    if (status != B_OK)
        return status;

    // a relation that is the only one of its target is identified by source, type and target again
    if (count == 2)
        StoreId(relations, targetId, 0, NULL);

    return B_OK;
}

status_t
SetRelationId(BMessage* relations, const char* targetId, int32 index, const char* relationId)
{
    if (index < 0 || index >= CountSets(*relations, targetId))
        return B_BAD_INDEX;
    StoreId(relations, targetId, index, relationId);
    return B_OK;
}

}   // namespace relation
}   // namespace sen
