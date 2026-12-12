/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#include "Enrichment.h"

#include <AppFileInfo.h>
#include <Application.h>
#include <File.h>
#include <MimeType.h>
#include <Node.h>
#include <NodeInfo.h>
#include <Notification.h>
#include <Roster.h>

#include <Looper.h>
#include <OS.h>

#include <map>
#include <string>
#include <vector>

#include <sen/Sen.h>
#include <sen/Sensei.h>
#include <spdlog/spdlog.h>

#include "../relations/AttrSnapshot.h"
#include "../relations/QueryUtil.h"
#include "../relations/RelationHandler.h"

namespace sen {
namespace enrich {

/** the type of a file as it is stored, else as it is guessed (empty if there is none) */
static BString
TypeOf(const entry_ref& ref)
{
	char type[B_MIME_TYPE_LENGTH];
	type[0] = '\0';
	BNode node(&ref);
	if (node.InitCheck() == B_OK)
		BNodeInfo(&node).GetType(type);
	if (type[0] == '\0') {
		BMimeType guessed;
		if (BMimeType::GuessMimeType(&ref, &guessed) == B_OK && guessed.Type() != NULL)
			strlcpy(type, guessed.Type(), sizeof(type));
	}
	return BString(type);
}

/** the semantic type of a file (META:TYPE) if it has one that is not its technical type, else empty */
static BString
SemanticTypeOf(const entry_ref& ref, const BString& technical)
{
	BString semantic;
	BNode node(&ref);
	if (node.InitCheck() != B_OK || node.ReadAttrString(sensei::key::kSemanticType, &semantic) != B_OK || semantic == technical)
		return BString();
	return semantic;
}

/**
 * The first plugin of those that enrich that says that it handles the type of the file: its technical type (application/pdf), or its semantic type (document/...) that an earlier enrichment
 * has set: a plugin names what it supports, either one.
 */
static bool
PluginFor(const std::vector<entry_ref>& plugins, const BString& type, const BString& semanticType, entry_ref* found)
{
	for (const entry_ref& plugin : plugins) {
		BFile file(&plugin, B_READ_ONLY);
		if (file.InitCheck() != B_OK)
			continue;
		BAppFileInfo info(&file);
		if (info.InitCheck() != B_OK)
			continue;
		if (info.IsSupportedType(type.String()) || (!semanticType.IsEmpty() && info.IsSupportedType(semanticType.String()))) {
			*found = plugin;
			return true;
		}
	}
	return false;
}

/** a job for the queue: the file as `file`, the plugin as `plugin`, `wipe` and `auto` as they were asked */
static const uint32 kEnrichJob = 'SEnj';

/** the longest that a plugin is waited for (one that asks the user may take its time) */
static const bigtime_t kLongestWait = 15 * 60 * 1000000LL;

/** the relations that the plugins made are removed from the thread of a queue, with the application locked (the server answers its requests from the thread of the application): the handler to ask is set by Handle() */
static RelationHandler* sRelations = NULL;

/** the signature of a plugin (what the relations that it makes have as their provenance), empty if it has none */
static BString
SignatureOf(const entry_ref& plugin)
{
	char signature[B_MIME_TYPE_LENGTH];
	signature[0] = '\0';
	BFile file(&plugin, B_READ_ONLY);
	BAppFileInfo info(&file);
	if (file.InitCheck() == B_OK && info.InitCheck() == B_OK)
		info.GetSignature(signature);
	return BString(signature);
}

/**
 * The queue of the files that are enriched: a looper, which handles one message at a time, in the order in which they came (the message queue of a BLooper is
 * a BMessageQueue). A job is handled until its plugin has ended, so the next one starts when the one before it is done: a plugin may ask the user (BERT
 * chooses between several books), and several windows at once, for different files, cannot be answered. There is a queue for each plugin, for all requests: files of a
 * second request for the same plugin wait for those of the first, while another plugin enriches its files at the same time.
 */
class EnrichQueue : public BLooper {
public:
	EnrichQueue(const char* plugin)
		:
		BLooper((std::string("sen enrich queue ") + plugin).c_str(), B_NORMAL_PRIORITY)
	{
	}

	virtual void
	MessageReceived(BMessage* message)
	{
		if (message->what != kEnrichJob) {
			BLooper::MessageReceived(message);
			return;
		}

		entry_ref file, plugin;
		if (message->FindRef("file", &file) != B_OK || message->FindRef("plugin", &plugin) != B_OK)
			return;

		// a file that a person has enriched before: what the plugin made of it then goes, the plugin makes it again (the server cannot know which of the old relations the plugin would
		// make again, a relation to another entity is not the same one: so they would be there twice)
		sen::AttrSnapshot before;
		int32 cleared = 0;
		const BString signature = SignatureOf(plugin);
		const bool forget = sRelations != NULL && !message->GetBool("auto", false) && !signature.IsEmpty();
		if (forget && be_app->Lock()) {
			if (sRelations->RemoveRelationsMadeBy(file, signature.String(), &before, &cleared) != B_OK) {
				before.Restore();
				cleared = 0;
			}
			be_app->Unlock();
			if (cleared > 0)
				spdlog::info("enrich: {} relations that '{}' made of '{}' are made again", (int)cleared, plugin.name, file.name);
		}

		BMessage launch(B_REFS_RECEIVED);
		launch.AddRef("refs", &file);
		launch.AddBool("wipe", message->GetBool("wipe", true));
		if (message->GetBool("auto", false))
			launch.AddBool("auto", true);

		team_id team = -1;
		status_t result = be_roster->Launch(&plugin, &launch, &team);
		if (result != B_OK && result != B_ALREADY_RUNNING) {
			spdlog::error("enrich: could not start plugin '{}' for '{}': {}", plugin.name, file.name, strerror(result));
			if (cleared > 0 && be_app->Lock()) {
				before.Restore();
				be_app->Unlock();
			}
			return;
		}
		spdlog::info("enrich: '{}' goes to plugin '{}'", file.name, plugin.name);

		// (a plugin that was running already, as a single launch application, is waited for as well)
		bigtime_t deadline = system_time() + kLongestWait;
		app_info info;
		while (team >= 0 && be_roster->GetRunningAppInfo(team, &info) == B_OK && system_time() < deadline)
			snooze(200000);

		// a plugin that made no relation at all (nothing found, the services not reachable) has not made them again: what was there is put back
		if (cleared > 0 && be_app->Lock()) {
			if (sRelations->CountRelationsMadeBy(file, signature.String()) == 0) {
				before.Restore();
				spdlog::info("enrich: '{}' made no relations of '{}': the old ones are kept", plugin.name, file.name);
			}
			be_app->Unlock();
		}
	}
};

/** the queue of a plugin, made when the first file is to be enriched with it (the server asks from its own thread, one request at a time) */
static EnrichQueue*
QueueFor(const entry_ref& plugin)
{
	static std::map<std::string, EnrichQueue*> queues;
	const std::string key = std::to_string(plugin.device) + ":" + std::to_string(plugin.directory) + "/" + plugin.name;
	EnrichQueue*& queue = queues[key];
	if (queue == NULL) {
		queue = new EnrichQueue(plugin.name);
		queue->Run();
	}
	return queue;
}

status_t
Handle(const BMessage& request, BString* detail, RelationHandler* relations)
{
	if (relations != NULL)
		sRelations = relations;
	std::vector<entry_ref> plugins;
	status_t result = sen::FindPlugins(sensei::feature::kEnrich, &plugins);
	if (result != B_OK) {
		spdlog::error("enrich: could not look for the plugins: {}", strerror(result));
		*detail = "could not look for the plugins";
		return result;
	}

	const bool wipe = request.GetBool("wipe", true);
	const bool automatic = request.GetBool("auto", false);

	std::vector<BMessage> jobs;
	int32 started = 0, unhandled = 0, files = 0;
	BString unhandledNames, unhandledType;
	entry_ref ref;
	for (int32 i = 0; request.FindRef("refs", i, &ref) == B_OK; i++) {
		files++;
		const BString type = TypeOf(ref);
		entry_ref plugin;
		if (type.IsEmpty() || !PluginFor(plugins, type, SemanticTypeOf(ref, type), &plugin)) {
			spdlog::info("enrich: no plugin handles '{}' (type '{}')", ref.name, type.String());
			unhandled++;
			if (!unhandledNames.IsEmpty())
				unhandledNames << ", ";
			unhandledNames << ref.name;
			unhandledType = type;
			continue;
		}

		BMessage job(kEnrichJob);
		job.AddRef("file", &ref);
		job.AddRef("plugin", &plugin);
		job.AddBool("wipe", wipe);
		job.AddBool("auto", automatic);
		jobs.push_back(job);
		spdlog::info("enrich: '{}' (type '{}') is for plugin '{}'", ref.name, type.String(), plugin.name);
		started++;
	}

	if (files == 0) {
		*detail = "no file to enrich";
		return B_BAD_VALUE;
	}

	// said once, not a dialog: nothing is held up and nothing stays on the screen
	if (unhandled > 0) {
		BString text;
		if (unhandled == 1 && !unhandledType.IsEmpty())
			text << "No plugin enriches a file of the type " << unhandledType << ": " << unhandledNames << ".";
		else
			text << "No plugin enriches " << unhandledNames << ".";
		BNotification notification(B_INFORMATION_NOTIFICATION);
		notification.SetGroup("SEN");
		notification.SetTitle("Nothing to enrich with");
		notification.SetContent(text.String());
		notification.Send();
	}

	if (started == 0) {
		*detail = "no plugin handles the type of the file";
		return B_NOT_SUPPORTED;
	}

	// one after the other, in the queue of the plugin: the server is not held up
	for (BMessage& job : jobs) {
		entry_ref plugin;
		if (job.FindRef("plugin", &plugin) == B_OK)
			QueueFor(plugin)->PostMessage(&job);
	}
	*detail = BString() << started << " file(s) will be enriched, one after the other";
	return B_OK;
}

}	// namespace enrich
}	// namespace sen
