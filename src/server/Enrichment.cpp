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
#include <thread>
#include <vector>

#include <sen/Sen.h>
#include <sen/Sensei.h>
#include <sen/SenPrivacy.h>
#include <spdlog/spdlog.h>

#include "../relations/AttrSnapshot.h"
#include "../relations/QueryUtil.h"
#include "../relations/RelationHandler.h"
#include "LookupQuestion.h"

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

/** a job for the queue: the files as `refs`, the plugin as `plugin`, `wipe`, `auto`, `quiet` and `reply_to` as they were asked */
static const uint32 kEnrichJob = 'SEnj';

/** the longest that a plugin is waited for, for each file of a list up to a few (one that asks the user may take its time) */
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

		entry_ref plugin;
		std::vector<entry_ref> files;
		entry_ref file;
		for (int32 index = 0; message->FindRef("refs", index, &file) == B_OK; index++)
			files.push_back(file);
		if (files.empty() || message->FindRef("plugin", &plugin) != B_OK)
			return;
		const bool quiet = message->GetBool("quiet", false);
		const bool allowed = message->GetBool(sen::key::kLookupAllowed, false);
		BMessenger reportTo;
		message->FindMessenger(sensei::key::kReplyTo, &reportTo);

		// a file that a person has enriched before: what the plugin made of it then goes, the plugin makes it again (the server cannot know which of the old relations the plugin would
		// make again, a relation to another entity is not the same one: so they would be there twice)
		struct Before {
			sen::AttrSnapshot	attributes;
			int32				cleared = 0;
		};
		std::vector<Before> before(files.size());
		const BString signature = SignatureOf(plugin);
		const bool forget = sRelations != NULL && !message->GetBool("auto", false) && !quiet && !signature.IsEmpty();
		for (size_t i = 0; forget && i < files.size(); i++) {
			if (!be_app->Lock())
				break;
			if (sRelations->RemoveRelationsMadeBy(files[i], signature.String(), &before[i].attributes, &before[i].cleared) != B_OK) {
				before[i].attributes.Restore();
				before[i].cleared = 0;
			}
			be_app->Unlock();
			if (before[i].cleared > 0)
				spdlog::info("enrich: {} relations that '{}' made of '{}' are made again", (int)before[i].cleared, plugin.name, files[i].name);
		}

		// (one start of the plugin for all of its files: it can keep to the limits of a service across them)
		BMessage launch(B_REFS_RECEIVED);
		for (const entry_ref& each : files)
			launch.AddRef("refs", &each);
		launch.AddBool("wipe", message->GetBool("wipe", true));
		if (message->GetBool("auto", false))
			launch.AddBool("auto", true);
		if (quiet)
			launch.AddBool(sen::key::kQuiet, true);
		if (allowed)
			launch.AddBool(sen::key::kLookupAllowed, true);
		const char* context;
		for (int32 index = 0; message->FindString(sen::key::kContext, index, &context) == B_OK; index++)
			launch.AddString(sen::key::kContext, context);
		if (reportTo.IsValid())
			launch.AddMessenger(sensei::key::kReplyTo, reportTo);

		team_id team = -1;
		status_t result = be_roster->Launch(&plugin, &launch, &team);
		if (result != B_OK && result != B_ALREADY_RUNNING) {
			spdlog::error("enrich: could not start plugin '{}' for {} file(s): {}", plugin.name, files.size(), strerror(result));
		} else {
			spdlog::info("enrich: {} file(s) go to plugin '{}'", files.size(), plugin.name);
			// (a plugin that was running already, as a single launch application, is waited for as well)
			bigtime_t deadline = system_time() + kLongestWait * static_cast<bigtime_t>(files.size() < 8 ? files.size() : 8);
			app_info info;
			while (team >= 0 && be_roster->GetRunningAppInfo(team, &info) == B_OK && system_time() < deadline)
				snooze(200000);
		}

		// a plugin that made no relation at all (nothing found, the services not reachable, not started) has not made them again: what was there is put back
		for (size_t i = 0; i < files.size(); i++) {
			if (before[i].cleared == 0 || !be_app->Lock())
				continue;
			if (sRelations->CountRelationsMadeBy(files[i], signature.String()) == 0) {
				before[i].attributes.Restore();
				spdlog::info("enrich: '{}' made no relations of '{}': the old ones are kept", plugin.name, files[i].name);
			}
			be_app->Unlock();
		}

		if (reportTo.IsValid()) {
			BMessage done(sensei::cmd::kResult);
			done.AddBool(sen::key::kEnrichDone, true);
			for (const entry_ref& each : files)
				done.AddRef("refs", &each);
			reportTo.SendMessage(&done, static_cast<BHandler*>(NULL), 5000000);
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

bool
IsHeldBack(const entry_ref& ref)
{
	if (sen::privacy::LookupLevel(ref) == sen::access::kPublic)
		return false;
	std::vector<entry_ref> plugins;
	entry_ref plugin;
	const BString type = TypeOf(ref);
	return !type.IsEmpty() && sen::FindPlugins(sensei::feature::kEnrich, &plugins) == B_OK && PluginFor(plugins, type, SemanticTypeOf(ref, type), &plugin)
		&& !sen::privacy::IsLocalOnly(plugin);
}


/** Asks whether the files that were held back are to be looked up, in a thread of its own; a yes asks for their enrichment again, and says that it is allowed. */
static void
AskThenEnrich(const BMessage& request, const std::vector<entry_ref>& held)
{
	BMessage again(sen::cmd::kEnrichRefs);
	const char* context;
	for (int32 index = 0; request.FindString(sen::key::kContext, index, &context) == B_OK; index++)
		again.AddString(sen::key::kContext, context);
	for (const entry_ref& ref : held)
		again.AddRef("refs", &ref);
	again.AddBool("wipe", request.GetBool("wipe", true));
	again.AddBool(sen::key::kQuiet, request.GetBool(sen::key::kQuiet, false));
	again.AddBool(sen::key::kLookupAllowed, true);
	BMessenger reportTo;
	if (request.FindMessenger(sensei::key::kReplyTo, &reportTo) == B_OK)
		again.AddMessenger(sensei::key::kReplyTo, reportTo);
	const BString question = sen::consent::Question(held);
	std::thread([again, question]() {
		if (sen::consent::Ask(question)) {
			BMessage send(again);
			BMessenger(be_app).SendMessage(&send);
		}
	}).detach();
}


status_t
Handle(const BMessage& request, BString* detail, RelationHandler* relations, BMessage* handled)
{
	if (relations != NULL)
		sRelations = relations;
	std::vector<entry_ref> plugins;
	status_t result = sen::FindPlugins(sensei::feature::kEnrich, &plugins);
	if (result != B_OK) {
		spdlog::error("enrich: could not look for the plugins: {}", strerror(result));
		*detail = "couldn't search for plugins";
		return result;
	}

	const bool wipe = request.GetBool("wipe", true);
	const bool automatic = request.GetBool("auto", false);
	const bool quiet = request.GetBool(sen::key::kQuiet, false);
	const bool allowed = request.GetBool(sen::key::kLookupAllowed, false);
	// restricted and private files for a plugin that looks things up: not without a yes of the user
	std::vector<entry_ref> held;
	BMessenger reportTo;
	request.FindMessenger(sensei::key::kReplyTo, &reportTo);

	// one job for each plugin, with all of its files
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

		if (!allowed && !sen::privacy::IsLocalOnly(plugin) && sen::privacy::LookupLevel(ref) != sen::access::kPublic) {
			spdlog::info("enrich: '{}' is restricted or private: not looked up without a yes", ref.name);
			held.push_back(ref);
			continue;
		}

		BMessage* job = NULL;
		for (BMessage& each : jobs) {
			entry_ref of;
			if (each.FindRef("plugin", &of) == B_OK && of == plugin)
				job = &each;
		}
		if (job == NULL) {
			jobs.push_back(BMessage(kEnrichJob));
			job = &jobs.back();
			job->AddRef("plugin", &plugin);
			job->AddBool("wipe", wipe);
			job->AddBool("auto", automatic);
			job->AddBool("quiet", quiet);
			job->AddBool(sen::key::kLookupAllowed, allowed);
			if (reportTo.IsValid())
				job->AddMessenger(sensei::key::kReplyTo, reportTo);
			const char* context;
			for (int32 index = 0; request.FindString(sen::key::kContext, index, &context) == B_OK; index++)
				job->AddString(sen::key::kContext, context);
		}
		job->AddRef("refs", &ref);
		if (handled != NULL) {
			handled->AddRef("refs", &ref);
			handled->AddRef("plugin", &plugin);
		}
		spdlog::info("enrich: '{}' (type '{}') is for plugin '{}'", ref.name, type.String(), plugin.name);
		started++;
	}

	if (files == 0) {
		*detail = "no file to enrich";
		return B_BAD_VALUE;
	}

	// said once, not a dialog: nothing is held up and nothing stays on the screen
	if (unhandled > 0 && !quiet) {
		BString text;
		if (unhandled == 1 && !unhandledType.IsEmpty())
			text << "No plugin can enrich files of type " << unhandledType << ": " << unhandledNames << ".";
		else
			text << "No plugin can enrich " << unhandledNames << ".";
		BNotification notification(B_INFORMATION_NOTIFICATION);
		notification.SetGroup("SEN");
		notification.SetTitle("No matching plugin");
		notification.SetContent(text.String());
		notification.Send();
	}

	// by hand: one question for all of them, which does not hold up the server; a yes brings them back as a request of their own. By itself nothing is looked up.
	if (!held.empty()) {
		if (!automatic) {
			AskThenEnrich(request, held);
		} else if (!quiet) {
			BString text;
			if (held.size() == 1)
				text << "\"" << held.front().name << "\" is restricted or private, so it isn't looked up online by itself.";
			else
				text << static_cast<int32>(held.size()) << " restricted or private files aren't looked up online by themselves.";
			BNotification notification(B_INFORMATION_NOTIFICATION);
			notification.SetGroup("SEN");
			notification.SetTitle("Not looked up");
			notification.SetContent(text.String());
			notification.Send();
		}
	}

	if (started == 0) {
		if (!held.empty()) {
			*detail = automatic ? "restricted and private files aren't looked up by themselves" : "asking before restricted or private files are looked up";
			return automatic ? B_NOT_ALLOWED : B_OK;
		}
		*detail = "no plugin handles this file type";
		return B_NOT_SUPPORTED;
	}

	// in the queue of the plugin: the server is not held up
	for (BMessage& job : jobs) {
		entry_ref plugin;
		if (job.FindRef("plugin", &plugin) == B_OK)
			QueueFor(plugin)->PostMessage(&job);
	}
	*detail = BString() << started << " file(s) will be enriched";
	return B_OK;
}

}	// namespace enrich
}	// namespace sen
