/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * Tests of the relation commands of sen_server, made from the outside: a client sends the messages and checks the
 * attributes of the files afterwards. Needs a running sen_server (started by relations.sh), the installed core ontology
 * and a Haiku to run on. Every test works in its own folder below $TEST_DIR/_senrel and removes it.
 */

#include <FindDirectory.h>
#include <MimeType.h>
#include <Volume.h>
#include <string.h>
#include <sys/stat.h>

#include <sen/SenOntoCore.h>

#include "TestHarness.h"
#include "TestSupport.h"

// ---- tests

TEST(RepliesCarryTheEnvelope)
{
	Fixture f("envelope", 2);
	BMessage reply = Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	CHECK(reply.HasInt32(sen::key::kStatus));
	CHECK(reply.HasInt32(sen::key::kResult));
	CHECK(reply.HasString(sen::key::kDetail));
	CHECK_EQ(reply.GetInt32(sen::key::kApiVersion, 0), sen::kApiVersion);
	CHECK_EQ(reply.GetInt32(sen::key::kResult, -1), (int32) B_OK);
}

TEST(AddStoresTheRelationAndItsOppositeDirection)
{
	Fixture f("add", 2);
	BMessage reply = Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	CHECK_EQ(SenStatus(reply), sen::status::kCreated);

	std::string a = IdOf(f.refs[0]), b = IdOf(f.refs[1]);
	CHECK(!a.empty() && !b.empty());
	CHECK(sen::id::IsValid(a.c_str()));

	// forward relation with a, listing b
	CHECK_EQ(Sets(f.refs[0], kReference, b), 1);
	CHECK(sen::idlist::Contains(List(f.refs[0], sen::attr::kTo), b));
	// the relation says its direction at both ends: the label of the relation with a, the one of the opposite direction with b
	BMessage direct = Stored(f.refs[0], kReference), here;
	CHECK(direct.FindMessage(b.c_str(), &here) == B_OK);
	CHECK_STR(here.GetString(sen::attr::kRelationLabel, ""), "references");
	// the opposite direction with b, listing a, with the label of the opposite direction
	CHECK_EQ(Sets(f.refs[1], kReference, a), 1);
	CHECK(sen::idlist::Contains(List(f.refs[1], sen::attr::kTo), a));
	BMessage inverse = Stored(f.refs[1], kReference);
	BMessage set;
	CHECK(inverse.FindMessage(a.c_str(), &set) == B_OK);
	CHECK_STR(set.GetString(sen::attr::kRelationLabel, ""), "referenced by");
	// no relation id while it is the only relation to the target
	CHECK(!set.HasString(sen::key::kRelationId));
}

TEST(AddingTheSameRelationAgainChangesNothing)
{
	Fixture f("idempotent", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	BMessage reply = Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[1])), 1);
	CHECK_EQ(Sets(f.refs[1], kReference, IdOf(f.refs[0])), 1);
	CHECK_EQ(List(f.refs[0], sen::attr::kTo).size(), 1u);
}

TEST(ARelationKnowsWhoMadeIt)
{
	Fixture f("provenance", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);

	// the sender of the request (this test program, which is no application: named by its command) is the creator, on both sides
	BMessage forward = Stored(f.refs[0], kReference), set;
	CHECK(forward.FindMessage(IdOf(f.refs[1]).c_str(), &set) == B_OK);
	CHECK_STR(set.GetString(sen::onto::core::attr::kRelProvenance, ""), "relation-test");
	BMessage inverse = Stored(f.refs[1], kReference);
	CHECK(inverse.FindMessage(IdOf(f.refs[0]).c_str(), &set) == B_OK);
	CHECK_STR(set.GetString(sen::onto::core::attr::kRelProvenance, ""), "relation-test");

	// making the same relation again as another program does not make a second one, and the first creator stays
	BMessage properties;
	properties.AddString(sen::onto::core::attr::kRelProvenance, "application/x-vnd.other");
	BMessage add(sen::cmd::kRelationAdd), reply;
	add.AddRef(sen::key::kSourceRef, &f.refs[0]);
	add.AddString(sen::key::kRelationType, kReference);
	add.AddRef(sen::key::kTargetRef, &f.refs[1]);
	add.AddMessage(sen::key::kRelationProperties, &properties);
	BMessenger(sen::kServerSignature).SendMessage(&add, &reply);
	CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[1])), 1);
	forward = Stored(f.refs[0], kReference);
	CHECK(forward.FindMessage(IdOf(f.refs[1]).c_str(), &set) == B_OK);
	CHECK_STR(set.GetString(sen::onto::core::attr::kRelProvenance, ""), "relation-test");
}

TEST(ARelationFromBeforeProvenanceLearnsItsCreatorWhenItIsMadeAgain)
{
	Fixture f("provenance-late", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);

	// take the provenance away on both sides, as it was before relations had one
	for (int side = 0; side < 2; side++) {
		const entry_ref& ref = f.refs[side];
		const std::string other = IdOf(f.refs[1 - side]);
		BMessage relations = Stored(ref, kReference), set;
		CHECK(relations.FindMessage(other.c_str(), &set) == B_OK);
		set.RemoveName(sen::onto::core::attr::kRelProvenance);
		relations.ReplaceMessage(other.c_str(), 0, &set);
		BString attr(sen::attr::kRelationPrefix);
		attr << (kReference + strlen(sen::mime::kRelationPrefix));
		std::vector<char> buffer(relations.FlattenedSize());
		relations.Flatten(buffer.data(), buffer.size());
		BNode(&ref).WriteAttr(attr.String(), B_MESSAGE_TYPE, 0, buffer.data(), buffer.size());
	}

	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[1])), 1);
	CHECK_EQ(Sets(f.refs[1], kReference, IdOf(f.refs[0])), 1);
	BMessage forward = Stored(f.refs[0], kReference), inverse = Stored(f.refs[1], kReference), set;
	CHECK(forward.FindMessage(IdOf(f.refs[1]).c_str(), &set) == B_OK);
	CHECK_STR(set.GetString(sen::onto::core::attr::kRelProvenance, ""), "relation-test");
	CHECK(inverse.FindMessage(IdOf(f.refs[0]).c_str(), &set) == B_OK);
	CHECK_STR(set.GetString(sen::onto::core::attr::kRelProvenance, ""), "relation-test");
}

// adds the relation with a confidence (a program's estimate: see SenConfidence.h)
static void
AddWithConfidence(const Fixture& f, float confidence)
{
	BMessage properties;
	properties.AddFloat(sen::onto::core::attr::kRelConfidence, confidence);
	BMessage add(sen::cmd::kRelationAdd), reply;
	add.AddRef(sen::key::kSourceRef, &f.refs[0]);
	add.AddString(sen::key::kRelationType, kReference);
	add.AddRef(sen::key::kTargetRef, &f.refs[1]);
	add.AddMessage(sen::key::kRelationProperties, &properties);
	BMessenger(sen::kServerSignature).SendMessage(&add, &reply);
}

// -1: the relation has no confidence
static float
ConfidenceOf(const Fixture& f, int side)
{
	BMessage relations = Stored(f.refs[side], kReference), set;
	if (relations.FindMessage(IdOf(f.refs[1 - side]).c_str(), &set) != B_OK)
		return -2;
	float value;
	return set.FindFloat(sen::onto::core::attr::kRelConfidence, &value) == B_OK ? value : -1;
}

TEST(TheConfidenceOfARelationOnlyGoesUpAndIsNotPartOfItsIdentity)
{
	Fixture f("confidence", 2);
	AddWithConfidence(f, 0.5f);
	CHECK_EQ(ConfidenceOf(f, 0), 0.5f);
	CHECK_EQ(ConfidenceOf(f, 1), 0.5f);

	// more evidence: the same relation, a higher estimate on both sides
	AddWithConfidence(f, 0.8f);
	CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[1])), 1);
	CHECK_EQ(Sets(f.refs[1], kReference, IdOf(f.refs[0])), 1);
	CHECK_EQ(ConfidenceOf(f, 0), 0.8f);
	CHECK_EQ(ConfidenceOf(f, 1), 0.8f);

	// a lower one later (an enrichment with less to go on) changes nothing
	AddWithConfidence(f, 0.6f);
	CHECK_EQ(ConfidenceOf(f, 0), 0.8f);
	CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[1])), 1);

	// a relation that a person made (no value) stays so, whatever an enrichment estimates
	Fixture g("confidence-asserted", 2);
	Send(sen::cmd::kRelationAdd, &g.refs[0], kReference, &g.refs[1]);
	AddWithConfidence(g, 0.9f);
	CHECK_EQ(Sets(g.refs[0], kReference, IdOf(g.refs[1])), 1);
	CHECK_EQ(ConfidenceOf(g, 0), -1.0f);
	CHECK_EQ(ConfidenceOf(g, 1), -1.0f);

	// and one that was confirmed (1) is never lowered
	Fixture h("confidence-confirmed", 2);
	AddWithConfidence(h, 1.0f);
	AddWithConfidence(h, 0.3f);
	CHECK_EQ(ConfidenceOf(h, 0), 1.0f);
}

TEST(RemoveAllAlsoTakesAwayTheOneWayRelationsThatOtherFilesHaveToTheFile)
{
	// an association is stored with the file that has it only: the label knows nothing of it, so removing everything of the label has to look for the files
	Fixture f("removeall-incoming", 2);
	entry_ref label = f.Create("label", kLabelType);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kAssociation, &label);
	Send(sen::cmd::kRelationAdd, &f.refs[1], kAssociation, &label);
	std::string labelId = IdOf(label);
	CHECK(sen::idlist::Contains(List(f.refs[0], sen::attr::kMeta), labelId));
	CHECK(sen::idlist::Contains(List(f.refs[1], sen::attr::kMeta), labelId));

	BMessage reply = Send(sen::cmd::kRelationsRemoveAll, &label, NULL);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	CHECK(!sen::idlist::Contains(List(f.refs[0], sen::attr::kMeta), labelId));
	CHECK(!sen::idlist::Contains(List(f.refs[1], sen::attr::kMeta), labelId));
	CHECK(!IdOf(label).empty());		// the label keeps its identity

	// the other files keep what is theirs
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	Send(sen::cmd::kRelationsRemoveAll, &label, NULL);
	CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[1])), 1);
}

TEST(SeveralRelationsToOneTargetGetRelationIdsInStepWithTheirOppositeDirection)
{
	Fixture f("several", 2);
	std::string b;
	BMessage one = Page(3), two = Page(9);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1], &one);
	BMessage reply = Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1], &two);
	CHECK_EQ(SenStatus(reply), sen::status::kCreated);
	CHECK(reply.HasString(sen::key::kRelationId));

	b = IdOf(f.refs[1]);
	std::string a = IdOf(f.refs[0]);
	CHECK_EQ(Sets(f.refs[0], kReference, b), 2);
	CHECK_EQ(Sets(f.refs[1], kReference, a), 2);
	CHECK_EQ(List(f.refs[0], sen::attr::kTo).size(), 1u);   // one target, listed once

	BMessage forward = Stored(f.refs[0], kReference), inverse = Stored(f.refs[1], kReference);
	for (int32 i = 0; i < 2; i++) {
		BMessage x, y;
		CHECK(forward.FindMessage(b.c_str(), i, &x) == B_OK);
		CHECK(inverse.FindMessage(a.c_str(), i, &y) == B_OK);
		CHECK(x.HasString(sen::key::kRelationId));
		CHECK_STR(x.GetString(sen::key::kRelationId, "x"), y.GetString(sen::key::kRelationId, "y"));
		CHECK_EQ(x.GetInt32("schema:pageStart", 0), y.GetInt32("schema:pageStart", -1));
	}
}

TEST(RemovingAnAmbiguousRelationIsRefusedAndOneCanBeRemovedByItsId)
{
	Fixture f("remove", 2);
	BMessage one = Page(3), two = Page(9);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1], &one);
	BMessage added = Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1], &two);
	std::string b = IdOf(f.refs[1]), a = IdOf(f.refs[0]);

	BMessage reply = Send(sen::cmd::kRelationRemove, &f.refs[0], kReference, &f.refs[1]);
	CHECK_EQ(SenStatus(reply), sen::status::kErrAmbiguousRelation);
	CHECK_EQ(Sets(f.refs[0], kReference, b), 2);       // nothing changed

	BMessage remove(sen::cmd::kRelationRemove);
	remove.AddRef(sen::key::kSourceRef, &f.refs[0]);
	remove.AddString(sen::key::kRelationType, kReference);
	remove.AddRef(sen::key::kTargetRef, &f.refs[1]);
	remove.AddString(sen::key::kRelationId, added.GetString(sen::key::kRelationId, ""));
	BMessage removed;
	BMessenger(sen::kServerSignature).SendMessage(&remove, &removed, 10000000, 10000000);
	CHECK_EQ(SenStatus(removed), sen::status::kOk);

	CHECK_EQ(Sets(f.refs[0], kReference, b), 1);
	CHECK_EQ(Sets(f.refs[1], kReference, a), 1);
	// the one that is left is unique again: no relation id
	BMessage left, set;
	left = Stored(f.refs[0], kReference);
	CHECK(left.FindMessage(b.c_str(), &set) == B_OK);
	CHECK(!set.HasString(sen::key::kRelationId));
	CHECK_EQ(set.GetInt32("schema:pageStart", 0), 3);
}

TEST(RemovingTheLastRelationRemovesTheTargetAndBothDirectionsCompletely)
{
	Fixture f("removelast", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	BMessage reply = Send(sen::cmd::kRelationRemove, &f.refs[0], kReference, &f.refs[1]);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);

	CHECK(!HasAttr(f.refs[0], "SEN:REL:x-vnd.sen-labs.relation.reference"));
	CHECK(!HasAttr(f.refs[1], "SEN:REL:x-vnd.sen-labs.relation.reference"));
	CHECK(List(f.refs[0], sen::attr::kTo).empty());
	CHECK(List(f.refs[1], sen::attr::kTo).empty());
	CHECK(!HasAttr(f.refs[0], sen::attr::kTo));

	// removing what is not there says so
	reply = Send(sen::cmd::kRelationRemove, &f.refs[0], kReference, &f.refs[1]);
	CHECK_EQ(SenStatus(reply), sen::status::kErrRelationNotFound);
}

TEST(UpdateChangesThePropertiesOnBothSides)
{
	Fixture f("update", 2);
	BMessage three = Page(3);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1], &three);

	BMessage nine = Page(9);
	BMessage reply = Send(sen::cmd::kRelationUpdate, &f.refs[0], kReference, &f.refs[1], &nine);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);

	std::string a = IdOf(f.refs[0]), b = IdOf(f.refs[1]);
	BMessage forward = Stored(f.refs[0], kReference), inverse = Stored(f.refs[1], kReference), x, y;
	CHECK(forward.FindMessage(b.c_str(), &x) == B_OK);
	CHECK(inverse.FindMessage(a.c_str(), &y) == B_OK);
	CHECK_EQ(x.GetInt32("schema:pageStart", 0), 9);
	CHECK_EQ(y.GetInt32("schema:pageStart", 0), 9);
	CHECK_STR(y.GetString(sen::attr::kRelationLabel, ""), "referenced by");    // the opposite direction keeps its label
	CHECK_STR(x.GetString(sen::attr::kRelationLabel, ""), "references");        // and so does the relation, whose new properties say nothing about it
}

TEST(UpdateMovesARelationToAnotherTarget)
{
	Fixture f("move", 3);
	BMessage page = Page(5);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1], &page);

	BMessage move(sen::cmd::kRelationUpdate);
	move.AddRef(sen::key::kSourceRef, &f.refs[0]);
	move.AddString(sen::key::kRelationType, kReference);
	move.AddRef(sen::key::kTargetRef, &f.refs[1]);
	move.AddRef(sen::key::kNewTargetRef, &f.refs[2]);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&move, &reply, 10000000, 10000000);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);

	std::string a = IdOf(f.refs[0]), b = IdOf(f.refs[1]), c = IdOf(f.refs[2]);
	CHECK_EQ(Sets(f.refs[0], kReference, b), 0);
	CHECK_EQ(Sets(f.refs[0], kReference, c), 1);
	CHECK(!sen::idlist::Contains(List(f.refs[0], sen::attr::kTo), b));
	CHECK(sen::idlist::Contains(List(f.refs[0], sen::attr::kTo), c));
	CHECK_EQ(Sets(f.refs[1], kReference, a), 0);        // the old target does not know the source any more
	CHECK_EQ(Sets(f.refs[2], kReference, a), 1);        // the new one does
	BMessage forward = Stored(f.refs[0], kReference), set;
	CHECK(forward.FindMessage(c.c_str(), &set) == B_OK);
	CHECK_EQ(set.GetInt32("schema:pageStart", 0), 5);    // the properties moved along
}

TEST(AssociationsAreStoredWithTheFileInSenMetaAndNotWithTheLabel)
{
	Fixture f("assoc", 2);
	entry_ref label = f.Create("label", kLabelType);
	BMessage reply = Send(sen::cmd::kRelationAdd, &f.refs[0], kAssociation, &label);
	CHECK_EQ(SenStatus(reply), sen::status::kCreated);

	std::string fileId = IdOf(f.refs[0]), labelId = IdOf(label);
	CHECK(sen::idlist::Contains(List(f.refs[0], sen::attr::kMeta), labelId));
	CHECK(List(f.refs[0], sen::attr::kTo).empty());                       // not with the normal relations
	CHECK(!HasAttr(label, "SEN:REL:x-vnd.sen-labs.relation.association"));  // the label holds nothing
	CHECK(List(label, sen::attr::kMeta).empty());
	CHECK(List(label, sen::attr::kTo).empty());

	// a label dropped on a file: still stored with the file
	reply = Send(sen::cmd::kRelationAdd, &label, kAssociation, &f.refs[1]);
	CHECK_EQ(SenStatus(reply), sen::status::kCreated);
	CHECK(sen::idlist::Contains(List(f.refs[1], sen::attr::kMeta), labelId));
	CHECK(!HasAttr(label, "SEN:REL:x-vnd.sen-labs.relation.association"));

	// what has the label is found by query for its id (reverse resolution)
	BMessage ask(sen::cmd::kRelationsGet);
	ask.AddRef(sen::key::kSourceRef, &label);
	ask.AddString(sen::key::kRelationType, kAssociation);
	BMessage found;
	BMessenger(sen::kServerSignature).SendMessage(&ask, &found, 10000000, 10000000);
	CHECK_EQ(SenStatus(found), sen::status::kOk);
	BMessage relations;
	CHECK(found.FindMessage(sen::key::kRelations, &relations) == B_OK);
	CHECK(relations.HasMessage(fileId.c_str()));
	CHECK(relations.HasMessage(IdOf(f.refs[1]).c_str()));
	CHECK_EQ(relations.CountNames(B_MESSAGE_TYPE), 2);

	// removing the association from the file
	reply = Send(sen::cmd::kRelationRemove, &f.refs[0], kAssociation, &label);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	CHECK(List(f.refs[0], sen::attr::kMeta).empty());
	CHECK(!HasAttr(f.refs[0], sen::attr::kMeta));
}

TEST(ListsOfTargetsContinueInTheNextAttributeAndAreFindableByQuery)
{
	int count = (int) sen::id::kMaxPerAttribute + 4;
	Fixture f("chunks", count + 1);
	for (int i = 1; i <= count; i++)
		CHECK_EQ(SenStatus(Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[i])), sen::status::kCreated);

	CHECK_EQ(List(f.refs[0], sen::attr::kTo).size(), (size_t) count);
	CHECK(HasAttr(f.refs[0], "SEN:TO"));
	CHECK(HasAttr(f.refs[0], "SEN:TO:1"));
	BNode node(&f.refs[0]);
	BString first;
	node.ReadAttrString("SEN:TO", &first);
	CHECK(first.Length() <= 255);       // what BFS indexes

	// the last target is in the second attribute: a query still finds its source
	BMessage ask(sen::cmd::kRelationsGetAll);
	ask.AddRef(sen::key::kSourceRef, &f.refs[count]);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);

	// removing one rewrites the lists
	CHECK_EQ(SenStatus(Send(sen::cmd::kRelationRemove, &f.refs[0], kReference, &f.refs[1])), sen::status::kOk);
	CHECK_EQ(List(f.refs[0], sen::attr::kTo).size(), (size_t) count - 1);
}

TEST(AFullListIsRefusedAndNothingIsChanged)
{
	int full = (int) sen::idlist::kMaxIds;
	Fixture f("full", full + 2);
	for (int i = 1; i <= full; i++)
		Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[i]);
	CHECK_EQ(List(f.refs[0], sen::attr::kTo).size(), (size_t) full);

	BMessage reply = Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[full + 1]);
	CHECK_EQ(SenStatus(reply), sen::status::kErrTooManyTargets);
	CHECK_EQ(List(f.refs[0], sen::attr::kTo).size(), (size_t) full);
	CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[full + 1])), 0);
	// rolled back: the target did not keep a half written opposite direction
	CHECK(!HasAttr(f.refs[full + 1], "SEN:REL:x-vnd.sen-labs.relation.reference"));
	CHECK(List(f.refs[full + 1], sen::attr::kTo).empty());
}

TEST(RemoveAllTakesTheRelationsOfAFileAwayFromBothSides)
{
	Fixture f("removeall", 4);
	for (int i = 1; i < 4; i++)
		Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[i]);
	std::string a = IdOf(f.refs[0]);

	BMessage reply = Send(sen::cmd::kRelationsRemoveAll, &f.refs[0], NULL);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	CHECK(!HasAttr(f.refs[0], "SEN:REL:x-vnd.sen-labs.relation.reference"));
	CHECK(List(f.refs[0], sen::attr::kTo).empty());
	for (int i = 1; i < 4; i++) {
		CHECK_EQ(Sets(f.refs[i], kReference, a), 0);
		CHECK(!HasAttr(f.refs[i], "SEN:REL:x-vnd.sen-labs.relation.reference"));
	}
	CHECK(!IdOf(f.refs[0]).empty());    // the file keeps its identity
}

TEST(ARelationToAFileThatIsGoneCanBeRemovedById)
{
	Fixture f("dangling", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	std::string b = IdOf(f.refs[1]);

	BPath gone(&f.refs[1]);
	BEntry(gone.Path()).Remove();

	BMessage remove(sen::cmd::kRelationRemove);
	remove.AddRef(sen::key::kSourceRef, &f.refs[0]);
	remove.AddString(sen::key::kRelationType, kReference);
	remove.AddString(sen::key::kTargetId, b.c_str());
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&remove, &reply, 10000000, 10000000);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	CHECK(!HasAttr(f.refs[0], "SEN:REL:x-vnd.sen-labs.relation.reference"));
	CHECK(List(f.refs[0], sen::attr::kTo).empty());
}

TEST(MessagesWithoutTheRequiredParametersAreAnswered)
{
	BMessage reply = Send(sen::cmd::kRelationAdd, NULL, NULL);
	CHECK(reply.HasInt32(sen::key::kStatus));
	CHECK(SenStatus(reply) >= 400);
	reply = Send(sen::cmd::kRelationRemove, NULL, NULL);
	CHECK(SenStatus(reply) >= 400);
	reply = Send(sen::cmd::kRelationUpdate, NULL, NULL);
	CHECK(SenStatus(reply) >= 400);
	// the server is still there
	CHECK(BMessenger(sen::kServerSignature).IsValid());
}

// ---- the relations that a new relation can be of

static bool
OffersRelation(const entry_ref& ref, const char* type)
{
	BMessage reply = Send(sen::cmd::kRelationsGetCompatible, &ref, NULL);
	const char* offered;
	for (int32 index = 0; reply.FindString(sen::key::kRelations, index, &offered) == B_OK; index++) {
		if (strcmp(offered, type) == 0)
			return true;
	}
	return false;
}

TEST(OnlyRelationsThatFitTheTypeOfTheFileAreOffered)
{
	Fixture f("compatible", 1);
	const char* kDocumentReference = "relation/x-vnd.sen-labs.relation.docref";
	const char* kTransitionTo = "relation/x-vnd.sen-labs.relation.music.transition.to";

	BNode node(&f.refs[0]);
	BNodeInfo info(&node);
	CHECK(info.SetType("text/plain") == B_OK);

	// a generic reference is possible from any file
	CHECK(OffersRelation(f.refs[0], kReference));
	// what is resolved at run time (a plugin finds it in the document) is not created by hand
	CHECK(!OffersRelation(f.refs[0], kDocumentReference));
	// a relation for songs is not offered at a text
	CHECK(!OffersRelation(f.refs[0], kTransitionTo));

	// but at an audio file, if the music ontology is installed
	CHECK(info.SetType("audio/x-wav") == B_OK);
	CHECK(OffersRelation(f.refs[0], kReference));
	if (BMimeType(kTransitionTo).IsInstalled())
		CHECK(OffersRelation(f.refs[0], kTransitionTo));
}

/** The relations that can be created from the files to the other files (what an Option+drag of files onto others offers). */
static bool
OffersRelationBetween(const std::vector<entry_ref>& sources, const std::vector<entry_ref>& targets, const char* type)
{
	BMessage ask(sen::cmd::kRelationsGetCompatible);
	for (const entry_ref& ref : sources)
		ask.AddRef(sen::key::kSourceRef, &ref);
	for (const entry_ref& ref : targets)
		ask.AddRef(sen::key::kTargetRef, &ref);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);
	const char* offered;
	for (int32 index = 0; reply.FindString(sen::key::kRelations, index, &offered) == B_OK; index++) {
		if (strcmp(offered, type) == 0)
			return true;
	}
	return false;
}

TEST(RelationsBetweenGroupsOfFilesAreOnlyThoseThatFitAllOfThem)
{
	Fixture f("between", 4);
	entry_ref label = f.Create("label", kLabelType);
	const char* kTransitionTo = "relation/x-vnd.sen-labs.relation.music.transition.to";

	BNode text(&f.refs[0]), other(&f.refs[1]), audio(&f.refs[2]), audio2(&f.refs[3]);
	BNodeInfo(&text).SetType("text/plain");
	BNodeInfo(&other).SetType("text/plain");
	BNodeInfo(&audio).SetType("audio/x-wav");
	BNodeInfo(&audio2).SetType("audio/x-wav");

	// a generic reference between two files; an association needs a label on one side
	CHECK(OffersRelationBetween({f.refs[0]}, {f.refs[1]}, kReference));
	CHECK(!OffersRelationBetween({f.refs[0]}, {f.refs[1]}, kAssociation));
	CHECK(OffersRelationBetween({f.refs[0]}, {label}, kAssociation));
	CHECK(OffersRelationBetween({label}, {f.refs[0]}, kAssociation));
	// a file and a label are not related by a reference, two labels are
	CHECK(!OffersRelationBetween({f.refs[0]}, {label}, kReference));

	// a group: every file has to fit, and the targets as well, as the opposite direction is stored there
	CHECK(OffersRelationBetween({f.refs[0], f.refs[1]}, {f.refs[2]}, kReference));
	if (BMimeType(kTransitionTo).IsInstalled()) {
		CHECK(OffersRelationBetween({f.refs[2]}, {f.refs[3]}, kTransitionTo));
		CHECK(!OffersRelationBetween({f.refs[2]}, {f.refs[0]}, kTransitionTo));	// the target is a text
		CHECK(!OffersRelationBetween({f.refs[0]}, {f.refs[2]}, kTransitionTo));	// the source is a text
	}

	// without targets nothing changes: what fits the file alone
	CHECK(OffersRelation(f.refs[0], kReference));
}

TEST(TargetsAreNamedByTheirTitleNotByTheNameOfTheFile)
{
	Fixture f("names", 3);
	// the second file has a title, the third is a type of the MIME database with a short description (here: any file with one)
	BNode titled(&f.refs[1]);
	titled.WriteAttrString("dc:title", new BString("A Title"));
	BNode described(&f.refs[2]);
	described.WriteAttrString("META:S:DESC", new BString("Short Description"));

	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[2]);

	BMessage ask(sen::cmd::kRelationsGet);
	ask.AddRef(sen::key::kSourceRef, &f.refs[0]);
	ask.AddString(sen::key::kRelationType, kReference);
	ask.AddBool(sen::key::kIdToRefMap, true);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);

	BMessage names;
	CHECK(reply.FindMessage(sen::key::kIdToNameMap, &names) == B_OK);
	CHECK_STR(names.GetString(IdOf(f.refs[1]).c_str(), ""), "A Title");
	CHECK_STR(names.GetString(IdOf(f.refs[2]).c_str(), ""), "Short Description");
}

TEST(ReadOnlyRelationsCannotBeChangedOrRemovedWithoutTheOverride)
{
	Fixture f("readonly", 2);
	BMessage props;
	props.AddBool(sen::attr::kRelationReadOnly, true);
	CHECK_EQ(SenStatus(Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1], &props)), sen::status::kCreated);
	std::string b = IdOf(f.refs[1]);

	// not removed, not changed, not removed with all the others
	BMessage reply = Send(sen::cmd::kRelationRemove, &f.refs[0], kReference, &f.refs[1]);
	CHECK_EQ(SenStatus(reply), sen::status::kErrForbidden);
	BMessage other;
	other.AddString(sen::attr::kRelationLabel, "changed");
	reply = Send(sen::cmd::kRelationUpdate, &f.refs[0], kReference, &f.refs[1], &other);
	CHECK_EQ(SenStatus(reply), sen::status::kErrForbidden);
	Send(sen::cmd::kRelationsRemoveAll, &f.refs[0], NULL);
	CHECK_EQ(Sets(f.refs[0], kReference, b), 1);
	BMessage kept;
	CHECK(Stored(f.refs[0], kReference).FindMessage(b.c_str(), &kept) == B_OK);
	CHECK(kept.GetBool(sen::attr::kRelationReadOnly, false));

	// the installer of the ontologies can
	BMessage remove(sen::cmd::kRelationRemove);
	remove.AddRef(sen::key::kSourceRef, &f.refs[0]);
	remove.AddString(sen::key::kRelationType, kReference);
	remove.AddRef(sen::key::kTargetRef, &f.refs[1]);
	remove.AddBool(sen::key::kOverride, true);
	BMessage removed;
	BMessenger(sen::kServerSignature).SendMessage(&remove, &removed, 10000000, 10000000);
	CHECK_EQ(SenStatus(removed), sen::status::kOk);
	CHECK_EQ(Sets(f.refs[0], kReference, b), 0);
}

TEST(ThePropertiesOfARelationFileAreNotRelations)
{
	// the file of a relation in a view has the properties of the relation as attributes, with the prefix of the relations
	Fixture f("properties", 1);
	BNode node(&f.refs[0]);
	node.WriteAttrString("SEN:REL:Label", new BString("provides"));
	node.WriteAttrString("SEN:REL:ID", new BString("12345"));
	node.WriteAttrString("SEN:REL:TO", new BString("_self"));

	BMessage reply = Send(sen::cmd::kRelationsGetAll, &f.refs[0], NULL);
	CHECK(!reply.HasString(sen::key::kRelations));
	// asking for them does not make them relation types
	CHECK(!BMimeType("relation/label").IsInstalled());
	CHECK(!BMimeType("relation/id").IsInstalled());
}

TEST(TheOppositeDirectionCanGetItsOwnLabelWhenAdded)
{
	Fixture f("inverse", 2);
	BMessage props, inverse;
	props.AddString(sen::attr::kRelationLabel, "provides");
	inverse.AddString(sen::attr::kRelationLabel, "provided by");

	BMessage add(sen::cmd::kRelationAdd);
	add.AddRef(sen::key::kSourceRef, &f.refs[0]);
	add.AddString(sen::key::kRelationType, kReference);
	add.AddRef(sen::key::kTargetRef, &f.refs[1]);
	add.AddMessage(sen::key::kRelationProperties, &props);
	add.AddMessage(sen::key::kInverseProperties, &inverse);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&add, &reply, 10000000, 10000000);
	CHECK_EQ(SenStatus(reply), sen::status::kCreated);

	BMessage forward, opposite;
	CHECK(Stored(f.refs[0], kReference).FindMessage(IdOf(f.refs[1]).c_str(), &forward) == B_OK);
	CHECK(Stored(f.refs[1], kReference).FindMessage(IdOf(f.refs[0]).c_str(), &opposite) == B_OK);
	CHECK_STR(forward.GetString(sen::attr::kRelationLabel, ""), "provides");
	CHECK_STR(opposite.GetString(sen::attr::kRelationLabel, ""), "provided by");
}

TEST(AClassificationHasTheAssociationOfTheFilesThatHaveIt)
{
	Fixture f("assocreverse", 1);
	entry_ref label = f.Create("a label", kLabelType);

	// nothing has it yet: no relations
	BMessage ask(sen::cmd::kRelationsGetAll);
	ask.AddRef(sen::key::kSourceRef, &label);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);
	CHECK(!reply.HasString(sen::key::kRelations));

	// a file has it: the label has the association (the open relations menu of the label offers it)
	BMessage added = Send(sen::cmd::kRelationAdd, &f.refs[0], kAssociation, &label);
	CHECK_EQ(SenStatus(added), sen::status::kCreated);
	reply.MakeEmpty();
	BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);
	CHECK_STR(reply.GetString(sen::key::kRelations, ""), kAssociation);

	// a file is not a classification: it only has what it holds itself
	BMessage askFile(sen::cmd::kRelationsGetAll);
	askFile.AddRef(sen::key::kSourceRef, &f.refs[0]);
	reply.MakeEmpty();
	BMessenger(sen::kServerSignature).SendMessage(&askFile, &reply, 10000000, 10000000);
	CHECK_STR(reply.GetString(sen::key::kRelations, ""), kAssociation);
}

TEST(RelationsEndOnlyAtTheTypesOfFilesThatTheyFit)
{
	const char* kFriend = "relation/x-vnd.sen-labs.relation.person.friend";
	const char* kEmployment = "relation/x-vnd.sen-labs.relation.person.employment";
	const char* kPerson = "entity/x-vnd.sen-labs.entity.person";
	const char* kOrganization = "entity/x-vnd.sen-labs.entity.organization";
	if (!BMimeType(kFriend).IsInstalled() || !BMimeType(kEmployment).IsInstalled()) {
		printf("     (the people ontology is not installed: skipped)\n");
		return;
	}

	Fixture f("targets", 3);
	auto setType = [](const entry_ref& ref, const char* type) {
		BNode node(&ref);
		BNodeInfo(&node).SetType(type);
	};
	setType(f.refs[0], kPerson);
	setType(f.refs[1], kPerson);
	setType(f.refs[2], kOrganization);
	std::vector<entry_ref> anna = {f.refs[0]}, ben = {f.refs[1]}, company = {f.refs[2]};

	// between two people: friends, not employment; between a person and an organization: employment, not friends
	CHECK(OffersRelationBetween(anna, ben, kFriend));
	CHECK(!OffersRelationBetween(anna, ben, kEmployment));
	CHECK(OffersRelationBetween(anna, company, kEmployment));
	CHECK(!OffersRelationBetween(anna, company, kFriend));

	// the group of a relation is in its config, for the menus (a submenu for each group)
	BMessage ask(sen::cmd::kRelationsGetCompatible);
	ask.AddRef(sen::key::kSourceRef, &f.refs[0]);
	ask.AddBool(sen::key::kWithConfigs, true);
	BMessage reply, configs, config;
	BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);
	CHECK(reply.FindMessage(sen::key::kRelationConfigMap, &configs) == B_OK);
	CHECK(configs.FindMessage(kFriend, &config) == B_OK);
	CHECK_STR(config.GetString(sen::conf::kGroup, ""), "Personal");

	// the templates of "New related": the types that the relation ends at (a relation that is stored at both ends: those that it starts at)
	auto targetTypesOf = [](const char* type) {
		BMessage ask(sen::cmd::kRelationsGetCompatibleTypes);
		ask.AddString(sen::key::kRelationType, type);
		BMessage reply;
		BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);
		std::vector<std::string> types;
		const char* each;
		for (int32 i = 0; reply.FindString(sen::key::kTargetType, i, &each) == B_OK; i++)
			types.push_back(each);
		return types;
	};
	auto has = [](const std::vector<std::string>& types, const char* wanted) {
		for (const std::string& each : types) {
			if (each == wanted)
				return true;
		}
		return false;
	};
	std::vector<std::string> friendTargets = targetTypesOf(kFriend), employmentTargets = targetTypesOf(kEmployment);
	CHECK(has(friendTargets, kPerson));
	CHECK(!has(friendTargets, kOrganization));
	CHECK(has(employmentTargets, kOrganization));
	CHECK(!has(employmentTargets, kPerson));
}

TEST(RelationsOfSeveralFilesAreThoseThatFitAllOfThem)
{
	const char* kFriend = "relation/x-vnd.sen-labs.relation.person.friend";
	const char* kPerson = "entity/x-vnd.sen-labs.entity.person";
	const char* kBook = "entity/x-vnd.sen-labs.entity.book";
	if (!BMimeType(kFriend).IsInstalled() || !BMimeType(kBook).IsInstalled()) {
		printf("     (the people and the books ontology are not installed: skipped)\n");
		return;
	}

	Fixture f("selection", 3);
	auto setType = [](const entry_ref& ref, const char* type) {
		BNode node(&ref);
		BNodeInfo(&node).SetType(type);
	};
	setType(f.refs[0], kPerson);
	setType(f.refs[1], kPerson);
	setType(f.refs[2], kBook);
	// Anna is a friend of Ben and has a reference to a book
	CHECK_EQ(SenStatus(Send(sen::cmd::kRelationAdd, &f.refs[0], kFriend, &f.refs[1])), sen::status::kCreated);
	CHECK_EQ(SenStatus(Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[2])), sen::status::kCreated);

	auto relationsOf = [](std::vector<entry_ref> files) {
		BMessage ask(sen::cmd::kRelationsGetAll);
		for (const entry_ref& file : files)
			ask.AddRef(sen::key::kSourceRef, &file);
		BMessage reply;
		BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);
		std::vector<std::string> types;
		const char* each;
		for (int32 i = 0; reply.FindString(sen::key::kRelations, i, &each) == B_OK; i++)
			types.push_back(each);
		return types;
	};
	auto has = [](const std::vector<std::string>& types, const char* wanted) {
		for (const std::string& each : types) {
			if (each == wanted)
				return true;
		}
		return false;
	};

	// what all of them have, as far as it fits all of them: two people share the friendship, not the reference that only Anna has; with a book among the
	// files nothing that only fits people is left
	std::vector<std::string> people = relationsOf({f.refs[0], f.refs[1]});
	CHECK(has(people, kFriend));
	CHECK(!has(people, kReference));
	std::vector<std::string> mixed = relationsOf({f.refs[0], f.refs[2]});
	CHECK(!has(mixed, kFriend));
	// Ben has no relation at all to the book: nothing is in common with Anna and Ben and the book
	CHECK(relationsOf({f.refs[0], f.refs[1], f.refs[2]}).empty());
	// one file is as it was
	CHECK(has(relationsOf({f.refs[0]}), kFriend));

	// the targets of a type: those of all the files, each once
	BMessage ask(sen::cmd::kRelationsGet);
	ask.AddRef(sen::key::kSourceRef, &f.refs[0]);
	ask.AddRef(sen::key::kSourceRef, &f.refs[1]);
	ask.AddString(sen::key::kRelationType, kFriend);
	BMessage reply, relations;
	BMessenger(sen::kServerSignature).SendMessage(&ask, &reply, 10000000, 10000000);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	CHECK(reply.FindMessage(sen::key::kRelations, &relations) == B_OK);
	CHECK(relations.HasMessage(IdOf(f.refs[0]).c_str()));
	CHECK(relations.HasMessage(IdOf(f.refs[1]).c_str()));
	CHECK_EQ(relations.CountNames(B_MESSAGE_TYPE), 2);
}

TEST(StickyClassificationsAreAppliedToNewFilesAndRelations)
{
	// (what is sticky on this machine already is applied, too: the test only looks at its own label)
	Fixture f("sticky", 3);
	entry_ref sticky = f.Create("sticky label", kLabelType);
	entry_ref plain = f.Create("plain label", kLabelType);
	bool yes = true;
	BNode(&sticky).WriteAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &yes, sizeof(yes));

	// a file that the file manager has made: it is put into the sticky label, and not into the other one
	BMessage apply(sen::cmd::kClassificationApplySticky);
	apply.AddRef(sen::key::kSourceRef, &f.refs[0]);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&apply, &reply, 10000000, 10000000);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	CHECK(reply.GetInt32(sen::key::kCount, -1) >= 1);
	std::string stickyId = IdOf(sticky);
	CHECK(!stickyId.empty());
	CHECK(sen::idlist::Contains(List(f.refs[0], sen::attr::kMeta), stickyId));
	CHECK(List(sticky, sen::attr::kMeta).empty());          // the label holds nothing
	CHECK(IdOf(plain).empty());                             // the other label was not touched

	// again: nothing new
	reply.MakeEmpty();
	BMessenger(sen::kServerSignature).SendMessage(&apply, &reply, 10000000, 10000000);
	CHECK_EQ(reply.GetInt32(sen::key::kCount, -1), 0);

	// a relation that is made lists the sticky classification in its properties
	reply = Send(sen::cmd::kRelationAdd, &f.refs[1], kReference, &f.refs[2]);
	CHECK_EQ(SenStatus(reply), sen::status::kCreated);
	BMessage set;
	CHECK(Stored(f.refs[1], kReference).FindMessage(IdOf(f.refs[2]).c_str(), &set) == B_OK);
	bool listed = false;
	const char* listedId;
	for (int32 i = 0; set.FindString(sen::key::kClassifications, i, &listedId) == B_OK; i++)
		listed = listed || stickyId == listedId;
	CHECK(listed);

	// not sticky any more: it is not applied
	bool no = false;
	BNode(&sticky).WriteAttr(sen::attr::kSticky, B_BOOL_TYPE, 0, &no, sizeof(no));
	Fixture g("sticky2", 2);
	BMessage again(sen::cmd::kClassificationApplySticky);
	again.AddRef(sen::key::kSourceRef, &g.refs[0]);
	reply.MakeEmpty();
	BMessenger(sen::kServerSignature).SendMessage(&again, &reply, 10000000, 10000000);
	CHECK(!sen::idlist::Contains(List(g.refs[0], sen::attr::kMeta), stickyId));
	reply = Send(sen::cmd::kRelationAdd, &g.refs[0], kReference, &g.refs[1]);
	CHECK(Stored(g.refs[0], kReference).FindMessage(IdOf(g.refs[1]).c_str(), &set) == B_OK);
	listed = false;
	for (int32 i = 0; set.FindString(sen::key::kClassifications, i, &listedId) == B_OK; i++)
		listed = listed || stickyId == listedId;
	CHECK(!listed);
}

// ---- the Trash: a file that is thrown away keeps its relations until the Trash is emptied

/** the folder of the Trash of the volume of a file */
static BPath
TrashOf(const entry_ref& ref)
{
	BPath trash;
	BVolume volume(ref.device);
	find_directory(B_TRASH_DIRECTORY, &trash, true, &volume);
	return trash;
}

/** what a move to the Trash does: the file is moved into the Trash folder (it keeps its attributes); the new place is told */
static status_t
MoveToTrash(entry_ref* ref)
{
	BDirectory trash(TrashOf(*ref).Path());
	BEntry entry(ref);
	status_t status = entry.MoveTo(&trash);
	if (status == B_OK)
		entry.GetRef(ref);
	return status;
}

static status_t
Restore(entry_ref* ref, const BString& folder)
{
	BDirectory directory(folder.String());
	BEntry entry(ref);
	status_t status = entry.MoveTo(&directory);
	if (status == B_OK)
		entry.GetRef(ref);
	return status;
}

/** whether the server finds the file that has the id (it does not look at the Trash) */
static bool
ServerFinds(const std::string& id)
{
	BMessage find(sen::cmd::kQueryRefForId);
	find.AddString(sen::attr::kId, id.c_str());
	BMessage reply;
	if (BMessenger(sen::kServerSignature).SendMessage(&find, &reply, 10000000, 10000000) != B_OK)
		return false;
	entry_ref ref;
	return SenStatus(reply) == sen::status::kOk && reply.FindRef("ref", &ref) == B_OK;
}

TEST(AFileInTheTrashKeepsItsRelationsAndTheyComeBackWithIt)
{
	Fixture f("trash-keeps", 3);
	entry_ref label = f.Create("label", kLabelType);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kAssociation, &label);
	std::string a = IdOf(f.refs[0]), b = IdOf(f.refs[1]), l = IdOf(label);
	CHECK(ServerFinds(b));

	entry_ref thrown = f.refs[1];
	CHECK_EQ(MoveToTrash(&thrown), B_OK);
	CHECK(!ServerFinds(b));								// as good as gone while it is in the Trash...
	CHECK_EQ(Sets(f.refs[0], kReference, b), 1);		// ...but nothing was taken away: not at the file that points to it
	CHECK_EQ(Sets(thrown, kReference, a), 1);			// and not at the file itself
	CHECK(sen::idlist::Contains(List(f.refs[0], sen::attr::kTo), b));

	// a clean-up of stale relations is for what is gone for good
	BMessage stale(sen::cmd::kRelationsRemoveAll);
	stale.AddRef(sen::key::kSourceRef, &f.refs[0]);
	stale.AddBool(sen::key::kStaleOnly, true);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&stale, &reply, 10000000, 10000000);
	CHECK_EQ(Sets(f.refs[0], kReference, b), 1);

	// the label in the Trash: its association is hidden, and kept
	entry_ref thrownLabel = label;
	CHECK_EQ(MoveToTrash(&thrownLabel), B_OK);
	CHECK(!ServerFinds(l));
	CHECK(sen::idlist::Contains(List(f.refs[0], sen::attr::kMeta), l));

	// restored: it is all as it was
	CHECK_EQ(Restore(&thrown, f.dir), B_OK);
	CHECK_EQ(Restore(&thrownLabel, f.dir), B_OK);
	CHECK(ServerFinds(b));
	CHECK(ServerFinds(l));
	CHECK_EQ(Sets(f.refs[0], kReference, b), 1);
	CHECK_EQ(Sets(thrown, kReference, a), 1);
	CHECK(sen::idlist::Contains(List(f.refs[0], sen::attr::kMeta), l));
}

/** what the menus are built from: the relations of a type with the files that they lead to */
static BMessage
RelationsOfType(const entry_ref& source, const char* type, BMessage* reply)
{
	BMessage ask(sen::cmd::kRelationsGet);
	ask.AddRef(sen::key::kSourceRef, &source);
	ask.AddString(sen::key::kRelationType, type);
	ask.AddBool(sen::key::kIdToRefMap, true);
	BMessenger(sen::kServerSignature).SendMessage(&ask, reply, 10000000, 10000000);
	BMessage relations;
	reply->FindMessage(sen::key::kRelations, &relations);
	return relations;
}

TEST(TheMenusDoNotListAFileInTheTrashButStillListOneThatIsMissing)
{
	Fixture f("trash-menus", 3);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[2]);
	std::string b = IdOf(f.refs[1]), c = IdOf(f.refs[2]);

	BMessage reply;
	BMessage relations = RelationsOfType(f.refs[0], kReference, &reply);
	CHECK(relations.HasMessage(b.c_str()));
	CHECK(relations.HasMessage(c.c_str()));

	// B in the Trash: not in the answer (the relation is kept in the file: see the other test)
	entry_ref thrown = f.refs[1];
	CHECK_EQ(MoveToTrash(&thrown), B_OK);
	// C removed without telling SEN: still in the answer, without a file (the menu shows it as a broken link)
	BEntry(&f.refs[2]).Remove();
	BMessage reply2;
	relations = RelationsOfType(f.refs[0], kReference, &reply2);
	CHECK(!relations.HasMessage(b.c_str()));
	CHECK(relations.HasMessage(c.c_str()));
	CHECK_EQ(Sets(f.refs[0], kReference, b), 1);

	// restored: listed again
	CHECK_EQ(Restore(&thrown, f.dir), B_OK);
	BMessage reply3;
	relations = RelationsOfType(f.refs[0], kReference, &reply3);
	CHECK(relations.HasMessage(b.c_str()));
}

// ---- copies

TEST(ACopyIsMadeANewObjectEvenWhenItsAttributesComeAfterTheFile)
{
	// Tracker and cp make the file first and copy its attributes after it: the server sees a new file without an id, and has to look again. On every volume that it watches.
	Fixture f("copies", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	const std::string a = IdOf(f.refs[0]);
	CHECK(!a.empty());

	BString boot("/boot/home/_senrel-copy");
	for (BString where : {f.dir, boot}) {
		BString command("mkdir -p '");
		command << where << "' && cp -a '" << BPath(&f.refs[0]).Path() << "' '" << where << "/copy'";
		system(command.String());
		BPath copyPath(where.String());
		copyPath.Append("copy");
		BEntry entry(copyPath.Path());
		entry_ref copy;
		CHECK_EQ(entry.GetRef(&copy), B_OK);

		// (the server is told that the id was written: a moment, not a poll)
		bool fixed = false;
		for (int i = 0; i < 16 && !fixed; i++) {
			snooze(250000);
			fixed = IdOf(copy) != a;
		}
		CHECK(fixed);
		CHECK(!HasAttr(copy, sen::attr::kTo));
		CHECK_EQ(IdOf(f.refs[0]), a);										// the original keeps its identity
		CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[1])), 1);			// and its relations
	}
	system((BString("rm -rf '") << boot << "'").String());
}

TEST(ACopyThatKeepsTheCreationTimeInWholeSecondsIsStillTheCopy)
{
	// Tracker gives the copy the creation time of its original in whole seconds: it looks OLDER than the original (which has fractions of a second). The original keeps the id.
	Fixture f("copies-time", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	const std::string a = IdOf(f.refs[0]);
	CHECK(!a.empty());

	struct stat st;
	BNode(&f.refs[0]).GetStat(&st);
	BString copyPath(f.dir);
	copyPath << "/copy";
	BFile copy(copyPath.String(), B_CREATE_FILE | B_READ_WRITE);
	copy.SetCreationTime(st.st_crtim.tv_sec);		// (the file first, with the time of the original in seconds...)
	snooze(300000);
	BString same(a.c_str());
	copy.WriteAttrString(sen::attr::kId, &same);	// (...and then its attributes)
	BEntry entry(copyPath.String());
	entry_ref copyRef;
	entry.GetRef(&copyRef);

	bool fixed = false;
	for (int i = 0; i < 16 && !fixed; i++) {
		snooze(250000);
		fixed = IdOf(copyRef) != a;
	}
	CHECK(fixed);
	CHECK_EQ(IdOf(f.refs[0]), a);										// the original keeps its identity...
	CHECK_EQ(Sets(f.refs[0], kReference, IdOf(f.refs[1])), 1);			// ...and its relations
}

TEST(RemovingTheReferencesToADeletedFileTakesThemAwayFromEveryFile)
{
	// what Akita says when the Trash is emptied (or a file is deleted on the spot): the id of the file that is gone
	Fixture f("trash-references", 3);
	entry_ref label = f.Create("label", kLabelType);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);			// two directions
	Send(sen::cmd::kRelationAdd, &f.refs[0], kAssociation, &label);				// one direction (the label knows nothing of it)
	Send(sen::cmd::kRelationAdd, &f.refs[2], kAssociation, &label);
	std::string a = IdOf(f.refs[0]), b = IdOf(f.refs[1]), l = IdOf(label);

	// B goes through the Trash, then it is deleted for good
	entry_ref thrown = f.refs[1];
	CHECK_EQ(MoveToTrash(&thrown), B_OK);
	CHECK_EQ(BEntry(&thrown).Remove(), B_OK);
	BMessage forget(sen::cmd::kRelationsRemoveReferences);
	forget.AddString(sen::attr::kId, b.c_str());
	forget.AddRef(sen::key::kSourceRef, &thrown);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&forget, &reply, 10000000, 10000000);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	CHECK_EQ(Sets(f.refs[0], kReference, b), 0);
	CHECK(!sen::idlist::Contains(List(f.refs[0], sen::attr::kTo), b));

	// the label is deleted without the Trash (the file is gone before the server is told, and no file is given)
	BEntry(&label).Remove();
	BMessage forgetLabel(sen::cmd::kRelationsRemoveReferences);
	forgetLabel.AddString(sen::attr::kId, l.c_str());
	BMessage labelReply;
	BMessenger(sen::kServerSignature).SendMessage(&forgetLabel, &labelReply, 10000000, 10000000);
	CHECK_EQ(SenStatus(labelReply), sen::status::kOk);
	CHECK_EQ(labelReply.GetInt32(sen::key::kCount, -1), 2);
	CHECK(!sen::idlist::Contains(List(f.refs[0], sen::attr::kMeta), l));
	CHECK(!sen::idlist::Contains(List(f.refs[2], sen::attr::kMeta), l));

	// a request without an id is refused
	BMessage nothing(sen::cmd::kRelationsRemoveReferences);
	BMessage refused;
	BMessenger(sen::kServerSignature).SendMessage(&nothing, &refused, 10000000, 10000000);
	CHECK(SenStatus(refused) != sen::status::kOk);
}

TEST(TheReferencesStayWhileAnotherFileHasTheId)
{
	// a copy that is kept stands for the file as well
	Fixture f("trash-copy", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	std::string b = IdOf(f.refs[1]);
	entry_ref copy = f.Create("copy");
	{
		BNode node(&copy);
		BString same(b.c_str());
		node.WriteAttrString(sen::attr::kId, &same);
	}
	BMessage forget(sen::cmd::kRelationsRemoveReferences);
	forget.AddString(sen::attr::kId, b.c_str());
	forget.AddRef(sen::key::kSourceRef, &f.refs[1]);
	BMessage reply;
	BMessenger(sen::kServerSignature).SendMessage(&forget, &reply, 10000000, 10000000);
	CHECK_EQ(SenStatus(reply), sen::status::kOk);
	// (the server may have given the copy an identity of its own already: then there is no second holder, and the file is still there, which the request does not look at
	// either; what counts is that nothing is removed while a file other than the one that is given has the ID)
	if (IdOf(copy) == b)
		CHECK_EQ(Sets(f.refs[0], kReference, b), 1);
}

/**
 * Made by relations.sh for the check of references to files that are gone ("dangling-setup", a process of its own: the files that a test process still has open look like
 * damaged index entries to the check until it ends): two related files, one of them deleted without telling SEN (what a shell command does). Prints the folder, the id of
 * the deleted file and the file that still points to it.
 */
static int
DanglingSetup()
{
	Fixture f("dangling-check", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	const std::string b = IdOf(f.refs[1]);
	BEntry(&f.refs[1]).Remove();
	BPath a(&f.refs[0]);
	printf("%s %s\n", b.c_str(), a.Path());
	f.dir = "";		// (the files are kept for the script: it removes them)
	return Sets(f.refs[0], kReference, b) == 1 ? 0 : 1;
}

/** Made by relations.sh for the check of copies ("duplicate-setup"): a file that has an id and a relation; prints its path. */
static int
DuplicateSetup()
{
	Fixture f("duplicate-check", 2);
	Send(sen::cmd::kRelationAdd, &f.refs[0], kReference, &f.refs[1]);
	printf("%s\n", BPath(&f.refs[0]).Path());
	f.dir = "";
	return IdOf(f.refs[0]).empty() ? 1 : 0;
}

int
main(int argc, char** argv)
{
	if (argc > 1 && strcmp(argv[1], "duplicate-setup") == 0) {
		system((BString("mkdir -p '") << TestDir() << "'").String());
		return DuplicateSetup();
	}
	if (argc > 1 && strcmp(argv[1], "dangling-setup") == 0) {
		system((BString("mkdir -p '") << TestDir() << "'").String());
		return DanglingSetup();
	}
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
