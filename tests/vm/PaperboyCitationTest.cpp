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
#include <Entry.h>
#include <FindDirectory.h>
#include <NodeInfo.h>
#include <Path.h>
#include <Query.h>
#include <Volume.h>
#include <VolumeRoster.h>
#include <string.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include <sen/SenContexts.h>
#include <sen/SenOntoCore.h>
#include <sen/Sensei.h>

#include "../../src/relations/RelationSets.h"

#include "TestHarness.h"
#include "TestSupport.h"

namespace {

const char* const kCitation = "relation/x-vnd.sen-labs.relation.citation";
const char* const kTopicClass = "classification/x-vnd.sen-labs.entity.topic";
const char* const kLabelClass = "classification/x-vnd.sen-labs.entity.label";
const char* const kReferenceType = "entity/x-vnd.sen-labs.entity.reference";
const char* const kVaswaniDoi = "10.5555/3295222.3295349";

struct Answer {
	BMessage reply;
	std::map<std::string, std::vector<BMessage>> sets;		///< target name -> its sets
	std::map<std::string, entry_ref> refs;
	std::map<std::string, std::string> pending;				///< key -> name
};

Answer
Get(const entry_ref& source, bool materialise = false, const char* type = kCitation)
{
	Answer answer;
	BMessage message(sen::cmd::kRelationsGet);
	message.AddRef(sen::key::kSourceRef, &source);
	message.AddString(sen::key::kRelationType, type);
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

/** the classification entities of a type in the current context (where Paperboy makes them), by their names */
std::map<std::string, entry_ref>
Classifications(const char* type)
{
	std::map<std::string, entry_ref> found;
	BMessage find(sen::cmd::kClassificationFind), reply;
	find.AddString(sen::key::kType, type);
	std::vector<std::string> contexts;
	std::string current;
	sen::contexts::List(&contexts, &current);
	find.AddString(sen::key::kContext, current.c_str());
	if (BMessenger(sen::kServerSignature).SendMessage(&find, &reply, 20000000, 20000000) != B_OK)
		return found;
	entry_ref ref;
	for (int32 index = 0; reply.FindRef("refs", index, &ref) == B_OK; index++)
		found[ref.name] = ref;
	return found;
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

/**
 * The setting title_match of Paperboy for the length of a test (the plugin reads its settings at every request): with it a cited work that gives no id is a file on this computer if one has its title, which
 * the Reference files that are in the Library of the VM do (they were made from the very PDF of these tests); the tests that need pending items switch it off. The file is brought back.
 */
struct TitleMatch {
	BString path;
	BString before;
	bool existed;

	explicit TitleMatch(bool on)
		:
		existed(false)
	{
		BPath settings;
		if (find_directory(B_USER_SETTINGS_DIRECTORY, &settings, true) != B_OK)
			return;
		settings.Append("sen");
		create_directory(settings.Path(), 0755);
		settings.Append("paperboy.settings");
		path = settings.Path();
		BFile file(path.String(), B_READ_ONLY);
		off_t size = 0;
		if (file.InitCheck() == B_OK && file.GetSize(&size) == B_OK) {
			existed = true;
			char* buffer = new char[size + 1];
			ssize_t read = file.Read(buffer, size);
			buffer[read > 0 ? read : 0] = '\0';
			before = buffer;
			delete[] buffer;
		}
		BString text(before);
		text << "\ntitle_match = " << (on ? "yes" : "no") << "\n";
		BFile out(path.String(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
		out.Write(text.String(), text.Length());
	}

	~TitleMatch()
	{
		if (path.IsEmpty())
			return;
		if (!existed) {
			BEntry(path.String()).Remove();
			return;
		}
		BFile out(path.String(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
		out.Write(before.String(), before.Length());
	}
};

}	// namespace


TEST(PaperboyWorksOutTheCitationsOfAPdfAndTheServerStoresThem)
{
	TitleMatch noTitles(false);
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
	TitleMatch noTitles(false);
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

namespace {

const char* const kPublication = "relation/x-vnd.sen-labs.relation.example-of-work";

/** the Reference files (the type is checked) that have the DOI, on every volume */
std::vector<entry_ref>
ReferencesWithDoi(const std::string& doi)
{
	std::vector<entry_ref> found;
	BVolumeRoster roster;
	BVolume volume;
	while (roster.GetNextVolume(&volume) == B_OK) {
		if (!volume.KnowsQuery())
			continue;
		BQuery query;
		BString predicate("dc:identifier==\"");
		predicate << doi.c_str() << "\"";
		if (query.SetVolume(&volume) != B_OK || query.SetPredicate(predicate.String()) != B_OK || query.Fetch() != B_OK)
			continue;
		entry_ref hit;
		while (query.GetNextRef(&hit) == B_OK) {
			BNode node(&hit);
			char type[B_MIME_TYPE_LENGTH];
			type[0] = '\0';
			BNodeInfo(&node).GetType(type);
			if (strcmp(type, kReferenceType) == 0)
				found.push_back(hit);
		}
	}
	return found;
}

/** what a test makes of the classification (the topics and labels of the papers that it enriches) goes again when it ends; what was there stays */
struct ClassificationGuard {
	std::map<std::string, entry_ref> topics, labels;

	ClassificationGuard()
		:
		topics(Classifications(kTopicClass)),
		labels(Classifications(kLabelClass))
	{
	}

	~ClassificationGuard()
	{
		for (const auto& each : Classifications(kTopicClass)) {
			if (topics.count(each.first) == 0)
				BEntry(&each.second).Remove();
		}
		for (const auto& each : Classifications(kLabelClass)) {
			if (labels.count(each.first) == 0)
				BEntry(&each.second).Remove();
		}
	}
};

}	// namespace


/**
 * Enriching a paper makes its Reference and relates the file to it (Publication); the citations of the Reference are read from the publication. Needs the network (OpenAlex) and a PDF of a paper that
 * has a DOI (PAPER_PDF, default /Develop/test/citations/p3.pdf): without them the test says so and passes.
 */
TEST(EnrichingAPaperMakesItsReferenceAndTheCitationsAreAskedAtTheReference)
{
	ClassificationGuard classification;
	const char* source = getenv("PAPER_PDF");
	if (source == NULL)
		source = "/Develop/test/citations/p3.pdf";
	const char* plugin = getenv("PAPERBOY");
	if (!BEntry(source).Exists() || plugin == NULL) {
		printf("     (skipped: no PDF of a paper with a DOI)\n");
		return;
	}

	Fixture folder("paperboy-enrich", 0);
	BString command("cp '");
	command << source << "' '" << folder.dir << "/paper.pdf'";
	system(command.String());
	entry_ref paper;
	get_ref_for_path((BString(folder.dir) << "/paper.pdf").String(), &paper);
	BNode paperNode(&paper);
	BNodeInfo(&paperNode).SetType("application/pdf");

	command = BString("'");
	command << plugin << "' --enrich --no-rename --auto '" << folder.dir << "/paper.pdf' > /tmp/paperboy-enrich.out 2>&1";
	system(command.String());

	BString doi;
	if (paperNode.ReadAttrString("dc:identifier", &doi) != B_OK || doi.IsEmpty()) {
		printf("     (skipped: the paper was not enriched, no network? see /tmp/paperboy-enrich.out)\n");
		return;
	}
	std::vector<entry_ref> works = ReferencesWithDoi(doi.String());
	CHECK_EQ(works.size(), (size_t) 1);
	if (works.size() != 1)
		return;
	const entry_ref work = works.front();

	BNode workNode(&work);
	BString value;
	CHECK(workNode.ReadAttrString("dc:title", &value) == B_OK && !value.IsEmpty());
	// the paper is a publication of the work; the inverse is at the work
	BMessage reply;
	BMessage get(sen::cmd::kRelationsGet);
	get.AddRef(sen::key::kSourceRef, &paper);
	get.AddString(sen::key::kRelationType, kPublication);
	BMessenger server(sen::kServerSignature);
	CHECK(server.SendMessage(&get, &reply, 30000000, 30000000) == B_OK);
	CHECK_EQ(Sets(paper, kPublication, IdOf(work)), 1);
	CHECK_EQ(Sets(work, kPublication, IdOf(paper)), 1);

	// the citations are asked at the work: they are read from the file that publishes it
	Answer answer = Get(work);
	CHECK(answer.sets.size() + answer.pending.size() > 0);

	// the institutions that the paper comes from are related to the work, not to the file (if it has any)
	const char* const kSourceInstitution = "relation/x-vnd.sen-labs.relation.source-institution";
	Answer ofWork = Get(work, false, kSourceInstitution);
	Answer ofPaper = Get(paper, false, kSourceInstitution);
	printf("     (source institutions: %d at the work, %d at the file)\n", (int) ofWork.refs.size(), (int) ofPaper.refs.size());
	CHECK_EQ(ofPaper.refs.size(), (size_t) 0);

	// the authors are the authors of the work, and of the file too (a publication of it): one step from the PDF to the people
	const char* const kAuthorship = "relation/x-vnd.sen-labs.relation.authorship";
	Answer authorsOfWork = Get(work, false, kAuthorship);
	Answer authorsOfPaper = Get(paper, false, kAuthorship);
	printf("     (authors: %d at the work, %d at the file)\n", (int) authorsOfWork.refs.size(), (int) authorsOfPaper.refs.size());
	CHECK(authorsOfWork.refs.size() > 0);
	CHECK_EQ(authorsOfWork.refs.size(), authorsOfPaper.refs.size());

	// enriching again finds the work, it is not made twice
	system(command.String());
	CHECK_EQ(ReferencesWithDoi(doi.String()).size(), (size_t) 1);

	BEntry(&work).Remove();
}

/**
 * Three papers of arXiv that cite each other (the Transformer, BERT, GPT-3; PDFs in /Develop/test/citations/arxiv, free to read: they are not in the source tree), enriched one after the other.
 * Each makes its Reference once; the list of BERT names the Transformer by title and year only (no id), the one of GPT-3 names BERT by its arXiv id: both resolve to the Reference that is
 * there already, with no second Reference made. Needs the network (OpenAlex, arXiv) and the PDFs: without them the test says so and passes.
 */
TEST(ArxivPapersThatCiteEachOtherAreRelatedThroughTheirReferences)
{
	const char* const names[] = {"1706.03762", "1810.04805", "2005.14165"};
	const char* plugin = getenv("PAPERBOY");
	bool present = plugin != NULL;
	for (const char* name : names)
		present = present && BEntry((BString("/Develop/test/citations/arxiv/") << name << ".pdf").String()).Exists();
	if (!present) {
		printf("     (skipped: no PDFs of the arXiv papers in /Develop/test/citations/arxiv)\n");
		return;
	}

	TitleMatch titles(true);
	ClassificationGuard classification;
	Fixture folder("paperboy-arxiv", 0);
	entry_ref papers[3];
	std::vector<entry_ref> works(3);
	for (int i = 0; i < 3; i++) {
		BString command("cp '/Develop/test/citations/arxiv/");
		command << names[i] << ".pdf' '" << folder.dir << "/" << names[i] << ".pdf'";
		system(command.String());
		get_ref_for_path((BString(folder.dir) << "/" << names[i] << ".pdf").String(), &papers[i]);
		BNode node(&papers[i]);
		BNodeInfo(&node).SetType("application/pdf");

		command = BString("'");
		command << plugin << "' --enrich --no-rename --auto '" << folder.dir << "/" << names[i] << ".pdf' > /tmp/paperboy-arxiv-" << names[i] << ".out 2>&1";
		system(command.String());
	}

	std::vector<std::string> dois;
	for (int i = 0; i < 3; i++) {
		BNode node(&papers[i]);
		BString doi;
		if (node.ReadAttrString("dc:identifier", &doi) != B_OK || doi.IsEmpty()) {
			printf("     (skipped: %s was not enriched, no network? see /tmp/paperboy-arxiv-%s.out)\n", names[i], names[i]);
			return;
		}
		std::vector<entry_ref> found = ReferencesWithDoi(doi.String());
		CHECK_EQ(found.size(), (size_t) 1);
		if (found.size() != 1)
			return;
		works[i] = found.front();
		dois.push_back(doi.String());
		CHECK_EQ(Sets(papers[i], kPublication, IdOf(works[i])), 1);
	}

	// the classification and the keywords of each paper are Topic and Label entities, that the paper and its Reference are associated with
	const std::map<std::string, entry_ref> topics = Classifications(kTopicClass), labels = Classifications(kLabelClass);
	CHECK(!topics.empty());
	for (int i = 0; i < 3; i++) {
		BNode node(&papers[i]);
		BString subject;
		node.ReadAttrString("dc:subject", &subject);
		CHECK(!subject.IsEmpty());
		for (int which = 0; which < 2; which++) {
			const entry_ref& holder = which == 0 ? papers[i] : works[i];
			int32 topicCount = 0, labelCount = 0;
			Answer classified = Get(holder, false, kAssociation);
			for (const auto& each : classified.refs) {
				topicCount += topics.count(each.first) != 0 && topics.at(each.first) == each.second;
				labelCount += labels.count(each.first) != 0 && labels.at(each.first) == each.second;
			}
			printf("     (%s%s: %d topics, %d labels)\n", names[i], which == 0 ? "" : " work", (int) topicCount, (int) labelCount);
			CHECK(topicCount > 0);
		}
	}

	// BERT cites the Transformer, GPT-3 cites both: the relations lead to the Reference of the work (the Reference is taken before its file)
	Answer bert = Get(papers[1]);
	printf("     (BERT: %d works on this computer, %d pending)\n", (int) bert.refs.size(), (int) bert.pending.size());
	CHECK(bert.refs.size() + bert.pending.size() >= 40);
	CHECK(Sets(papers[1], kCitation, IdOf(works[0])) >= 1);
	Answer gpt = Get(papers[2]);
	printf("     (GPT-3: %d works on this computer, %d pending)\n", (int) gpt.refs.size(), (int) gpt.pending.size());
	CHECK(Sets(papers[2], kCitation, IdOf(works[0])) >= 1);
	CHECK(Sets(papers[2], kCitation, IdOf(works[1])) >= 1);

	// the Transformer cites neither of them; and nothing made a second Reference of a work that is there
	CHECK_EQ(Sets(papers[0], kCitation, IdOf(works[1])), 0);
	Answer folderOfBert = Get(papers[1], true);
	for (const std::string& doi : dois)
		CHECK_EQ(ReferencesWithDoi(doi).size(), (size_t) 1);

	for (const entry_ref& work : works)
		BEntry(&work).Remove();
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
