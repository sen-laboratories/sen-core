/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * The relation Citation of a PDF, worked out by Paperboy (the lazy relation of the papers ontology): the server asks the plugin the first time the citations are asked for, stores the answer;
 * cited works that are files on this computer are relations at once, the others pending items; opening the relation as a folder makes References of them. The PDF (PDF) is a paper with a
 * reference list in the style of the ACM, with a pinpoint in the text ({Subramahmian, p46ff}); started by paperboy-citations.sh against the sen_server under test and the build of Paperboy
 * (PAPERBOY), with the papers ontology installed from the source tree.
 */

#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <NodeInfo.h>
#include <Path.h>
#include <string.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include <sen/SenOntoCore.h>
#include <sen/Sensei.h>

#include "../../src/relations/RelationSets.h"

#include "TestHarness.h"
#include "TestSupport.h"

namespace {

const char* const kCitation = "relation/x-vnd.sen-labs.relation.citation";
const char* const kReferenceType = "entity/x-vnd.sen-labs.entity.reference";
const char* const kVaswaniDoi = "10.5555/3295222.3295349";

struct Answer {
	BMessage reply;
	std::map<std::string, std::vector<BMessage>> sets;		///< target name -> its sets
	std::map<std::string, entry_ref> refs;
	std::map<std::string, std::string> pending;				///< key -> name
};

Answer
Get(const entry_ref& source, bool materialise = false)
{
	Answer answer;
	BMessage message(sen::cmd::kRelationsGet);
	message.AddRef(sen::key::kSourceRef, &source);
	message.AddString(sen::key::kRelationType, kCitation);
	message.AddBool(sen::key::kIdToRefMap, true);
	message.AddBool(sen::key::kResolvePending, true);
	if (materialise)
		message.AddBool(sen::key::kMaterialisePending, true);
	BMessenger server(sen::kServerSignature);
	if (!server.IsValid() || server.SendMessage(&message, &answer.reply, 120000000, 120000000) != B_OK)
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

/** the key of the pending item whose name has the text, "" if there is none */
std::string
KeyNamed(const Answer& answer, const char* text)
{
	for (const auto& each : answer.pending) {
		if (each.second.find(text) != std::string::npos)
			return each.first;
	}
	return "";
}

/** the paper (a copy of the PDF) and a Reference of the first cited work in the folder of the test */
struct Paper {
	Fixture folder;
	entry_ref paper;
	entry_ref vaswani;

	Paper(const char* name)
		:
		folder(name, 0)
	{
		const char* pdf = getenv("PDF");
		BString command("cp '");
		command << (pdf != NULL ? pdf : "/Develop/test/citations/refs-acm-de.pdf") << "' '" << folder.dir << "/paper.pdf'";
		system(command.String());
		get_ref_for_path((BString(folder.dir) << "/paper.pdf").String(), &paper);
		// (the type of a PDF: a copy keeps no attributes)
		BNode node(&paper);
		BNodeInfo(&node).SetType("application/pdf");
		vaswani = folder.Create("Vaswani 2017", kReferenceType);
		BNode work(&vaswani);
		BString doi(kVaswaniDoi);
		work.WriteAttrString("dc:identifier", &doi);
	}
};

}	// namespace


TEST(PaperboyWorksOutTheCitationsOfAPdfAndTheServerStoresThem)
{
	Paper p("paperboy-citations");
	Answer answer = Get(p.paper);

	// the work that is a file on this computer is a target, with the place that cites it
	CHECK_EQ(answer.sets["Vaswani 2017"].size(), (size_t) 1);
	// the others are pending items, one for each work, named for the menus
	CHECK_EQ(answer.pending.size(), (size_t) 3);
	const std::string subra = KeyNamed(answer, "Subramahmian");
	CHECK(!subra.empty());
	CHECK(!KeyNamed(answer, "Kaiser").empty() && !KeyNamed(answer, "Nowak").empty());

	// stored at the paper: the pinpoint of {Subramahmian, p46ff} (no end page), the marker, the year, and what the Reference is made from
	BMessage stored = Stored(p.paper, kCitation);
	CHECK(sen::relation::IsPending(stored, subra.c_str()));
	BMessage set;
	CHECK(stored.FindMessage(subra.c_str(), 0, &set) == B_OK);
	CHECK_EQ(set.GetInt32("schema:pageStart", 0), 46);
	CHECK(!set.HasInt32("schema:pageEnd"));
	CHECK_STR(set.GetString("SEN:REL:marker", ""), "Subramahmian");
	CHECK_EQ(set.GetInt32("SEN:REL:year", 0), 2015);
	CHECK(std::string(set.GetString("dc:title", "")).find("Subramahmian") != std::string::npos);
	CHECK(stored.HasData(sen::key::kResolvedAt, B_TIME_TYPE));
	// the pages of "(Nowak 2018, S. 12 f.)": a page and the one that follows
	const std::string nowak = KeyNamed(answer, "Nowak");
	BMessage nowakSet;
	CHECK(stored.FindMessage(nowak.c_str(), 0, &nowakSet) == B_OK);
	CHECK(nowakSet.GetInt32("schema:pageStart", 0) == 12 && nowakSet.GetInt32("schema:pageEnd", 0) == 13);

	// the inverse at the Reference that was a file
	CHECK_EQ(Sets(p.vaswani, kCitation, IdOf(p.paper)), 1);

	// asked again: what is stored is read, the same answer, nothing added
	Answer again = Get(p.paper);
	CHECK_EQ(again.pending.size(), (size_t) 3);
	CHECK_EQ(again.sets["Vaswani 2017"].size(), (size_t) 1);
}

TEST(PendingCitationsBecomeReferencesWhenTheRelationIsOpenedAsAFolder)
{
	Paper p("paperboy-references");
	Get(p.paper);
	Answer answer = Get(p.paper, true);

	CHECK_EQ(answer.pending.size(), (size_t) 0);
	// the three works are References now, with what the list says of them
	CHECK_EQ(answer.sets.size(), (size_t) 4);
	CHECK(answer.refs.count("Subramahmian's book on things") == 1);
	if (answer.refs.count("Subramahmian's book on things") == 1) {
		const entry_ref made = answer.refs["Subramahmian's book on things"];
		BNode node(&made);
		BString value;
		CHECK(node.ReadAttrString("dc:title", &value) == B_OK && value == "Subramahmian's book on things");
		CHECK(node.ReadAttrString("dc:creator", &value) == B_OK && value == "Subramahmian");
		CHECK(node.ReadAttrString("dcterms:bibliographicCitation", &value) == B_OK && value.FindFirst("Ravi Subramahmian") >= 0);
		time_t date = 0;
		CHECK(node.ReadAttr("dc:date", B_TIME_TYPE, 0, &date, sizeof(date)) == (ssize_t) sizeof(date));
		char type[B_MIME_TYPE_LENGTH];
		type[0] = '\0';
		BNodeInfo(&node).GetType(type);
		CHECK_STR(type, kReferenceType);
		// the relation of the paper to it keeps the pinpoint, the inverse is at the Reference
		CHECK_EQ(answer.sets["Subramahmian's book on things"].size(), (size_t) 1);
		CHECK_EQ(answer.sets["Subramahmian's book on things"][0].GetInt32("schema:pageStart", 0), 46);
		CHECK_EQ(Sets(made, kCitation, IdOf(p.paper)), 1);
	}
	// nothing is made twice
	Answer once_more = Get(p.paper, true);
	CHECK_EQ(once_more.sets.size(), (size_t) 4);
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
