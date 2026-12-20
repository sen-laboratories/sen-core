/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * Checks what "Set Access to…" does to files (src/access/AccessApply.cpp): one file, a folder with and without "Apply recursively", public that takes the attribute away, a link that is
 * not followed, the counts. Works in a folder of its own in the home folder (removed at the end). Haiku only.
 */
#include <stdio.h>

#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <fs_attr.h>
#include <Path.h>
#include <String.h>
#include <SymLink.h>

#include "../../src/access/AccessApply.h"

using namespace sen::access;

static int failed = 0;

#define CHECK(condition, message) \
	do { \
		if (condition) \
			printf("ok   %s\n", message); \
		else { \
			printf("FAIL %s\n", message); \
			failed++; \
		} \
	} while (0)

static entry_ref
RefOf(const BPath& base, const char* relative)
{
	BPath path(base.Path(), relative);
	entry_ref ref;
	get_ref_for_path(path.Path(), &ref);
	return ref;
}

static bool
HasAttribute(const entry_ref& ref)
{
	BNode node(&ref);
	attr_info info;
	return node.GetAttrInfo(kAttribute, &info) == B_OK;
}

int
main()
{
	BPath home;
	find_directory(B_USER_DIRECTORY, &home);
	BPath base(home.Path(), "_access_apply_test");
	create_directory(base.Path(), 0755);
	BDirectory root(base.Path());
	BDirectory folder, inner;
	root.CreateDirectory("folder", &folder);
	folder.CreateDirectory("inner", &inner);
	BFile file;
	root.CreateFile("solo.txt", &file);
	folder.CreateFile("a.txt", &file);
	inner.CreateFile("b.txt", &file);
	BDirectory outside;
	root.CreateDirectory("outside", &outside);
	outside.CreateFile("c.txt", &file);
	folder.CreateSymLink("link", "../outside", NULL);

	const entry_ref solo = RefOf(base, "solo.txt"), top = RefOf(base, "folder"), a = RefOf(base, "folder/a.txt"), b = RefOf(base, "folder/inner/b.txt"),
		innerRef = RefOf(base, "folder/inner"), c = RefOf(base, "outside/c.txt");

	CHECK(LevelOf(solo) == kPublic, "a file without the attribute is public");

	Outcome outcome;
	CHECK(SetLevels({solo}, kPrivate, false, &outcome) == B_OK && outcome.changed == 1 && outcome.failed == 0, "one file is set");
	CHECK(LevelOf(solo) == kPrivate, "it is private now");
	BNode node(&solo);
	BString text;
	node.ReadAttrString(kAttribute, &text);
	CHECK(text == "private", "the attribute holds the key of the level");

	outcome = Outcome();
	SetLevels({solo}, kPrivate, false, &outcome);
	CHECK(outcome.changed == 0 && outcome.unchanged == 1, "a file that has the level already is not written");

	outcome = Outcome();
	SetLevels({top}, kRestricted, false, &outcome);
	CHECK(outcome.changed == 1 && LevelOf(top) == kRestricted && LevelOf(a) == kPublic, "without recursion only the folder is set");

	outcome = Outcome();
	SetLevels({top}, kRestricted, true, &outcome);
	CHECK(LevelOf(a) == kRestricted && LevelOf(innerRef) == kRestricted && LevelOf(b) == kRestricted, "with recursion everything inside is set, folders too");
	CHECK(outcome.unchanged == 1 && outcome.changed == 3, "the folder that had it is counted as it was, the others as changed (a, inner, b)");
	CHECK(LevelOf(c) == kPublic, "a link is not followed");
	CHECK(LevelOf(solo) == kPrivate, "what was not chosen is left alone");

	outcome = Outcome();
	SetLevels({top}, kPublic, true, &outcome);
	CHECK(!HasAttribute(top) && !HasAttribute(a) && !HasAttribute(b), "public takes the attribute away");

	// (a link among the refs is what it leads to)
	entry_ref link = RefOf(base, "folder/link");
	outcome = Outcome();
	SetLevels({link}, kPrivate, true, &outcome);
	CHECK(LevelOf(c) == kPrivate, "a link that is chosen stands for its target");

	// (stopping)
	int calls = 0;
	outcome = Outcome();
	const status_t stopped = SetLevels({top}, kPrivate, true, &outcome, [&](const Outcome&) { return ++calls < 1; });
	CHECK(stopped == B_OK || stopped == B_CANCELED, "the work can be stopped");

	// clean up (the link first: it is not a folder)
	BEntry(&link, false).Remove();
	BEntry(&b).Remove(); BEntry(&innerRef).Remove(); BEntry(&a).Remove(); BEntry(&top).Remove();
	BEntry(&c).Remove(); BEntry(&solo).Remove();
	BEntry(BPath(base.Path(), "outside").Path()).Remove();
	BEntry(base.Path()).Remove();

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
