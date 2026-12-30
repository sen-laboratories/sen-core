/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2020-2026 SEN Labs e.U.
 */

#pragma once

#include <set>
#include <string>
#include <Application.h>
#include <File.h>
#include <Message.h>
#include <Mime.h>
#include <ObjectList.h>
#include <Query.h>
#include <StringList.h>

#include <string>
#include <vector>

#include <sen/Sensei.h>


namespace sen { class AttrSnapshot; }
class SenConfigHandler;

/** takes out of @p relations the direction that is offered from the side of the target only; see its definition in RelationHandler.cpp */
int32 DropHiddenDirection(const BMessage& relationConfig, BMessage* relations);

class RelationHandler : public BHandler {

public:
        /** @brief Give every installed relation type that has no preferred app the navigator that declares it, or else the one for all
         *  relations (the supertype), see AssignPreferredNavigator. Done when the server starts. */
        void        AssignMissingNavigators();
        RelationHandler();
        /** the settings of the server: the current context and whether it counts as sticky (SEN:associateCurrentContext) */
        void        SetConfig(SenConfigHandler* config) { fConfig = config; }

        status_t    AddRelation             (const BMessage* message, BMessage* reply);
        /**
         * Stores a relation as an export had it (see exchange/ExchangeApply.h): the set @p properties as it is, with the file @p source, and the target (by its id: the file need not be here) in
         * its list. Nothing is written to the target, the export has the opposite direction as a relation of its own. @return B_OK, also if the set was there already (@p created tells)
         */
        status_t    StoreImportedRelation   (const entry_ref& source, const char* targetId, const char* relationType, const BMessage& properties, bool* created);
        /** associate a file with a context (or another classification), unless it has an association with it already, however that was made */
        status_t    Associate               (const entry_ref& file, const entry_ref& classification, bool* made);
        /** the files that have an association with a classification, for a context: what is in it (found by query, as its relations are) */
        status_t    AssociatedWith          (const entry_ref& classification, std::vector<entry_ref>* files);
        status_t    GetCompatibleRelations  (const BMessage* message, BMessage* reply);
        status_t    GetCompatibleTargetTypes(const BString&  relationType, bool withConfigs, BMessage* reply);
        status_t    GetRelationsOfType      (const BMessage* message, BMessage* reply);
        status_t    GetAllRelations         (const BMessage* message, BMessage* reply);
        /** the same for several files (SEN:sourceRef, repeated), see RelationHandler.cpp: what the files have, as far as it fits all of them */
        status_t    GetAllRelationsOfSelection      (const BMessage* message, const std::vector<entry_ref>& sources, BMessage* reply);
        status_t    GetRelationsOfTypeOfSelection   (const BMessage* message, const std::vector<entry_ref>& sources, BMessage* reply);
        status_t    GetSelfRelations        (const BMessage* message, BMessage* reply);
        status_t    GetSelfRelationsOfType  (const BMessage* message, BMessage* reply);
        /** remove a relation (and its opposite direction), see RelationWrite.cpp */
        status_t    RemoveRelation          (const BMessage* message, BMessage* reply);
        /**
         * Removes the relations of a file that a program made (their provenance is its signature), with their opposite directions at the other files: what an enrichment made and is about to
         * make again. What other programs or people made stays, and so do relations that are read-only. @p tx keeps the old state, so that it can be put back (Restore()).
         * @param removed gets the number of relations removed added to it
         * @param onlyTypes the relation types to clear, NULL for all
         */
        status_t    RemoveRelationsMadeBy   (const entry_ref& source, const char* provenance, sen::AttrSnapshot* tx, int32* removed,
                                     const std::set<std::string>* onlyTypes = NULL);
        /** the request kRelationsRemoveMadeBy: the same for the program that sent it, for the relation types that it names (all if it names none) */
        status_t    RemoveMadeBy            (const BMessage* message, BMessage* reply);
        /** how many relations of a file a program made (as stored at the file: the ones that it made from the file and the opposite directions of those that it made to it) */
        int32       CountRelationsMadeBy    (const entry_ref& source, const char* provenance);
        /** change the properties of a relation, or move it to another target or type */
        status_t    UpdateRelation          (const BMessage* message, BMessage* reply);
        /** remove all relations of a file (of one type if given) */
        status_t    RemoveAllRelations      (const BMessage* message, BMessage* reply);
        /**
         * Take away every reference to a file that was deleted for good (the Trash is emptied): what other files have to it in SEN:TO and SEN:META, one-way or not. Request:
         * sen::attr::kId (the SEN:ID that the file had), sen::key::kSourceRef (the file that is deleted, optional). Nothing is done when another file has the ID (a copy that
         * is kept): the references are to it as well.
         */
        status_t    RemoveReferences        (const BMessage* message, BMessage* reply);
        /** put files (refs) into the sticky classifications, see RelationSticky.cpp */
        status_t    ApplySticky             (const BMessage* message, BMessage* reply);
        /** the classifications that are sticky now (of the contexts only the current one), and their SEN:IDs */
        /** @param contexts  names that count instead of the current context (NULL or empty: the current one) @param locked  also what the user locked (projects, labels, contexts) */
        status_t    StickyClassifications   (std::vector<entry_ref>* result, const std::vector<std::string>* contexts = NULL, bool locked = true);
        status_t    StickyClassificationIds (std::vector<std::string>* ids);

        /** @return a new TSID, see sen::id::New() */
        BString     GenerateId();
        status_t    GetOrCreateId           (const entry_ref* ref, char* id, bool createIfMissing = false);
        /**
         * @brief The file that has a `SEN:ID`. A file in the Trash is as good as gone (it comes back when it is restored, with its relations): it is not found,
         * unless @p includeTrash says that it counts, too (a file that is not in the Trash is taken first).
         */
        status_t    QueryForUniqueSenId     (const char* sourceId, entry_ref* ref, bool includeTrash = false);
        /** @brief All files that carry a `SEN:ID`, on all volumes (also those in the Trash): more than one means copies. */
        status_t    QueryAllForSenId        (const char* senId, std::vector<entry_ref>* refs);
        status_t    QueryForTargetsById     (const char* sourceId, BMessage* idToRef);

        /** @return the MIME type of a file, guessed if it has none; empty if there is none */
        BString     GetMimeTypeForRef       (const entry_ref* ref);
        /**
         * @return the types that a file is looked up by: its technical type (the MIME type, `application/pdf`), then its semantic type (`META:TYPE`, `entity/...`, `document/...`) if it has
         * one that is another. The types of a relation (SEN:sourceTypes...) and of a plugin (its file types) are matched against both: whatever they name is meant.
         */
        std::vector<BString> GetTypesForRef (const entry_ref* ref);
        /** leaves out the targets that are only another form of another target (SEN:foldedBy): a file of a work that is listed itself */
        void        FoldTargets(const BMessage& relationConfig, BMessage* relations, BMessage* resolved);
        /** @param relationConfig the configuration of the relation type that is asked for: its label is the kind of every item that the plugin finds (contains) */
        status_t    ResolveSelfRelationsWithPlugin(const char* pluginSig, const entry_ref* sourceRef,
                                                   const BMessage* pluginConfig,
                                                   BMessage* reply,
                                                   const BMessage* relationConfig = NULL);
        /**
         * @brief The files that a dynamic relation (not a self relation: the spatial ones) relates a file to, asked of the navigator plugin that handles the type.
         *
         * The relations of that type are not stored anywhere: the plugin works them out when they are asked for (sensei::cmd::kResolve, see Sensei.h) and the answer is
         * made like that of a stored relation: a set of properties for each target in @p relations, the refs of the targets in @p idToRefMap. A target gets a `SEN:ID` if it has none.
         * @return B_OK (also if nothing is found), B_NAME_NOT_FOUND if no navigator handles the type, or the error of the plugin
         */
        status_t    ResolveDynamicRelationsWithPlugin(const entry_ref* sourceRef, const char* relationType, BMessage* relations, BMessage* idToRefMap);
        /** @return true if the preferred application of the relation type is a plugin that names the type in its file types (only such a navigator is asked to work relations out) */
        bool        FindNamedNavigator(const char* relationType, BString* pluginSig);
        /**
         * @brief Asks the navigator of a relation type for the relations of a file (sensei::cmd::kResolve): @p pluginReply gets its answer (sensei::key::kTargets).
         * @return B_OK (also if the plugin found nothing: then there are no targets), B_NAME_NOT_FOUND if no navigator names the type, or the error of the plugin
         */
        status_t    AskNavigator(const entry_ref* sourceRef, const char* relationType, BMessage* pluginReply, BString* pluginSig);
        /**
         * @brief Asks the plugin of a relation with `SEN:materialiseAs` to make the entities of @p items (sensei::key::kItems, sensei::cmd::kMaterialise); @p destination is the folder to make them in, NULL for the Library.
         * @return B_OK, B_NAME_NOT_FOUND if the relation type has no plugin, B_BAD_VALUE without items, or the error of the plugin
         */
        status_t    AskPluginToMaterialise(const entry_ref& sourceRef, const char* relationType, const BMessage& config, const BMessage& items,
                                           const entry_ref* destination, BMessage* pluginReply, BString* pluginSig);

        // lazy relations (`SEN:lazy`, LazyRelations.cpp): worked out once by the plugin of the type and stored; items that are no files yet are kept as pending items
        /**
         * @brief Stores the items that a plugin found for a file (sen::cmd::kRelationsStoreItems, or the answer of the navigator): an item with key::kTargetRef becomes a relation to that
         * file (with the inverse), one without is kept as a pending item; the items of a key replace the pending items of that key. With @p markResolved the attribute says that the relation
         * was worked out (key::kResolvedAt), also when there are no items.
         */
        status_t    StoreItems(const entry_ref& sourceRef, const char* relationType, const BMessage& relationConfig, const BMessage& items, const char* provenance,
                               bool markResolved, int32* stored, bool keepExisting = false);
        /** the signature of the program that sent a request (its command if it is no application), empty for one of the server itself: the creator of a relation */
        static BString SenderOf(const BMessage* message);
        /** sen::cmd::kRelationsStoreItems */
        status_t    StoreItemsRequest(const BMessage* message, BMessage* reply);
        /** @return true if the lazy relation of the file was worked out already (the attribute has key::kResolvedAt) */
        bool        IsResolvedLazily(const entry_ref& sourceRef, const char* relationType);
        /** asks the navigator of the type for the relations of a file and stores them (StoreItems); not when no navigator names the type, or it fails (then it is asked again next time) */
        status_t    ResolveLazily(const entry_ref& sourceRef, const char* relationType, const BMessage& relationConfig);
        /**
         * @brief Makes the entities of the pending items (of @p keys, or all with NULL) by the plugin of the type, and turns each item into a relation to its entity (with the inverse); the
         * items whose entity was made are taken out of the pending ones. @p reply (optional) gets a sensei::key::kTargets message for each entity, with key::kTargetRef, key::kTargetId and key::kItemId.
         */
        status_t    MaterialisePending(const entry_ref& sourceRef, const char* relationType, const BMessage& relationConfig, const BStringList* keys, BMessage* reply);
        /** the pending items that ReadRelationsOfType() gave, for a reply (key::kPendingItems): one message for each key, the first of its sets with key::kItemId */
        static void PendingForReply(const BMessage& pending, BMessage* reply);
        /**
         * @brief The Library folders of the entity types that a relation is between or stands for (the source types, the target types, `SEN:materialiseAs`): a field for each type that
         * holds the folder as a ref. A plugin that makes entities is given them (sensei::key::kLibraries): it cannot ask the server, which waits for its answer.
         */
        void        GetLibrariesFor(const char* relationType, BMessage* libraries, const BMessage* config = NULL);
        /**
         * @brief Makes the entities that the items of a relation with `SEN:materialiseAs` stand for (sen::cmd::kRelationsMaterialise), by the plugin of the relation (sensei::cmd::kMaterialise).
         * The reply has a sensei::key::kTargets message for each item that has an entity (its ref and `SEN:ID`, the item).
         * @return B_NOT_SUPPORTED if the relation has no `SEN:materialiseAs`
         */
        status_t    MaterialiseItems(const BMessage* message, BMessage* reply);
        /** takes away the stored relations from @p source to entities of the same item (all the properties in @p item are those of the set) that are gone (not found, or in the Trash), except the one to @p keepTargetId */
        void        RemoveStaleSets(const entry_ref& source, const char* relationType, const char* keepTargetId, const BMessage& item);

/**
 * The requests that need a plugin are handed to the channel of that plugin (src/plugins/PluginChannels.h) and answered from its thread; the others are handled at once.
 */
virtual
        void MessageReceived(BMessage* message);
        ~RelationHandler();

protected:
        /** handles a request and sends the reply (in the thread that calls it) */
        void        HandleRequest(BMessage* message);
        /** the signature of the plugin that a request needs, or the name of the channel for the plugins of a kind if it is not known yet; empty if the request needs no plugin */
        BString     PluginSignatureFor(const BMessage* message);
        status_t    GetPluginsForTypeAndFeature(const char* mimeType, const char* feature, BMessage* outputTypesToPlugins);
        status_t    GetPluginConfig(const char* pluginSig, entry_ref* pluginRef,
                                            const char* mimeType, BMessage* pluginConfig);
        /**
         * collect relation configs from input types and store in provides message keyed by type.
         *
         * @param  types            relation mime types to query
         * @param  relationConfigs  result message that will hold all configs found.
         * @return B_OK or the error of the last failed API call.
         */
        status_t    GetRelationConfigs(const BStringList* types, BMessage* relationConfigs);
        /**
         * single param version.
         * @see #GetRelationConfigs
         */
        status_t    GetRelationConfig(const char* mimeType, BMessage* relationConfig);
        /**
         * finds an installed navigator plugin (SEN:plugin:navigate == 1) whose
         * declared file_types include relationType, and assigns it as that
         * relation type's preferred app - needed for self relations to be
         * openable at all, see TTracker::HandleSenMessage's self-relation branch.
         */
        status_t    AssignPreferredNavigator(BMimeType* relationType);
        status_t    GetAttrMessage(const BNode* node, const char* name, BMessage* attrMessage);
        status_t    AddTypesToPluginsConfig(BMessage *pluginConfig);
        status_t    TransformPluginResult(const BMessage *pluginReply,
                                          const BMessage* typeMapping,    // TODO: not yet handled here
                                          const BMessage* attrMapping,
                                          BMessage *pluginResult);

private:
        // ---- private things (RelationPrivacy.cpp): left out of the answers while the current context is not private
        bool        ShowsPrivate(const BMessage* request);
        void        DropPrivate(BMessage* relations, BMessage* refs);
        bool        HasPublicTarget(const BMessage& relations);
        bool        HasOnlyPrivateTargets(const entry_ref& source, const char* relationType, const BMessage& relationConfig);
        SenConfigHandler*   fConfig = NULL;
        /**
         * The relations of one type of a file (target ID -> sets), with the targets resolved if @p idToRefMap / @p targetIds are given. The pending items of a lazy relation (key::kPending: they
         * have no target) are not resolved and not in @p relations: they are moved to @p pending (with the marker key::kResolvedAt) if it is given, else dropped. With @p keepPending they stay
         * in @p relations: for what reads a relation to write it again (the attribute is one message, everything that is read to be stored has to keep them).
         */
        status_t    ReadRelationsOfType(const entry_ref* ref, const char* relationType, BMessage* relations,
                                                BMessage* idToRefMap = NULL, BStringList* targetIds = NULL, BMessage* pending = NULL, bool keepPending = false);
        status_t    ReadRelationNames(const entry_ref* ref, BStringList* relations);
        status_t    ResolveRelationTargets(BStringList* ids, BMessage *idsToRefs);
        /** the name to show for a target: its title, the short description of a MIME type, else its file name */
        static BString DisplayNameOf(const entry_ref& ref);
        status_t    ResolveRelationPropertyTargetIds(const BMessage* relationProperties, BStringList* ids);

        // write/delete (RelationWrite.cpp); every operation is all-or-nothing, see sen::AttrSnapshot
        status_t    ReadRelationMessage(const entry_ref& ref, const char* relationType, BMessage* relations);
        status_t    StoreRelationMessage(const entry_ref& ref, const char* relationType, const BMessage& relations,
                                         sen::AttrSnapshot* tx);
        status_t    ChangeTargetList(const entry_ref& ref, const char* relationType, const char* targetId, bool add,
                                     sen::AttrSnapshot* tx);
        status_t    AddRelationTx(const entry_ref& source, const entry_ref& target, const char* relationType,
                                  const BMessage& properties, const BMessage& relationConfig, sen::AttrSnapshot* tx,
                                  BString* relationId, bool* created, const BMessage* inverseProperties = NULL);
        status_t    RemoveRelationTx(const entry_ref& source, const char* relationType, const char* targetId,
                                     const char* relationId, bool allSets, sen::AttrSnapshot* tx, BString* removedRelationId,
                                     bool allowReadOnly = false);
        void        TurnToClassifiedFile(const char* relationType, entry_ref* source, BString* targetId);
        status_t    GetTargetIdParameter(const BMessage* message, BString* targetId);
        bool        ShouldWriteInverse(const BMessage& relationConfig, const BString& sourceType, const BString& targetType);
        BMessage    InverseProperties(const BMessage& relationConfig, const BMessage& properties);
        /** the relations of unidirectional types that point to a file, found by query for its ID in SEN:META / SEN:TO */
        status_t    ResolveReverseRelations(const entry_ref* ref, const char* relationType, const BMessage& relationConfig,
                                            BMessage* relations, BMessage* idToRefMap);
        /**
         * Removes the relations that other files have TO this file and that are stored only with them: the unidirectional types (an Affiliation of a person with an institution, an association with a
         * context), which the target knows nothing of. The files that list it are found by query for its ID in SEN:TO and SEN:META. Bidirectional relations are gone with the ones of the file itself.
         * @param onlyType a relation type, or NULL for all
         * @param removed gets the number of relations removed added to it
         */
        status_t    RemoveIncomingRelations(const entry_ref& target, const char* onlyType, bool allowReadOnly,
                                            sen::AttrSnapshot* tx, int32* removed);
        /** the same for a file that is known by its ID only (it may be gone); @p target, if not NULL, is the file itself, which is left alone */
        status_t    RemoveIncomingRelationsOfId(const char* targetId, const entry_ref* target, const char* onlyType, bool allowReadOnly,
                                            sen::AttrSnapshot* tx, int32* removed, bool resolveAgain = false);
        /** a lazy relation is worked out again the next time it is asked for */
        void        ForgetResolved(const entry_ref& source, const char* relationType, sen::AttrSnapshot* tx);
        /** whether a file of the ID of this one lists it as a target of a relation of the type (what ResolveReverseRelations() would find) */
        bool        HasReverseRelations(const entry_ref* ref, const char* relationType);

        // helper methods
        status_t    GetSubtype(const BString* type, BString* subtype);
        status_t    GetTypeForRef(entry_ref* ref, BString* mimeType);
        status_t    GetInodeForRef(const entry_ref* srcRef, BString* inode);
        status_t    GetMessageParameter(const BMessage* message, const char* param,
                                        BString* buffer = NULL, entry_ref* ref = NULL,
                                        bool mandatory = true);
        void        GetAttributeNameForRelation(const char* relationType, BString* attrName);

};
