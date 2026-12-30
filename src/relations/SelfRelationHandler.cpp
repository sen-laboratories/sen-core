/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2024-2026 SEN Labs e.U.
 */

#include "../server/Dump.h"
#include <cassert>
#include <cctype>
#include <strings.h>
#include <string>
#include <vector>

#include <AppFileInfo.h>
#include <fs_attr.h>
#include <Looper.h>
#include <File.h>
#include <Messenger.h>
#include <MimeType.h>
#include <Node.h>
#include <NodeInfo.h>
#include <Path.h>
#include <Roster.h>
#include <String.h>
#include <StringList.h>
#include <VolumeRoster.h>
#include <Volume.h>

#include "RelationHandler.h"
#include "LookupConsent.h"
#include "AttrSnapshot.h"
#include "RelationSets.h"
#include "QueryUtil.h"
#include "../server/Reply.h"
#include "../config/Library.h"
#include "../config/SenConfigHandler.h"
#include <sen/Sen.h>
#include <sen/Sensei.h>
#include <sen/SenOntoCore.h>
#include <spdlog/spdlog.h>

status_t RelationHandler::GetSelfRelations(const BMessage* message, BMessage* reply) {
	entry_ref sourceRef;
	status_t  status;

    if ((status = GetMessageParameter(message, sen::key::kSourceRef, nullptr, &sourceRef))  != B_OK) {
		return status;
	}

    // the extractors that handle the technical type of the file (application/pdf) or its semantic type (document/...): the first type that has one
    BMessage pluginConfig;
    BString sourceTypeString = GetMimeTypeForRef(&sourceRef);
    status = B_OK;
    for (const BString& type : GetTypesForRef(&sourceRef)) {
        spdlog::debug("query for extractors to handle file type {}", type.String());
        BMessage found;
        status = GetPluginsForTypeAndFeature(type.String(), sensei::feature::kExtract, &found);
        if (status == B_OK && found.HasMessage(sensei::key::kTypesPlugins)) {
            pluginConfig = found;
            sourceTypeString = type;
            break;
        }
    }
    const char* sourceType = sourceTypeString.String();
    if (status != B_OK) {
        return status;
    }

    spdlog::debug("got types/plugins config for source type {}:", sourceType);
    sen::DumpMessage(pluginConfig);

    reply->what = sensei::cmd::kResult;
    reply->AddMessage(sensei::key::kPluginConfig, new BMessage(pluginConfig));

    // transparently add type mappings as relations for consistent uniform handling from outside (e.g. Tracker)
    BStringList relationTypes;

    BMessage typeMappings;
    status = pluginConfig.FindMessage(sensei::key::kTypeMapping, &typeMappings);
    if (status != B_OK) {
        spdlog::error("could not find expected type mappings, aborting: {}", strerror(status));
        if (status != B_NAME_NOT_FOUND)
            return status;
        else
            return B_OK;    // empty
    }

    // add all types (values) as relations
    for (int t = 0; t < typeMappings.CountNames(B_STRING_TYPE); t++) {
        char *alias;
        BString relationTypeName;

        status = typeMappings.GetInfo(B_STRING_TYPE, t, &alias, NULL);
        if (status == B_OK)
            status = typeMappings.FindString(alias, t, &relationTypeName);
        if (status != B_OK) {
            spdlog::error("failed to get type mapping #{}: {}", t, strerror(status));
            continue;
        }
        relationTypes.Add(relationTypeName);
    }

    BString defaultType = pluginConfig.GetString(sensei::key::kDefaultType, "");
    if (! defaultType.IsEmpty())
        relationTypes.Add(defaultType);

    // a relation that names the types of the files that it is for (SEN:sourceTypes) is not offered for a file that has been identified as something else: the single event of a calendar
    // file has no events to open (the calendar of several events is the one that has). A file that was not identified (no semantic type) keeps all that its extractor offers.
    {
        BString semantic;
        BNode node(&sourceRef);
        if (node.InitCheck() == B_OK && node.ReadAttrString(sensei::key::kSemanticType, &semantic) == B_OK && !semantic.IsEmpty()) {
            BStringList kept;
            for (int32 i = 0; i < relationTypes.CountStrings(); i++) {
                const BString& relationType = relationTypes.StringAt(i);
                BMessage config;
                bool offered = true;
                if (GetRelationConfig(relationType.String(), &config) == B_OK && config.HasString(sen::conf::kSourceTypes)) {
                    offered = false;
                    const char* pattern;
                    for (int32 index = 0; config.FindString(sen::conf::kSourceTypes, index, &pattern) == B_OK; index++) {
                        offered = offered || semantic.IStartsWith(pattern) || sourceTypeString.IStartsWith(pattern);
                    }
                }
                if (offered)
                    kept.Add(relationType);
            }
            relationTypes = kept;
        }
    }

    reply->AddStrings(sen::key::kRelations, relationTypes);

    // get relation configs (always needed for self relations)
    BMessage relationConfigs;
    status = GetRelationConfigs(&relationTypes, &relationConfigs);
    if (status == B_OK) {
        reply->AddMessage(sen::key::kRelationConfigMap, &relationConfigs);
    }

    return status;
}

status_t RelationHandler::GetSelfRelationsOfType (const BMessage* message, BMessage* reply) {
    entry_ref sourceRef;
	status_t  status;

    if ((status = GetMessageParameter(message, sen::key::kSourceRef, nullptr, &sourceRef))  != B_OK) {
		return status;
	}

    BString sourceMimeTypeString = GetMimeTypeForRef(&sourceRef);
    if (sourceMimeTypeString.IsEmpty()) {
        return B_ERROR;
    }
    const char* sourceMimeType = sourceMimeTypeString.String();

    BString relationTypeParam;
    // relation type for self relations is one of the possible output types of compatible extractors.
	if (GetMessageParameter(message, sen::key::kRelationType, &relationTypeParam, NULL, true)  != B_OK) {
		return B_BAD_VALUE;
	}
    const char* relationType = relationTypeParam.String();

    // retrieve relation config from MIME DB in the filesystem
    BMessage relationConfig;

    status = GetRelationConfig(relationType, &relationConfig);
    if (status != B_OK) {
        spdlog::warn("failed to get relation config for type {}: {}", relationType, strerror(status));
        return status;
    }

    // add to reply
    BMessage configMap;
    configMap.AddMessage(relationType, &relationConfig);
    reply->AddMessage(sen::key::kRelationConfigMap, &configMap);

    status_t result;
    bool clientHasConfig = false;

    // sender MAY send an existing plugin config for this type from a previous call to save re-query
    BMessage pluginConfig;

    result = message->FindMessage(sensei::key::kPluginConfig, &pluginConfig);
    if (result != B_OK) {
        if (result == B_NAME_NOT_FOUND) {
            spdlog::debug("fresh query for suitable plugins for relation type {}...", relationType);

            result = GetPluginsForTypeAndFeature(sourceMimeType, sensei::feature::kExtract, &pluginConfig);
            if (result != B_OK) {
                return result;  // already handled, just pass on
            }
            spdlog::debug("got fresh plugin config:");
         } else {
            spdlog::error("couldn't look up plugins from message: {}", strerror(result));
            return result;
         }
    } else {
        spdlog::debug("got existing plugin config for relation type {}:", relationType);
        clientHasConfig = true;
    }

    spdlog::debug("* got plugin config:");
    sen::DumpMessage(pluginConfig);
    // TODO: merge optional relation config provided in plugin config into MIME relation config

    // client may send the desired plugin signature already, saving us the hassle
    BString pluginTypeParam;

	if (GetMessageParameter(message, sensei::key::kPlugin, &pluginTypeParam, NULL, true)  == B_OK) {
        const char* pluginSig = pluginTypeParam.String();
        spdlog::debug("got plugin signature {}, jumping to launch plugin.", pluginSig);
		return ResolveSelfRelationsWithPlugin(pluginSig, &sourceRef, &pluginConfig, reply, &relationConfig);
	}

    // get type->plugin map
    BMessage typeToPlugins;

    result = pluginConfig.FindMessage(sensei::key::kTypesPlugins, &typeToPlugins);
    if (result != B_OK) {
        spdlog::error("failed to look up type->plugin map for relation type {}: {}", relationType, strerror(result));
        return result;
    }

    // the plugin that handles this type of file (the map is keyed by the MIME type of the source, see GetPluginConfig)
    // todo: check for 1:N mappings, shouldn't happen, we assume 1:1
    BString pluginType;
    result = typeToPlugins.FindString(sourceMimeType, &pluginType);
    if (result != B_OK) {
        spdlog::error("failed to look up the plugin for file type {} (relation type {}): {}", sourceMimeType, relationType,
            strerror(result));
        return result;
    }

    const char* pluginSig = pluginType.String();

    result = ResolveSelfRelationsWithPlugin(pluginSig, &sourceRef, &pluginConfig, reply, &relationConfig);
    if (result != B_OK) {
        spdlog::error("failed to resolve relations of type {} with plugin {}: {}", relationType, pluginSig, strerror(result));
        return result;
    }

    // send back current plugin config if client did not have it
    if (!clientHasConfig) {
        reply->Append(pluginConfig);
    }

    return result;
}

namespace {

/** what the signature of every SEN plugin starts with */
const char* const kPluginSignaturePrefix = "application/x-vnd.sen-plugin.";
/** the entry of a list that names a work (Dublin Core): what tells the works of one list apart */
const char* const kCitationProperty = "dcterms:bibliographicCitation";

/** the longest that the server waits for a navigator plugin to resolve a relation (it may ask a web service, twice): then the relation is shown as not found, and the server is free again */
const bigtime_t kResolveLimit = 90 * 1000000LL;

// Receives a plugin's reply in a port owned by sen_server. A synchronous
// BMessenger::SendMessage() with reply hands ownership of the reply port to the
// target's team, so a plugin that quits right after replying (as they all do)
// takes the port, and the not yet read reply, down with it - sen_server then
// fails with B_BAD_PORT_ID. This is easy to hit on a single CPU where the reader
// is often not scheduled before the plugin has exited.
class PluginReplyCollector : public BLooper {
public:
    PluginReplyCollector()
        :
        BLooper("sen plugin reply"),
        fSem(create_sem(0, "sen plugin reply"))
    {
    }

    virtual ~PluginReplyCollector()
    {
        delete_sem(fSem);
    }

    virtual void MessageReceived(BMessage* message)
    {
        fReply = *message;
        release_sem(fSem);
    }

    /** @p limit is the longest time to wait in microseconds, 0 for as long as the plugin runs */
    status_t WaitForReply(BMessage* reply, team_id pluginTeam, bigtime_t limit = 0)
    {
        const bigtime_t start = system_time();
        for (;;) {
            status_t status = acquire_sem_etc(fSem, 1, B_RELATIVE_TIMEOUT, 250000);
            if (status == B_TIMED_OUT && limit > 0 && system_time() - start > limit)
                return B_TIMED_OUT;
            if (status == B_TIMED_OUT) {
                team_info info;
                if (get_team_info(pluginTeam, &info) == B_OK)
                    continue;

                // plugin is gone: give a reply that is still in flight some time to arrive
                status = acquire_sem_etc(fSem, 1, B_RELATIVE_TIMEOUT, 1000000);
                if (status == B_TIMED_OUT)
                    return B_BAD_TEAM_ID;
            }
            if (status == B_OK)
                *reply = fReply;

            return status;
        }
    }

private:
    sem_id   fSem;
    BMessage fReply;
};

}   // namespace

//TODO: move to separate class and support dynamic relations via plugins for all relation types!
/**
 * What the server adds to every item that an extractor found (the parts of a file): who made the relation, the plugin, and the kind of the relation, which is the label of its type
 * (the relation Contains says "contains": the file contains the item). What the plugin said itself is kept.
 */
static void
FillExtractedItems(BMessage* items, const char* pluginSig, const char* kind)
{
    BMessage item;
    for (int32 index = 0; items->FindMessage(sen::key::kRelations, index, &item) == B_OK; index++) {
        if (!item.HasString(sen::onto::core::attr::kRelProvenance))
            item.AddString(sen::onto::core::attr::kRelProvenance, pluginSig);
        if (kind[0] != '\0' && !item.HasString(sen::attr::kRelationKind))
            item.AddString(sen::attr::kRelationKind, kind);
        FillExtractedItems(&item, pluginSig, kind);
        items->ReplaceMessage(sen::key::kRelations, index, &item);
    }
}


status_t RelationHandler::ResolveSelfRelationsWithPlugin(
    const char* pluginSig,
    const entry_ref* sourceRef,
    const BMessage* pluginConfig,
    BMessage* reply,
    const BMessage* relationConfig)
{
    spdlog::debug("got plugin app signature: {}", pluginSig);

    bool allowed = false;
    if (!sen::consent::Scope::MayAsk(pluginSig, *sourceRef, &allowed))
        return B_NOT_ALLOWED;

    // execute plugin and return result
    // plugins are B_MULTIPLE_LAUNCH and quit right after replying, so talk to exactly
    // the instance we launch here: resolving the messenger by signature alone may pick
    // a previous instance that is already shutting down (B_BAD_PORT_ID).
    team_id pluginTeam = -1;
    status_t result = be_roster->Launch(pluginSig, (BMessage*)NULL, &pluginTeam);
    if (result != B_OK) {
        spdlog::error("failed to launch plugin {}: {}", pluginSig, strerror(result));
        return result;
    }

    // build refs received for plugin as input param
    BEntry sourceEntry(sourceRef);
    result = sourceEntry.InitCheck();

    if (result != B_OK) {
        spdlog::error("failed to get ref for path {}: {}", sourceRef->name, strerror(result));
        return result;
    }

    BMessage refsMsg(B_REFS_RECEIVED);
    refsMsg.AddRef("refs", sourceRef);
    refsMsg.AddBool(sen::conf::kSelf, true);
    if (allowed)
        refsMsg.AddBool(sen::key::kLookupAllowed, true);

    spdlog::debug("Sending refs to plugin {}:", pluginSig);
    sen::DumpMessage(refsMsg);

    BMessenger pluginMessenger(pluginSig, pluginTeam);
    BMessage   pluginReply;

    PluginReplyCollector* collector = new PluginReplyCollector();
    collector->Run();

    result = pluginMessenger.SendMessage(&refsMsg, BMessenger(collector));
    if (result == B_OK)
        result = collector->WaitForReply(&pluginReply, pluginTeam);

    if (collector->Lock())
        collector->Quit();

    // check result from communication
    if (result != B_OK) {
        spdlog::error("failed to communicate with plugin {}: {}", pluginSig, strerror(result));
        sen::DumpMessage(pluginReply);
        return result;
    }

    // check actual plugin result
    result = pluginReply.GetInt32("result", B_OK);
    if (result != B_OK) {
        spdlog::error("error in plugin execution: {}", strerror(result));
        sen::DumpMessage(pluginReply);
        return result;
    }

    spdlog::debug("reply of plugin {}:", pluginSig);
    sen::DumpMessage(pluginReply);

    // remove plugin result code
    pluginReply.RemoveName(sensei::key::kResult);

    // convert to common relation properties mapped to MIME type attribute names, using the type_mapping
    // provided by SENSEI (both technically optional but usually needed and encouraged)
    BMessage typeMapping;
    pluginConfig->FindMessage(sensei::key::kTypeMapping, &typeMapping);

    // same for attributes (e.g. page -> SEN:REL:page)
    BMessage attrMapping;
    pluginConfig->FindMessage(sensei::key::kAttrMapping, &attrMapping);

    // replace the placeholder "self" ID with the sourceRef's inode, we simply add it as mapping here
    BString srcId;
    GetInodeForRef(sourceRef, &srcId);

    // plugins may use an abstract item shortcut
    attrMapping.AddString(sensei::key::kItem, sen::key::kRelations);
    attrMapping.AddString(sensei::key::kTo,   sen::attr::kTo);

    // add unique node ID to all nested nodes for easier tracking (e.g. Tracker selected node->relation folder)
    BMessage pluginReplyTransformed;
    // pass in root node if possible (convention)
    BMessage rootNode;

    result = pluginReply.FindMessage(sensei::key::kItem, &rootNode);
    if (result != B_OK) {
        result = pluginReply.FindMessage(sen::key::kRelations, &rootNode);
    }

    if (result == B_NAME_NOT_FOUND) {
        // the plugin found nothing (a document without bookmarks, a source file without includes): that is an empty
        // result, not an error
        spdlog::debug("plugin {} found no relations in {}.", pluginSig, sourceRef->name);
        reply->what = sensei::cmd::kResult;
        reply->AddRef("refs", sourceRef);
        sen::reply::SetStatus(reply, sen::status::kNoContent);
        sen::reply::SetDetail(reply, "no relations found");
        return B_OK;
    }

    if (result == B_OK)
        result = TransformPluginResult(&rootNode, &typeMapping, &attrMapping, &pluginReplyTransformed);

    if (result != B_OK) {
        spdlog::error("could not transform plugin result: {}\nResult so far:", strerror(result));
        sen::DumpMessage(pluginReplyTransformed);
        return result;
    }

    BString kind;
    BMessage labelMessage;
    if (relationConfig != NULL && relationConfig->FindMessage(sen::conf::kRelation, &labelMessage) == B_OK)
        kind = labelMessage.GetString(sen::attr::kRelationLabel, "");
    FillExtractedItems(&pluginReplyTransformed, pluginSig, kind.String());

    reply->what = sensei::cmd::kResult;
    reply->AddRef("refs", sourceRef);
    reply->Append(pluginReplyTransformed);

    return B_OK;
}

status_t RelationHandler::TransformPluginResult(
    const BMessage *itemMsg,
    const BMessage *typeMapping,    // TODO: not yet handled here
    const BMessage *attrMapping,
    BMessage       *itemResult)
{
    BMessage     propertiesMsg, childMsg, childResult;
    int32        fieldCount, elementCount, itemCount;
    type_code    type;
    status_t     status;

    // skip processing empty messages at any level
    if (itemMsg->IsEmpty()) {
        spdlog::debug("  - skipping empty sub message.");
        return B_OK;
    }

    // get number of data members in this item message
    fieldCount = itemMsg->CountNames(B_ANY_TYPE);
    char *itemMsgName;

    // get cardinality of fields in this item message (format requires a label and same count for all fields)
    status = itemMsg->GetInfo(sensei::key::kLabel, &type, &itemCount);
    if (status != B_OK) {
        if (status == B_NAME_NOT_FOUND || type != B_STRING_TYPE) {
            spdlog::error("could not find expected LABEL in item message of plugin result.");
            return B_OK;    // fail gracefully
        }

        spdlog::error("could not inspect message: {}", strerror(status));
        return status;
    }

    spdlog::debug("processing itemMsg with {} data members and cardinality of {}.", fieldCount, itemCount);

    for (int32 item = 0; item < itemCount; item++) {
        // prepare for new item properties
        propertiesMsg.MakeEmpty();
        int32 flatProperties = 0, nestedProperties = 0;

        for (int32 field = 0; field < fieldCount; field++) {
            char*        fieldName;
            type_code    fieldType;
            const void*  data;
            ssize_t	     size;

            status = itemMsg->GetInfo(B_ANY_TYPE, field, &fieldName, &fieldType, &elementCount);
            if (status == B_OK)
                status = itemMsg->FindData(fieldName, fieldType, item, &data, &size);

            if (status != B_OK) {
                spdlog::error("error inspecting item {}, field {}: {}", item, field, strerror(status));
                return status;
            }
            if (itemCount != elementCount) {
                spdlog::error("  ? invalid/unsupported message format: non-uniform item count at field {}, {} vs. {} (current).",
                        fieldName, itemCount, elementCount);
                return B_BAD_VALUE;
            }

            spdlog::debug("processing item {:02} / {:02}, field {}\t({:02} / {:02}).",
                item + 1, itemCount, fieldName, field + 1, fieldCount);

            // map property name to common attribute name as per attribute map
            // default is to keep the name if no mapping was defined.
            // for self relations, the pseudo "SELF" ID maps to the inode (passed in by caller this way)
            const char *commonName = attrMapping->GetString(fieldName, fieldName);

            if (fieldType == B_MESSAGE_TYPE) {
                childMsg.MakeEmpty();
                childResult.MakeEmpty();

                status = itemMsg->FindMessage(fieldName, item, &childMsg);

                // only process B_MESSAGE_TYPE entries here
                if (status == B_OK) {
                    spdlog::debug("  > processing sub item...");

                    // and recurse to enrich sub item
                    status = TransformPluginResult(&childMsg, typeMapping, attrMapping, &childResult);

                    if (status == B_OK) {
                        // ommit empty child nodes
                        if (! childResult.IsEmpty()) {
                            status = propertiesMsg.AddMessage(commonName, &childResult);
                            nestedProperties++;
                        }
                    }
                }
            } else  {
                // add flat property
                if (item == 0) {    // a little optimization since we know how many items we will add
                    status = propertiesMsg.AddData(commonName, fieldType, data, size, true, itemCount);
                } else {
                    status = propertiesMsg.AddData(commonName, fieldType, data, size);
                }

                if (status == B_OK) {
                    flatProperties++;
                }
            }

            if (status != B_OK) {
                spdlog::error("  x failed to process item {}, field '{}' ['{}']: {}",
                        item, fieldName, commonName, strerror(status));
                return status;
            }
        }  // field loop

        if (status == B_OK) {
            spdlog::debug("* got {} nested and {} flat properties", nestedProperties, flatProperties);

            // possibly enrich IF item contains an ID
            const char* itemId = propertiesMsg.GetString(sensei::key::kItemId);

            if (itemId == NULL || strlen(itemId) == 0) {
                propertiesMsg.RemoveName(sensei::key::kItemId);
                status = propertiesMsg.AddString(sen::key::kItemId, GenerateId() );
            }

            if (nestedProperties > 0 && flatProperties == 0) {
                // ommit empty intermediary nodes when there are just sub nodes at this level
                status = itemResult->Append(propertiesMsg);
            } else {
                status = itemResult->AddMessage(sen::key::kRelations, &propertiesMsg);
            }

            if (status != B_OK) {
                spdlog::error("  x failed to add properties to result: {}", strerror(status));
            }
        }
    }  // item loop

    return status;
}

status_t RelationHandler::GetPluginsForTypeAndFeature(
    const char* mimeType,
    const char* feature,
    BMessage* pluginConfig)
{
    spdlog::debug("  > looking for {} plugins", feature);

    std::vector<entry_ref> plugins;
    status_t result = sen::FindPlugins(feature, &plugins);
    if (result != B_OK) {
        spdlog::error("could not execute query for suitable SENSEI extractors: {}", strerror(result));
        return result;
    }

    int32 pluginCount = 0;
    for (const entry_ref& pluginRef : plugins) {
        BEntry entry(&pluginRef);
        BPath path(&pluginRef);
        spdlog::debug("found plugin with path {}", path.Path());

        // get MIME-Type == application_signature of plugin to use as key later
        BFile pluginFile(&entry, B_READ_ONLY);
        if ((result = pluginFile.InitCheck()) != B_OK || !(pluginFile.IsFile())) {
            spdlog::error("failed to get appInfo of plugin file {}: {}", entry.Name(), strerror(result));
            return result;
        }
        BAppFileInfo pluginInfo(&pluginFile);
        char pluginAppSig[B_MIME_TYPE_LENGTH];
        if ((result = pluginInfo.GetSignature(pluginAppSig)) != B_OK) {
            spdlog::error("failed to get app signature of plugin file {}: {}", entry.Name(), strerror(result));
            return result;
        }
        spdlog::debug("got plugin app signature: {}", pluginAppSig);

        // filter for supported input type
        if (pluginInfo.IsSupportedType(mimeType)) {
            // get supported output types and add to lookup map accordingly
            // todo: there may be more plugins per type, supporting different aspects and
            // returning different output type - later we need to detect and handle overlaps!
            spdlog::debug("Adding extractor plugin {} for handling type {}", pluginAppSig, mimeType);

            entry_ref ref(pluginRef);
            result = GetPluginConfig(pluginAppSig, &ref, mimeType, pluginConfig);
            if (result != B_OK){
                spdlog::error("skipping compatible extractor plugin {} due to error: {}.", pluginAppSig, strerror(result));
                // better luck next time?
                continue;
            }

            pluginCount++;
        } else {
            spdlog::debug("extractor plugin {} does not support type {}", pluginAppSig, mimeType);
        }
    }

    if (pluginCount == 0) {
        spdlog::debug("no matching extractor found for type {}", mimeType);
        return B_OK;
    }

    spdlog::debug("found {} suitable plugins.", pluginCount);
    spdlog::debug("plugin output map is:");
    sen::DumpMessage(pluginConfig);

    return B_OK;
}

status_t RelationHandler::GetPluginConfig(
    const char* pluginSig,
    entry_ref* pluginRef,
    const char* pluginMimeType,
    BMessage* pluginConfig)
{
    BNode node(pluginRef);
    status_t result;

    if ((result = node.InitCheck()) != B_OK) {
        return result;
    }

    // retrieve type and attribute mapping config from plugin resources
    BMessage typeMappings;
    BMessage attrMappings;

    result = GetAttrMessage(&node, sensei::key::kTypeMapping, &typeMappings);
    if (result == B_OK)
        result = GetAttrMessage(&node, sensei::key::kAttrMapping, &attrMappings);

    if (result != B_OK) {
        return result;
    }

    // add mapping from plugin's output types to the plugin signature so we can resolve the relation later.
    BMessage typesToPlugins;
    typesToPlugins.AddString(pluginMimeType, pluginSig);
    pluginConfig->AddMessage(sensei::key::kTypesPlugins, &typesToPlugins);

    // store default type separately if available for easier access and remove from individual type mappings
    BString defaultType;
    result = typeMappings.FindString(sensei::key::kDefault, &defaultType);

    if (result == B_OK) {
        pluginConfig->AddString(sensei::key::kDefaultType, defaultType);
        // and remove from type mappings
        typeMappings.RemoveData(sensei::key::kDefault);
    }

    // add default attribute mappings if not specified otherwise
    if (!attrMappings.HasString(sensei::key::kLabel))
        attrMappings.AddString(sensei::key::kLabel, "SEN:REL:Label");

    // add mapping configs to plugin config
    pluginConfig->AddMessage(sensei::key::kTypeMapping, &typeMappings);
    pluginConfig->AddMessage(sensei::key::kAttrMapping, &attrMappings);

    return result;
}

status_t RelationHandler::GetAttrMessage(const BNode* node, const char* name, BMessage* attrMessage)
{
    attr_info attrInfo;
    status_t  result;

    if ((result = node->GetAttrInfo(name, &attrInfo)) != B_OK) {
        if (result == B_ENTRY_NOT_FOUND) {
            spdlog::error("expected plugin config attribute '{}' not found in plugin.", name);
        } else {
            spdlog::error("error getting plugin config for '{}' from attribute info for plugin: {}",
                name, strerror(result));
        }
        return result;
    }

    char* attrValue = new char[attrInfo.size + 1];
    result = node->ReadAttr(
            name,
            B_MESSAGE_TYPE,
            0,
            attrValue,
            attrInfo.size);

    if (result == 0) {
        spdlog::error("no {} config found for plugin.", name);
        return B_ENTRY_NOT_FOUND;
    } else if (result < 0) {
        spdlog::error("failed to read mappings from attribute {} of plugin: {}", name, strerror(result));
        return result;
    }

    return attrMessage->Unflatten(attrValue);
}

status_t RelationHandler::GetInodeForRef(const entry_ref* srcRef, BString* inode)
{
	// get inode as folder ID instead of SEN:ID, no need to create one for now
	BEntry srcEntry(srcRef);
	status_t result = srcEntry.InitCheck();

	if (result == B_OK) {
		struct stat srcStat;
		result = srcEntry.GetStat(&srcStat);

		if (result == B_OK) {
			*inode << srcStat.st_ino;
		}
	}
	if (result != B_OK) {
		spdlog::warn("could not get inode for srcRef {}: {}", srcRef->name, strerror(result) );
		// fall back
		*inode << srcRef->device << "_" << srcRef->directory << "_" << srcRef->name;
        result = B_OK;
	}

	return result;
}

BString RelationHandler::GetMimeTypeForRef(const entry_ref *ref) {
    BNode sourceNode(ref);
    status_t result;
    if ((result = sourceNode.InitCheck()) != B_OK) {
        spdlog::error("could not initialize source node {}: {}", ref->name, strerror(result));
        return BString();
    }
    BNodeInfo sourceInfo(&sourceNode);
    if ((result = sourceInfo.InitCheck()) != B_OK) {
        spdlog::error("could not initialize source node info for {}: {}", ref->name, strerror(result));
        return BString();
    }

    char sourceType[B_MIME_TYPE_LENGTH];
    if (sourceInfo.GetType(sourceType) == B_OK && sourceType[0] != '\0')
        return BString(sourceType);

    // a file without a type (made by a program that did not set it, or from the command line): guess it from the name and
    // the content, the way Tracker does
    BMimeType guessed;
    if (BMimeType::GuessMimeType(ref, &guessed) == B_OK && guessed.InitCheck() == B_OK) {
        spdlog::debug("{} has no MIME type, guessed {}", ref->name, guessed.Type());
        return BString(guessed.Type());
    }

    spdlog::error("could not get MIME type for source node {}", ref->name);
    return BString();
}

std::vector<BString> RelationHandler::GetTypesForRef(const entry_ref *ref) {
    std::vector<BString> types;
    BString technical = GetMimeTypeForRef(ref);
    if (!technical.IsEmpty())
        types.push_back(technical);
    BNode node(ref);
    BString semantic;
    if (node.InitCheck() == B_OK && node.ReadAttrString(sensei::key::kSemanticType, &semantic) == B_OK && !semantic.IsEmpty() && semantic != technical)
        types.push_back(semantic);
    return types;
}


bool RelationHandler::FindNamedNavigator(const char* relationType, BString* pluginSig)
{
    // the navigator of the relation type: its preferred application (set from the plugin that names the type in its file types, see AssignPreferredNavigator)
    BMimeType type(relationType);
    char signature[B_MIME_TYPE_LENGTH];
    if (type.InitCheck() != B_OK || type.GetPreferredApp(signature) != B_OK) {
        if (type.InitCheck() != B_OK || AssignPreferredNavigator(&type) != B_OK || type.GetPreferredApp(signature) != B_OK)
            return false;
    }

    // Only a plugin that names this relation type itself (among the types that it handles) is asked: one that handles the supertype "relation" (the navigators that open the target of a
    // relation) does not know the question and would never answer.
    entry_ref pluginRef;
    bool named = false;
    if (be_roster->FindApp(signature, &pluginRef) == B_OK) {
        BFile pluginFile(&pluginRef, B_READ_ONLY);
        BAppFileInfo appInfo(&pluginFile);
        BMessage supported;
        BString each;
        if (appInfo.InitCheck() == B_OK && appInfo.GetSupportedTypes(&supported) == B_OK) {
            for (int32 i = 0; supported.FindString("types", i, &each) == B_OK; i++)
                named = named || each == relationType;
        }
    }
    if (!named) {
        spdlog::debug("the navigator {} of the relation type {} does not name the type: not asked", signature, relationType);
        return false;
    }
    *pluginSig = signature;
    return true;
}


status_t RelationHandler::AskNavigator(const entry_ref* sourceRef, const char* relationType, BMessage* pluginReply, BString* pluginSig)
{
    if (!FindNamedNavigator(relationType, pluginSig)) {
        spdlog::warn("no navigator plugin answers the relation type {}", relationType);
        return B_NAME_NOT_FOUND;
    }

    bool allowed = false;
    if (!sen::consent::Scope::MayAsk(pluginSig->String(), *sourceRef, &allowed))
        return B_NOT_ALLOWED;

    // as for self relations: a plugin is a multiple launch application that quits right after it has replied: talk to the instance that is started here
    team_id pluginTeam = -1;
    status_t result = be_roster->Launch(pluginSig->String(), (BMessage*)NULL, &pluginTeam);
    if (result != B_OK) {
        spdlog::error("failed to launch plugin {}: {}", pluginSig->String(), strerror(result));
        return result;
    }

    BMessage request(sensei::cmd::kResolve);
    request.AddRef("refs", sourceRef);
    if (allowed)
        request.AddBool(sen::key::kLookupAllowed, true);
    request.AddString(sen::key::kRelationType, relationType);

    // The Library folders of the entity types of the relation: the plugin may have to make an entity (a place that is missing), and cannot ask the server for the folder, which waits
    // for its answer. The server knows them: here they are.
    BMessage libraries;
    GetLibrariesFor(relationType, &libraries);
    request.AddMessage(sensei::key::kLibraries, &libraries);

    BMessenger pluginMessenger(pluginSig->String(), pluginTeam);
    PluginReplyCollector* collector = new PluginReplyCollector();
    collector->Run();
    result = pluginMessenger.SendMessage(&request, BMessenger(collector));
    if (result == B_OK)
        result = collector->WaitForReply(pluginReply, pluginTeam, kResolveLimit);
    if (collector->Lock())
        collector->Quit();
    if (result != B_OK) {
        spdlog::error("failed to communicate with plugin {}: {}", pluginSig->String(), strerror(result));
        if (result == B_TIMED_OUT)
            kill_team(pluginTeam);      // (it did not answer: it is not left running)
        return result;
    }
    result = pluginReply->GetInt32(sensei::key::kResult, B_OK);
    // (a navigator that says that there is nothing to find has found no targets: an empty relation, which is no error)
    if (result == B_ENTRY_NOT_FOUND) {
        spdlog::debug("plugin {} found nothing of {} for {}", pluginSig->String(), relationType, sourceRef->name);
        pluginReply->RemoveName(sensei::key::kTargets);
        return B_OK;
    }
    if (result != B_OK)
        spdlog::error("plugin {} could not resolve {} of {}: {}", pluginSig->String(), relationType, sourceRef->name, strerror(result));
    return result;
}


status_t RelationHandler::ResolveDynamicRelationsWithPlugin(const entry_ref* sourceRef, const char* relationType, BMessage* relations, BMessage* idToRefMap)
{
    BMessage pluginReply;
    BString pluginSig;
    status_t result = AskNavigator(sourceRef, relationType, &pluginReply, &pluginSig);
    if (result == B_NAME_NOT_FOUND)
        return B_OK;            // (nothing can be found: no relations, not an error that stops the menu)
    if (result != B_OK)
        return result;

    // a set of properties for each target, as the relations of a stored relation: the properties of the plugin, and that the relation cannot be changed (it is worked out)
    BMessage target;
    int32 found = 0;
    for (int32 index = 0; pluginReply.FindMessage(sensei::key::kTargets, index, &target) == B_OK; index++) {
        entry_ref targetRef;
        if (target.FindRef(sen::key::kTargetRef, &targetRef) != B_OK || !BEntry(&targetRef).Exists())
            continue;
        char targetId[sen::id::kLength];
        if (GetOrCreateId(&targetRef, targetId, true) != B_OK) {
            spdlog::warn("no SEN:ID for {}: not shown as a target of {}", targetRef.name, relationType);
            continue;
        }
        BMessage properties(target);
        properties.RemoveName(sen::key::kTargetRef);
        if (!properties.HasBool(sen::attr::kRelationReadOnly))
            properties.AddBool(sen::attr::kRelationReadOnly, true);
        BString relationId;
        sen::relation::AddSet(relations, targetId, properties, &relationId);
        if (!idToRefMap->HasRef(targetId))
            idToRefMap->AddRef(targetId, &targetRef);
        found++;
    }
    spdlog::debug("plugin {} found {} target(s) of {} for {}", pluginSig.String(), found, relationType, sourceRef->name);
    return B_OK;
}


void RelationHandler::GetLibrariesFor(const char* relationType, BMessage* libraries, const BMessage* knownConfig)
{
    BMessage config;
    if (knownConfig != NULL)
        config = *knownConfig;
    if (fConfig == NULL || (knownConfig == NULL && GetRelationConfig(relationType, &config) != B_OK))
        return;
    BMessage settings;
    fConfig->GetConfig(&settings);
    for (const char* field : {sen::conf::kSourceTypes, sen::conf::kTargetTypes, sen::conf::kMaterialiseAs}) {
        const char* type;
        for (int32 index = 0; config.FindString(field, index, &type) == B_OK; index++) {
            BPath folder;
            std::string context;
            entry_ref folderRef;
            if (strncmp(type, "entity/", 7) == 0 && !libraries->HasRef(type)
                    && sen::library::Resolve(settings, "", type, true, &folder, &context) == B_OK && get_ref_for_path(folder.Path(), &folderRef) == B_OK)
                libraries->AddRef(type, &folderRef);
        }
    }
}


void RelationHandler::RemoveStaleSets(const entry_ref& source, const char* relationType, const char* keepTargetId, const BMessage& item)
{
    BMessage forward;
    if (ReadRelationMessage(source, relationType, &forward) != B_OK)
        return;

    struct Stale { std::string targetId, relationId; };
    std::vector<Stale> stale;
    char* name;
    type_code type;
    for (int32 i = 0; forward.GetInfo(B_MESSAGE_TYPE, i, &name, &type) == B_OK; i++) {
        if (strcmp(name, keepTargetId) == 0 || sen::relation::IsPending(forward, name))
            continue;
        // gone: no file has the ID any more, or it is in the Trash (only that: a copy that is kept elsewhere is no stale relation)
        entry_ref ref;
        bool gone = false;
        status_t found = QueryForUniqueSenId(name, &ref);
        if (found == B_ENTRY_NOT_FOUND) {
            gone = true;
        } else if (found == B_OK) {
            BPath refPath(&ref);
            std::string path = refPath.Path() != NULL ? refPath.Path() : "";
            for (char& c : path)
                c = (char)tolower((unsigned char)c);
            gone = path.find("/trash/") != std::string::npos;
        }
        if (!gone)
            continue;
        int32 sets = sen::relation::CountSets(forward, name);
        for (int32 s = 0; s < sets; s++) {
            BMessage set;
            if (sen::relation::GetSet(forward, name, s, &set) != B_OK)
                continue;
            // the same item: what the plugin said of it (its identifier) is the same in the set
            int32 compared = 0;
            bool same = true;
            char* field;
            type_code fieldType;
            for (int32 f = 0; same && item.GetInfo(B_STRING_TYPE, f, &field, &fieldType) == B_OK; f++) {
                if (strcmp(field, sen::onto::core::attr::kRelProvenance) == 0)
                    continue;
                compared++;
                same = strcmp(set.GetString(field, ""), item.GetString(field, "")) == 0;
            }
            if (same && compared > 0)
                stale.push_back({name, set.GetString(sen::key::kRelationId, "")});
        }
    }
    for (const Stale& each : stale) {
        sen::AttrSnapshot tx;
        BString removed;
        if (RemoveRelationTx(source, relationType, each.targetId.c_str(), each.relationId.c_str(), false, &tx, &removed, true) != B_OK)
            tx.Restore();
        else
            spdlog::debug("took away the relation {} from {} to the entity {} that is gone", relationType, source.name, each.targetId);
    }
}


status_t RelationHandler::AskPluginToMaterialise(const entry_ref& sourceRef, const char* relationType, const BMessage& config, const BMessage& items,
                                                 const entry_ref* destination, BMessage* pluginReply, BString* pluginSig)
{
    // the plugin of the relation: the one that is its preferred application (the extractor of a contained relation), unless the items name who makes them
    BMimeType type(relationType);
    char signature[B_MIME_TYPE_LENGTH];
    const char* maker = config.GetString(sen::conf::kMaterialiseBy, "");
    if (maker[0] != '\0') {
        strlcpy(signature, maker, sizeof(signature));
    } else if (type.InitCheck() != B_OK || type.GetPreferredApp(signature) != B_OK) {
        spdlog::warn("no plugin makes the entities of the relation type {}", relationType);
        return B_NAME_NOT_FOUND;
    }
    *pluginSig = signature;
    if (!items.HasMessage(sensei::key::kItems))
        return B_BAD_VALUE;

    bool allowed = false;
    if (!sen::consent::Scope::MayAsk(signature, sourceRef, &allowed))
        return B_NOT_ALLOWED;

    team_id pluginTeam = -1;
    status_t result = be_roster->Launch(signature, (BMessage*)NULL, &pluginTeam);
    if (result != B_OK) {
        spdlog::error("failed to launch plugin {}: {}", signature, strerror(result));
        return result;
    }

    BMessage request(items);
    request.what = sensei::cmd::kMaterialise;
    request.AddRef("refs", &sourceRef);
    if (allowed)
        request.AddBool(sen::key::kLookupAllowed, true);
    request.AddString(sen::key::kRelationType, relationType);
    BMessage libraries;
    GetLibrariesFor(relationType, &libraries, &config);
    // what is dropped in a folder is made there: the folder is the Library of the entity type for this request
    if (destination != NULL) {
        const char* entityType = config.GetString(sen::conf::kMaterialiseAs, "");
        libraries.RemoveName(entityType);
        libraries.AddRef(entityType, destination);
        request.AddRef(sen::key::kDestinationRef, destination);
    }
    request.AddMessage(sensei::key::kLibraries, &libraries);

    BMessenger pluginMessenger(signature, pluginTeam);
    PluginReplyCollector* collector = new PluginReplyCollector();
    collector->Run();
    result = pluginMessenger.SendMessage(&request, BMessenger(collector));
    if (result == B_OK)
        result = collector->WaitForReply(pluginReply, pluginTeam, kResolveLimit);
    if (collector->Lock())
        collector->Quit();
    if (result != B_OK) {
        spdlog::error("failed to communicate with plugin {}: {}", signature, strerror(result));
        if (result == B_TIMED_OUT)
            kill_team(pluginTeam);
        return result;
    }
    result = pluginReply->GetInt32(sensei::key::kResult, B_OK);
    if (result != B_OK)
        spdlog::error("plugin {} could not make the entities of {}: {}", signature, relationType, strerror(result));
    return result;
}


status_t RelationHandler::MaterialiseItems(const BMessage* message, BMessage* reply)
{
    entry_ref sourceRef;
    BString relationType;
    if (message->FindRef(sen::key::kSourceRef, &sourceRef) != B_OK || message->FindString(sen::key::kRelationType, &relationType) != B_OK)
        return B_BAD_VALUE;

    // only a relation that says what its items stand for has entities to make: for any other the file of the relation is what is kept
    BMessage config;
    status_t result = GetRelationConfig(relationType.String(), &config);
    if (result != B_OK)
        return result;
    if (!config.HasString(sen::conf::kMaterialiseAs)) {
        // a type that many plugins use (Contains) does not say it: the items do, what they stand for and which plugin makes it (the works of a bibliography)
        BMessage first;
        if (message->FindMessage(sen::key::kRelationProperties, &first) != B_OK)
            return B_NOT_SUPPORTED;
        const char* entityType = first.GetString(sen::conf::kMaterialiseAs, "");
        const char* maker = first.GetString(sen::conf::kMaterialiseBy, "");
        if (strncmp(entityType, "entity/", 7) != 0 || strncasecmp(maker, kPluginSignaturePrefix, strlen(kPluginSignaturePrefix)) != 0)
            return B_NOT_SUPPORTED;
        config.AddString(sen::conf::kMaterialiseAs, entityType);
        config.AddString(sen::conf::kMaterialiseBy, maker);
    }

    // the pending items of a lazy relation (a work that a paper cites): the entity is made and the item becomes a relation to it (MaterialisePending)
    if (config.GetBool(sen::conf::kLazy, false)) {
        BStringList keys;
        BMessage item;
        for (int32 index = 0; message->FindMessage(sen::key::kRelationProperties, index, &item) == B_OK; index++) {
            const char* key = item.GetString(sen::key::kItemId, "");
            if (key[0] != '\0' && !keys.HasString(key))
                keys.Add(key);
        }
        if (keys.IsEmpty())
            return B_BAD_VALUE;
        return MaterialisePending(sourceRef, relationType.String(), config, &keys, reply);
    }

    BMessage items;
    BMessage item;
    for (int32 index = 0; message->FindMessage(sen::key::kRelationProperties, index, &item) == B_OK; index++)
        items.AddMessage(sensei::key::kItems, &item);
    entry_ref destination;
    const bool hasDestination = message->FindRef(sen::key::kDestinationRef, &destination) == B_OK;

    BMessage pluginReply;
    BString pluginSigStr;
    result = AskPluginToMaterialise(sourceRef, relationType.String(), config, items, hasDestination ? &destination : NULL, &pluginReply, &pluginSigStr);
    if (result != B_OK)
        return result;
    const char* pluginSig = pluginSigStr.String();

    // the entity is a part of the file that it was made from: the relation Contains of the core ontology says so (the file contains it, and it is contained in the file), stored like
    // any other. The item that it is of is kept with it
    BMessage containsConfig;
    const bool storeContains = GetRelationConfig(sen::onto::core::mime::kContains, &containsConfig) == B_OK;

    // for each item that has an entity: the file of it, with its SEN:ID, and the item that it is of
    BMessage target;
    for (int32 index = 0; pluginReply.FindMessage(sensei::key::kTargets, index, &target) == B_OK; index++) {
        entry_ref targetRef;
        if (target.FindRef(sen::key::kTargetRef, &targetRef) != B_OK || !BEntry(&targetRef).Exists())
            continue;
        char targetId[sen::id::kLength];
        if (GetOrCreateId(&targetRef, targetId, true) == B_OK) {
            target.RemoveName(sen::key::kTargetId);
            target.AddString(sen::key::kTargetId, targetId);
        }
        if (storeContains) {
            // the properties of the relation are what the plugin says besides the entity and the item (its identifier): the id of the item is made new at every listing, so it is not kept
            BMessage properties(target);
            properties.RemoveName(sen::key::kTargetRef);
            properties.RemoveName(sen::key::kItemId);
            properties.RemoveName(sen::key::kTargetId);
            properties.RemoveName(sen::onto::core::attr::kRelProvenance);
            properties.AddString(sen::onto::core::attr::kRelProvenance, pluginSig);
            // an item with a kind of its own ("lists") keeps it, and what tells it from the other items of that kind
            BMessage requested;
            for (int32 i = 0; items.FindMessage(sensei::key::kItems, i, &requested) == B_OK; i++) {
                if (strcmp(requested.GetString(sen::key::kItemId, ""), target.GetString(sen::key::kItemId, "")) != 0)
                    continue;
                BMessage kinds;
                const char* kind = requested.GetString(sen::attr::kRelationKind, "");
                if (!properties.HasString(sen::attr::kRelationKind) && containsConfig.FindMessage(sen::conf::kKindLabels, &kinds) == B_OK && kinds.HasString(kind)) {
                    properties.AddString(sen::attr::kRelationKind, kind);
                    const char* citation = requested.GetString(kCitationProperty, "");
                    if (citation[0] != '\0')
                        properties.AddString(kCitationProperty, citation);
                }
                break;
            }
            // (the kind of the relation is its label, as for the items of the extractor: "contains"; the entity has the inverse one, "contained in")
            BMessage containsLabel;
            if (!properties.HasString(sen::attr::kRelationKind) && containsConfig.FindMessage(sen::conf::kRelation, &containsLabel) == B_OK
                    && containsLabel.GetString(sen::attr::kRelationLabel, "")[0] != '\0')
                properties.AddString(sen::attr::kRelationKind, containsLabel.GetString(sen::attr::kRelationLabel, ""));
            sen::AttrSnapshot tx;
            BString relationId;
            bool created = false;
            if (AddRelationTx(sourceRef, targetRef, sen::onto::core::mime::kContains, properties, containsConfig, &tx, &relationId, &created) != B_OK) {
                tx.Restore();
                spdlog::warn("could not store that {} contains the entity {}", sourceRef.name, targetRef.name);
            } else {
                // (an entity that was deleted and is made again is a new file with a new SEN:ID: the relation to the old one is replaced, not kept beside it)
                RemoveStaleSets(sourceRef, sen::onto::core::mime::kContains, targetId, properties);
            }
        }
        reply->AddMessage(sensei::key::kTargets, &target);
    }
    return B_OK;
}
