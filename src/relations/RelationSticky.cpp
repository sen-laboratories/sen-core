/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * @file RelationSticky.cpp
 * @brief Sticky classifications: what is made new is put into them automatically.
 *
 * A classification (label, topic, project...) or context that has the attribute SEN:sticky (the user locks it with Shift+click in the menu of SEN)
 * is applied to every file that the file manager has made
 * (a new file, a new related file) and to every relation that is made: the file gets a relation of the association type to it, the relation lists the
 * classification in its properties (key::kClassifications), so that they can be filtered by it later. (The default context does not stick: it is every
 * file. The menu of SEN makes only one context sticky.)
 *
 * The current context counts as sticky even if it was not locked (the setting `SEN:associateCurrentContext`, on by default): checking a context in the menu is taken to mean that
 * what is made from then on belongs to it.
 */

#include <algorithm>

#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <Node.h>
#include <Path.h>

#include <spdlog/spdlog.h>

#include <sen/Sen.h>
#include <sen/SenOntoCore.h>

#include "../config/SenConfigHandler.h"
#include "AttrSnapshot.h"
#include "QueryUtil.h"
#include "RelationHandler.h"
#include "../server/Reply.h"

namespace {

/** whether a file is in the Trash (a classification that was deleted is not applied any more) */
bool
InTrash(const entry_ref& ref)
{
    BPath trash, path(&ref);
    if (find_directory(B_TRASH_DIRECTORY, &trash, false, NULL) != B_OK)
        return false;
    BString where(path.Path());
    return where.StartsWith(trash.Path());
}

}   // namespace

status_t RelationHandler::StickyClassifications(std::vector<entry_ref>* result, const std::vector<std::string>* contexts, bool locked)
{
    std::vector<entry_ref> candidates;
    BString predicate("BEOS:TYPE==\"");
    predicate << sen::mime::kClassificationPrefix << "*\"";
    status_t status = sen::QueryAllVolumes(predicate.String(), &candidates);
    if (status != B_OK)
        return status;

    // the current context, which counts as sticky if the setting says so
    std::vector<std::string> current;
    if (fConfig != NULL) {
        BMessage settings;
        if (fConfig->GetConfig(&settings) == B_OK && settings.GetBool(sen::key::kAssociateContext, true)) {
            if (contexts != NULL && !contexts->empty())
                current = *contexts;
            else
                current.push_back(settings.GetString(sen::key::kCurrentContext, sen::config::kContextDefault));
        }
    }

    for (const entry_ref& candidate : candidates) {
        BNode node(&candidate);
        if (node.InitCheck() != B_OK || InTrash(candidate))
            continue;

        // (the default context is every file: it does not stick)
        entry_ref copy(candidate);
        const bool isContext = GetMimeTypeForRef(&copy) == sen::mime::kContext;
        if (isContext && strcmp(candidate.name, sen::config::kContextDefault) == 0)
            continue;
        bool sticky = false;
        if (locked && node.ReadAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &sticky, sizeof(sticky)) == sizeof(sticky) && sticky)
            result->push_back(candidate);
        else if (isContext && std::find(current.begin(), current.end(), candidate.name) != current.end())
            result->push_back(candidate);
    }
    return B_OK;
}

status_t RelationHandler::StickyClassificationIds(std::vector<std::string>* ids)
{
    std::vector<entry_ref> sticky;
    status_t status = StickyClassifications(&sticky);
    if (status != B_OK)
        return status;
    for (const entry_ref& entity : sticky) {
        char id[sen::id::kLength];
        if (GetOrCreateId(&entity, id, true) == B_OK)
            ids->push_back(id);
    }
    return B_OK;
}

status_t RelationHandler::Associate(const entry_ref& file, const entry_ref& classification, bool* made)
{
    *made = false;

    char id[sen::id::kLength];
    status_t status = GetOrCreateId(&classification, id, true);
    BMessage relations;
    if (status == B_OK)
        status = ReadRelationMessage(file, sen::mime::kAssociationRelation, &relations);
    if (status != B_OK || relations.HasMessage(id))
        return status;

    BMessage config;
    status = GetRelationConfig(sen::mime::kAssociationRelation, &config);
    if (status != B_OK)
        return status;

    sen::AttrSnapshot tx;
    BString relationId;
    BMessage properties;
    properties.AddString(sen::onto::core::attr::kRelProvenance, sen::kServerSignature);     // (the server makes it, for what it brought into the context)
    status = AddRelationTx(file, classification, sen::mime::kAssociationRelation, properties, config, &tx, &relationId, made, NULL);
    if (status != B_OK)
        tx.Restore();
    return status;
}


status_t RelationHandler::AssociatedWith(const entry_ref& classification, std::vector<entry_ref>* files)
{
    BMessage config, relations, idToRef;
    status_t status = GetRelationConfig(sen::mime::kAssociationRelation, &config);
    if (status == B_OK)
        status = ResolveReverseRelations(&classification, sen::mime::kAssociationRelation, config, &relations, &idToRef);
    if (status != B_OK)
        return status;

    char* id;
    type_code type;
    for (int32 index = 0; idToRef.GetInfo(B_REF_TYPE, index, &id, &type) == B_OK; index++) {
        entry_ref file;
        if (idToRef.FindRef(id, &file) == B_OK)
            files->push_back(file);
    }
    return B_OK;
}


status_t RelationHandler::ApplySticky(const BMessage* message, BMessage* reply)
{
    std::vector<std::string> contexts;
    const char* context;
    for (int32 index = 0; message->FindString(sen::key::kContext, index, &context) == B_OK; index++)
        contexts.push_back(context);
    const bool contextsOnly = message->GetBool(sen::key::kContextsOnly, false);

    std::vector<entry_ref> sticky;
    status_t status = StickyClassifications(&sticky, &contexts, !contextsOnly);
    if (status != B_OK)
        return status;

    int32 applied = 0;
    if (!sticky.empty()) {
        BMessage config;
        status = GetRelationConfig(sen::mime::kAssociationRelation, &config);
        if (status != B_OK)
            return status;

        sen::AttrSnapshot tx;
        entry_ref file;
        for (int32 index = 0; message->FindRef(sen::key::kSourceRef, index, &file) == B_OK && status == B_OK; index++) {
            for (const entry_ref& entity : sticky) {
                if (file == entity)
                    continue;
                // (a file that was there before may have the association already, with other properties)
                if (contextsOnly) {
                    bool made = false;
                    status = Associate(file, entity, &made);
                    if (status != B_OK)
                        break;
                    if (made)
                        applied++;
                    continue;
                }
                BString relationId;
                bool created = false;
                BMessage properties;
                properties.AddString(sen::onto::core::attr::kRelProvenance, sen::kServerSignature);		// (the server makes it, for what was made new)
                status = AddRelationTx(file, entity, sen::mime::kAssociationRelation, properties, config, &tx, &relationId, &created, NULL);
                if (status != B_OK)
                    break;
                if (created)
                    applied++;
            }
        }
        if (status != B_OK) {
            tx.Restore();
            sen::reply::SetDetail(reply, (BString("could not apply the sticky classifications: ") << strerror(status)).String());
            return status;
        }
    }

    reply->what = sen::cmd::kReplyRelations;
    reply->AddInt32(sen::key::kCount, applied);
    sen::reply::SetDetail(reply, (BString("applied ") << applied << " sticky classification(s)").String());
    return B_OK;
}
