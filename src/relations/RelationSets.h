/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Message.h>
#include <String.h>

#include <string>
#include <vector>

/**
 * @file RelationSets.h
 * @brief The relations of one type of a file: target ID -> one or more sets of properties.
 *
 * The attribute `SEN:REL:<type>` of a file holds a message with a field per target, named by the `SEN:ID` of the target.
 * Each field is an array of messages, one per relation of this type to that target (a note can refer to several pages of
 * one document), a "set of properties" (page, label, ...). The sets are in the order in which they were added.
 *
 * A single relation is identified by source, type and target. Only when there are several sets for the same target each
 * set also has a relation id (`SEN:REL:relationId`, a TSID), added when the second set is created and removed again when only
 * one is left. A relation and its opposite direction are kept in step: the same index, the same relation id.
 *
 * Nothing here touches the file system: the functions work on the message only.
 */
namespace sen {
namespace relation {

/** @return how many property sets the relations have for the target. */
int32 CountSets(const BMessage& relations, const char* targetId);

/** @return true if there is no target in the relations, no pending item, and nothing says that a lazy relation was worked out (key::kResolvedAt): the attribute can go. */
bool IsEmpty(const BMessage& relations);

/** @return the number of targets in the relations (not the pending items). */
int32 CountTargets(const BMessage& relations);

/**
 * @brief Add a set of properties for a target.
 *
 * A set with the same properties (the relation id does not count) is not added twice. When the target has a set already,
 * all its sets get a relation id (also the ones that were added before).
 *
 * @param relations  the relations of one type of a file
 * @param targetId   the `SEN:ID` of the target
 * @param properties the properties of the new relation
 * @param relationId receives the relation id of the new set, empty if it is the only one of the target
 * @return B_OK if added, B_NAME_IN_USE if the same set exists (relationId is then the one of that set)
 */
status_t AddSet(BMessage* relations, const char* targetId, const BMessage& properties, BString* relationId);

/** Notes on a set that it is written now (pav:lastRefreshedOn); not part of what makes two relations the same. */
void Touch(BMessage* set);

/**
 * @brief Gives the set that is the same as @p properties its provenance, if it has none (a relation that was made before relations had one).
 *
 * Who made a relation does not make it another relation (see AddSet()); the first creator stays, so only a set without provenance is changed.
 *
 * @param relations  the relations of one type of a file
 * @param targetId   the `SEN:ID` of the target
 * @param properties the properties of the relation that is made again, with its provenance
 * @return true if a set was changed (the relations have to be stored)
 */
bool FillProvenance(BMessage* relations, const char* targetId, const BMessage& properties);

/**
 * @brief Updates the confidence (`SEN:REL:Confidence`) of the set that is the same as @p properties, when the relation is made again with a higher estimate.
 *
 * How sure a program is does not make a relation another one (see AddSet()). The stored value goes up to the new estimate and never down (sen::confidence::Merge()); a relation that has
 * no value (made or confirmed by a person, or stated by its source) is left as it is, and so is one that has the value 1.
 *
 * @param properties the properties of the relation that is made again; without a confidence nothing is changed
 * @return true if a set was changed (the relations have to be stored)
 */
bool MergeConfidence(BMessage* relations, const char* targetId, const BMessage& properties);

/**
 * @brief Find the set of one relation.
 *
 * @param relationId the relation id, or empty if the target has only one set
 * @param index      receives the position of the set
 * @return B_OK, B_NAME_NOT_FOUND if there is no such relation, B_BAD_VALUE if no relation id was given but there are
 *         several sets (the relation is ambiguous)
 */
status_t FindSet(const BMessage& relations, const char* targetId, const char* relationId, int32* index);

/** @brief Read the set at an index (with its relation id, if it has one). */
status_t GetSet(const BMessage& relations, const char* targetId, int32 index, BMessage* properties);

/**
 * @brief Replace the properties of the set at an index; it keeps its relation id.
 */
status_t ReplaceSet(BMessage* relations, const char* targetId, int32 index, const BMessage& properties);

/**
 * @brief Remove the set at an index. When it was the last of the target the target is removed from the relations; when
 * only one is left, it loses its relation id (it is unique again).
 */
status_t RemoveSet(BMessage* relations, const char* targetId, int32 index);

/** @brief Give the set at an index the relation id (used to keep the opposite direction in step). */
status_t SetRelationId(BMessage* relations, const char* targetId, int32 index, const char* relationId);

/*
 * Pending items (key::kPending): what a relation stands for before it is a file (a cited work before it is an entity). They are fields of the same message as the targets, with sets of
 * properties like any relation, but the field is named by the key of the item (key::kItemId of the plugin) and not by a `SEN:ID`, and each set has key::kPending. They have no target,
 * so nothing that resolves or iterates targets may take them for one: CountTargets() and TargetIds() leave them out, and the server reads them only on request.
 */

/** @return true if the field is a pending item (its sets have key::kPending). */
bool IsPending(const BMessage& relations, const char* field);

/** @return the number of pending items (keys). */
int32 CountPending(const BMessage& relations);

/** @return the targets, the names of the fields that are no pending items. */
std::vector<std::string> TargetIds(const BMessage& relations);

/** @brief Add a set of properties to the pending item of a key (the same properties are not added twice); the sets get key::kPending. */
status_t AddPending(BMessage* relations, const char* key, const BMessage& properties);

/** @brief Remove the pending item of a key. @return false if there was none (a target of that name is not touched). */
bool RemovePending(BMessage* relations, const char* key);

/** @brief Move the pending items and the marker of a lazy relation (key::kResolvedAt) out of the relations into @p pending (may be NULL: they are dropped); what is left are the targets. */
void TakePending(BMessage* relations, BMessage* pending);

}   // namespace relation
}   // namespace sen
