/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * Lazy relations (a relation type with `SEN:lazy`: the citations of a paper). The plugin of the type works the relation out the first time it is asked for, the server stores the answer:
 * items that are files are relations at once, the others are pending items in the same attribute, which become entities (and relations to them, with the inverse) when the relation is
 * opened as a folder (sen::key::kMaterialisePending) or one item is opened (kRelationsMaterialise). A plugin can also hand items over itself (kRelationsStoreItems). The plugin here is a stub
 * (LazyStub.cpp), started by lazy-relations.sh. Runs against the sen_server under test.
 */

#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <MimeType.h>
#include <Path.h>
#include <string.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include <sen/SenOntoCore.h>

#include "../../src/relations/RelationSets.h"
#include "TestHarness.h"
#include "TestSupport.h"

namespace {

const char* const kLazyType = "relation/x-vnd.sen-labs.relation.test.lazy";
const char* const kLazyAttr = "SEN:REL:test.lazy";
const char* const kSourceFileType = "text/x-vnd.sen-test-paper";
const char* const kStubSignature = "application/x-vnd.sen-plugin.sen-labs.test-lazy-stub";

/** a relation type like Citation: lazy, its items stand for entities, stored in both directions (cites, cited by) */
void
InstallType()
{
	BMimeType type(kLazyType);
	type.Delete();
	type.Install();
	type.SetPreferredApp(kStubSignature);

	BMessage label('SCrd');
	label.AddString(sen::attr::kRelationLabel, "cites");
	BMessage inverse('SCrd');
	inverse.AddString(sen::attr::kRelationLabel, "cited by");
	BMessage config;
	config.AddBool(sen::conf::kLazy, true);
	config.AddString(sen::conf::kMaterialiseAs, "entity/x-vnd.sen-labs.entity.test-work");
	config.AddMessage(sen::conf::kRelation, &label);
	config.AddMessage(sen::conf::kInverse, &inverse);
	config.AddString(sen::conf::kSourceTypes, kSourceFileType);
	config.AddString(sen::conf::kGroup, "Test");

	BPath path;
	find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	path.Append("mime_db");
	path.Append(kLazyType);
	BNode node(path.Path());
	ssize_t size = config.FlattenedSize();
	std::vector<char> buffer(size);
	config.Flatten(buffer.data(), size);
	node.WriteAttr(sen::attr::kRelationConfig, B_MESSAGE_TYPE, 0, buffer.data(), size);
}

void
RemoveType()
{
	BMimeType(kLazyType).Delete();
}

std::set<std::string>
TypesOf(const BMessage& reply)
{
	std::set<std::string> types;
	const char* type;
	for (int32 index = 0; reply.FindString(sen::key::kRelations, index, &type) == B_OK; index++)
		types.insert(type);
	return types;
}

struct Answer {
	BMessage reply;
	/** target name -> its sets */
	std::map<std::string, std::vector<BMessage>> sets;
	std::map<std::string, entry_ref> refs;
	/** key -> name of the pending item */
	std::map<std::string, std::string> pending;
};

Answer
Get(const entry_ref& source, bool materialise = false, bool withPending = true)
{
	Answer answer;
	BMessage message(sen::cmd::kRelationsGet);
	message.AddRef(sen::key::kSourceRef, &source);
	message.AddString(sen::key::kRelationType, kLazyType);
	message.AddBool(sen::key::kIdToRefMap, true);
	if (materialise)
		message.AddBool(sen::key::kMaterialisePending, true);
	if (withPending)
		message.AddBool(sen::key::kResolvePending, true);
	BMessenger server(sen::kServerSignature);
	if (!server.IsValid() || server.SendMessage(&message, &answer.reply, 60000000, 60000000) != B_OK)
		return answer;
	BMessage relations, idToRef;
	answer.reply.FindMessage(sen::key::kRelations, &relations);
	answer.reply.FindMessage(sen::key::kIdToRefMap, &idToRef);
	char* id;
	type_code code;
	int32 count;
	for (int32 index = 0; relations.GetInfo(B_MESSAGE_TYPE, index, &id, &code, &count) == B_OK; index++) {
		entry_ref ref;
		if (idToRef.FindRef(id, &ref) != B_OK)
			continue;
		answer.refs[ref.name] = ref;
		for (int32 set = 0; set < count; set++) {
			BMessage properties;
			if (relations.FindMessage(id, set, &properties) == B_OK)
				answer.sets[ref.name].push_back(properties);
		}
	}
	BMessage item;
	for (int32 index = 0; answer.reply.FindMessage(sen::key::kPendingItems, index, &item) == B_OK; index++)
		answer.pending[item.GetString(sen::key::kItemId, "")] = item.GetString(sensei::key::kName, "");
	return answer;
}

/** how many lines a file of the stub has (how often it was asked) */
int
Lines(const Fixture& f, const char* name)
{
	BFile file((BString(f.dir) << "/" << name).String(), B_READ_ONLY);
	off_t size = 0;
	if (file.InitCheck() != B_OK || file.GetSize(&size) != B_OK)
		return 0;
	std::string text(size, '\0');
	file.Read(text.data(), size);
	int lines = 0;
	for (char c : text)
		lines += c == '\n';
	return lines;
}

entry_ref
RefOf(const Fixture& f, const char* name)
{
	entry_ref ref;
	get_ref_for_path((BString(f.dir) << "/" << name).String(), &ref);
	return ref;
}

}	// namespace


// ---- tests

TEST(ALazyRelationIsOfferedBeforeItIsWorkedOut)
{
	InstallType();
	Fixture f("lazy-offered", 0);
	entry_ref paper = f.Create("paper", kSourceFileType);
	entry_ref other = f.Create("other", "text/plain");
	CHECK(TypesOf(Send(sen::cmd::kRelationsGetAll, &paper, NULL)).count(kLazyType) == 1);
	CHECK(TypesOf(Send(sen::cmd::kRelationsGetAll, &other, NULL)).count(kLazyType) == 0);
	// (offering it asks nobody, and stores nothing)
	CHECK_EQ(Lines(f, "resolved"), 0);
	CHECK(!HasAttr(paper, kLazyAttr));
	RemoveType();
}

TEST(TheFirstGetAsksThePluginAndStoresTheAnswer)
{
	InstallType();
	Fixture f("lazy-first", 0);
	entry_ref paper = f.Create("paper", kSourceFileType);
	entry_ref cited = f.Create("cited-1", "text/plain");

	Answer answer = Get(paper);
	CHECK_EQ(Lines(f, "resolved"), 1);
	// the file that the plugin found is a target, with the properties of the item and who made it
	CHECK_EQ(answer.sets["cited-1"].size(), (size_t) 1);
	if (!answer.sets["cited-1"].empty()) {
		CHECK_EQ(answer.sets["cited-1"][0].GetInt32("schema:pageStart", 0), 12);
		CHECK(!answer.sets["cited-1"][0].HasString(sen::key::kItemId));
		CHECK_STR(answer.sets["cited-1"][0].GetString(sen::onto::core::attr::kRelProvenance, ""), kStubSignature);
	}
	// the items that are no files are pending: one for each key, with the name for the menu
	CHECK_EQ(answer.pending.size(), (size_t) 2);
	CHECK_STR(answer.pending["doi:10.1/a"], "Author 2020, Work A");
	CHECK_STR(answer.pending["arxiv:2101.0001"], "Author 2020, Work B");
	// ... and not in the relations, which have the targets only
	BMessage relations;
	answer.reply.FindMessage(sen::key::kRelations, &relations);
	CHECK_EQ(relations.CountNames(B_MESSAGE_TYPE), 1);
	CHECK(!relations.HasMessage("doi:10.1/a"));
	CHECK_EQ(answer.reply.GetInt32("count", -1), 1);
	// a resolve that does not ask for them does not answer them
	CHECK_EQ(Get(paper, false, false).pending.size(), (size_t) 0);

	// stored at the paper like any relation: a field for the target, one for each pending key (named by it, its sets marked), when it was worked out; the inverse at the cited file
	BMessage stored = Stored(paper, kLazyType);
	CHECK_EQ(stored.CountNames(B_MESSAGE_TYPE), 3);
	CHECK_EQ(stored.CountNames(B_MESSAGE_TYPE) - (int32) sen::relation::CountTargets(stored), 2);
	CHECK_EQ(sen::relation::CountSets(stored, "doi:10.1/a"), 2);
	CHECK_EQ(sen::relation::CountSets(stored, "arxiv:2101.0001"), 1);
	CHECK(sen::relation::IsPending(stored, "doi:10.1/a"));
	CHECK(stored.HasData(sen::key::kResolvedAt, B_TIME_TYPE));
	CHECK_EQ(Sets(cited, kLazyType, IdOf(paper)), 1);
	CHECK(List(paper, "SEN:TO").size() == 1);

	// asked again: what is stored is read, the plugin is not asked
	Answer again = Get(paper);
	CHECK_EQ(Lines(f, "resolved"), 1);
	CHECK_EQ(again.pending.size(), (size_t) 2);
	CHECK_EQ(again.sets["cited-1"].size(), (size_t) 1);
	RemoveType();
}

TEST(OneItemBecomesAnEntityWhenItIsOpened)
{
	InstallType();
	Fixture f("lazy-one", 0);
	entry_ref paper = f.Create("paper", kSourceFileType);
	Get(paper);

	BMessage item;
	item.AddString(sen::key::kItemId, "arxiv:2101.0001");
	BMessage reply = Send(sen::cmd::kRelationsMaterialise, &paper, kLazyType, NULL, &item);
	BMessage target;
	entry_ref made;
	CHECK(reply.FindMessage(sensei::key::kTargets, &target) == B_OK && target.FindRef(sen::key::kTargetRef, &made) == B_OK);
	CHECK_STR(made.name != NULL ? made.name : "", "arxiv:2101.0001");
	CHECK_STR(target.GetString(sen::key::kItemId, ""), "arxiv:2101.0001");
	CHECK(!std::string(target.GetString(sen::key::kTargetId, "")).empty());

	Answer answer = Get(paper);
	CHECK_EQ(answer.pending.size(), (size_t) 1);
	CHECK(answer.pending.count("doi:10.1/a") == 1);
	CHECK_EQ(answer.sets["arxiv:2101.0001"].size(), (size_t) 1);
	if (!answer.sets["arxiv:2101.0001"].empty()) {
		// the properties of the item, without its key and its name
		CHECK_EQ(answer.sets["arxiv:2101.0001"][0].GetInt32("schema:pageStart", 0), 3);
		CHECK(!answer.sets["arxiv:2101.0001"][0].HasString(sensei::key::kName));
	}
	// the inverse: the entity is cited by the paper
	CHECK_EQ(Sets(made, kLazyType, IdOf(paper)), 1);
	CHECK_EQ(Lines(f, "materialised"), 1);
	RemoveType();
}

TEST(AFolderMakesEveryPendingItemAnEntity)
{
	InstallType();
	Fixture f("lazy-folder", 0);
	entry_ref paper = f.Create("paper", kSourceFileType);
	f.Create("cited-1", "text/plain");
	Get(paper);

	Answer answer = Get(paper, true);
	CHECK_EQ(answer.pending.size(), (size_t) 0);
	CHECK_EQ(answer.refs.size(), (size_t) 3);
	// two places that cite one work: two sets of one relation, pages 46 and 50
	CHECK_EQ(answer.sets["doi:10.1_a"].size(), (size_t) 2);
	std::set<int32> pages;
	for (const BMessage& set : answer.sets["doi:10.1_a"])
		pages.insert(set.GetInt32("schema:pageStart", 0));
	CHECK(pages == std::set<int32>({46, 50}));
	CHECK_EQ(Sets(RefOf(f, "made/doi:10.1_a"), kLazyType, IdOf(paper)), 2);
	// the plugin was asked once, for both works
	CHECK_EQ(Lines(f, "materialised"), 1);
	CHECK(List(paper, "SEN:TO").size() == 3);
	BMessage stored = Stored(paper, kLazyType);
	CHECK_EQ(stored.CountNames(B_MESSAGE_TYPE), 3);
	CHECK_EQ(sen::relation::CountPending(stored), 0);
	CHECK(stored.HasData(sen::key::kResolvedAt, B_TIME_TYPE));

	// a folder opened again has nothing more to make
	Get(paper, true);
	CHECK_EQ(Lines(f, "materialised"), 1);
	CHECK_EQ(Lines(f, "resolved"), 1);
	RemoveType();
}

TEST(NothingFoundIsRememberedAndNotOffered)
{
	InstallType();
	Fixture f("lazy-nothing", 0);
	entry_ref paper = f.Create("paper", kSourceFileType);
	f.Create("notfound", "text/plain");

	Answer answer = Get(paper);
	CHECK_EQ(answer.refs.size(), (size_t) 0);
	CHECK_EQ(answer.pending.size(), (size_t) 0);
	CHECK(Stored(paper, kLazyType).HasData(sen::key::kResolvedAt, B_TIME_TYPE));
	Get(paper);
	CHECK_EQ(Lines(f, "resolved"), 1);
	CHECK(TypesOf(Send(sen::cmd::kRelationsGetAll, &paper, NULL)).count(kLazyType) == 0);
	RemoveType();
}

TEST(APluginCanHandOverItems)
{
	InstallType();
	Fixture f("lazy-store", 0);
	entry_ref paper = f.Create("paper", kSourceFileType);
	entry_ref local = f.Create("local-work", "text/plain");

	BMessage store(sen::cmd::kRelationsStoreItems);
	store.AddRef(sen::key::kSourceRef, &paper);
	store.AddString(sen::key::kRelationType, kLazyType);
	BMessage found;
	found.AddRef(sen::key::kTargetRef, &local);
	found.AddString(sen::key::kItemId, "doi:10.3/local");
	BMessage first;
	first.AddString(sen::key::kItemId, "doi:10.2/b");
	first.AddString(sensei::key::kName, "first name");
	store.AddMessage(sensei::key::kTargets, &found);
	store.AddMessage(sensei::key::kTargets, &first);
	BMessage reply;
	CHECK(BMessenger(sen::kServerSignature).SendMessage(&store, &reply, 10000000, 10000000) == B_OK);
	CHECK_EQ(reply.GetInt32(sen::key::kResult, -1), (int32) B_OK);
	CHECK_EQ(reply.GetInt32(sen::key::kCount, -1), 2);
	CHECK_EQ(Sets(local, kLazyType, IdOf(paper)), 1);

	// the same key again replaces the pending item
	BMessage store2(sen::cmd::kRelationsStoreItems);
	store2.AddRef(sen::key::kSourceRef, &paper);
	store2.AddString(sen::key::kRelationType, kLazyType);
	BMessage second;
	second.AddString(sen::key::kItemId, "doi:10.2/b");
	second.AddString(sensei::key::kName, "second name");
	store2.AddMessage(sensei::key::kTargets, &second);
	CHECK(BMessenger(sen::kServerSignature).SendMessage(&store2, &reply, 10000000, 10000000) == B_OK);

	// stored by the plugin: the relation counts as worked out, the plugin of the type is not asked
	Answer answer = Get(paper);
	CHECK_EQ(Lines(f, "resolved"), 0);
	CHECK_EQ(answer.pending.size(), (size_t) 1);
	CHECK_STR(answer.pending["doi:10.2/b"], "second name");
	CHECK_EQ(answer.sets["local-work"].size(), (size_t) 1);
	RemoveType();
}

TEST(PendingItemsStayWhenTheLastTargetIsRemoved)
{
	InstallType();
	Fixture f("lazy-remove", 0);
	entry_ref paper = f.Create("paper", kSourceFileType);
	entry_ref cited = f.Create("cited-1", "text/plain");
	Get(paper);

	BMessage remove(sen::cmd::kRelationRemove);
	remove.AddRef(sen::key::kSourceRef, &paper);
	remove.AddString(sen::key::kRelationType, kLazyType);
	remove.AddRef(sen::key::kTargetRef, &cited);
	BMessage reply;
	CHECK(BMessenger(sen::kServerSignature).SendMessage(&remove, &reply, 10000000, 10000000) == B_OK);
	CHECK_EQ(reply.GetInt32(sen::key::kResult, -1), (int32) B_OK);

	Answer answer = Get(paper);
	CHECK_EQ(answer.refs.size(), (size_t) 0);
	CHECK_EQ(answer.pending.size(), (size_t) 2);
	CHECK_EQ(Lines(f, "resolved"), 1);
	RemoveType();
}

TEST(ADeletedTargetIsOfferedAgain)
{
	InstallType();
	Fixture f("lazy-deleted", 0);
	entry_ref paper = f.Create("paper", kSourceFileType);
	f.Create("cited-1", "text/plain");
	Get(paper);
	Get(paper, true);
	CHECK_EQ(Lines(f, "resolved"), 1);

	// the entity of one work is deleted for good: its references go, as when the Trash is emptied
	entry_ref made = RefOf(f, "made/arxiv:2101.0001");
	const BString id(IdOf(made).c_str());
	CHECK_EQ(BEntry(&made).Remove(), B_OK);
	BMessage gone(sen::cmd::kRelationsRemoveReferences);
	gone.AddString(sen::attr::kId, id);
	gone.AddRef(sen::key::kSourceRef, &made);
	BMessage reply;
	CHECK(BMessenger(sen::kServerSignature).SendMessage(&gone, &reply, 10000000, 10000000) == B_OK);
	CHECK_EQ(reply.GetInt32(sen::key::kCount, -1), 1);
	CHECK(!Stored(paper, kLazyType).HasData(sen::key::kResolvedAt, B_TIME_TYPE));
	CHECK(TypesOf(Send(sen::cmd::kRelationsGetAll, &paper, NULL)).count(kLazyType) == 1);

	// worked out again: the work is offered again; the others, which are there, are neither offered nor stored a second time
	// (the stub does not find the entity of work A, which it made, as a plugin does not find a cited work without a DOI)
	Answer answer = Get(paper);
	CHECK_EQ(Lines(f, "resolved"), 2);
	CHECK_EQ(answer.pending.size(), (size_t) 1);
	CHECK(answer.pending.count("arxiv:2101.0001") == 1);
	CHECK_EQ(answer.sets["cited-1"].size(), (size_t) 1);
	CHECK_EQ(answer.sets["doi:10.1_a"].size(), (size_t) 2);

	// ... and becomes an entity and a relation again
	Answer again = Get(paper, true);
	CHECK_EQ(again.pending.size(), (size_t) 0);
	CHECK_EQ(again.refs.size(), (size_t) 3);
	CHECK_EQ(again.sets["arxiv:2101.0001"].size(), (size_t) 1);
	RemoveType();
}

int
main()
{
	system((BString("mkdir -p '") << TestDir() << "'").String());
	for (auto& testCase : testing::Cases()) {
		int before = testing::Failures();
		testCase.body();
		printf("%s %s\n", testing::Failures() == before ? "ok  " : "FAIL", testCase.name);
	}
	system((BString("rm -rf '") << TestDir() << "'").String());
	printf("%d test(s), %d failure(s)\n", (int) testing::Cases().size(), testing::Failures());
	return testing::Failures() == 0 ? 0 : 1;
}
