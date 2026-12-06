/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

/**
 * The plugin of a lazy relation for LazyRelationTest.cpp, with fixed content, as Paperboy is for the citations of a paper.
 *
 * sensei::cmd::kResolve: for the source file it answers the files of its folder that are called `cited*` (found locally: an item with sen::key::kTargetRef, page 12) and three items that are no
 * files: `doi:10.1/a` twice (two places that cite the same work: pages 46 and 50), `arxiv:2101.0001` once; each with a name for the menus (sensei::key::kName) and a title (dc:title). Every call
 * adds a line to the file `resolved` of the folder, so the test can count how often the plugin was asked. A folder with a file called `notfound` has nothing (B_ENTRY_NOT_FOUND).
 *
 * sensei::cmd::kMaterialise: makes a file for each item in the folder `made` next to the source (named after the key, with the title of the item as dc:title) and answers its ref with the
 * key; an item whose key starts with `fail:` gets no entity. Every call adds a line to the file `materialised` of the folder.
 */
#include <Application.h>
#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <NodeInfo.h>
#include <Path.h>

#include <algorithm>
#include <string>
#include <vector>

#include <sen/Sen.h>
#include <sen/Sensei.h>

namespace {

void
Count(const BDirectory& folder, const char* name, const char* line)
{
	BFile file(&folder, name, B_WRITE_ONLY | B_CREATE_FILE | B_OPEN_AT_END);
	file.Write(line, strlen(line));
	file.Write("\n", 1);
}

BMessage
Pending(const char* key, const char* title, int32 page)
{
	BMessage item;
	item.AddString(sen::key::kItemId, key);
	item.AddString(sensei::key::kName, (std::string("Author 2020, ") + title).c_str());
	item.AddString("dc:title", title);
	item.AddInt32("schema:pageStart", page);
	return item;
}

}	// namespace

class StubApp : public BApplication
{
public:
	StubApp() : BApplication("application/x-vnd.sen-plugin.sen-labs.test-lazy-stub") {}

	virtual void MessageReceived(BMessage* message)
	{
		if (message->what != sensei::cmd::kResolve && message->what != sensei::cmd::kMaterialise) {
			BApplication::MessageReceived(message);
			return;
		}
		BMessage reply(sensei::cmd::kResult);
		entry_ref source;
		status_t result = message->FindRef("refs", &source);
		BDirectory folder;
		BEntry sourceEntry(&source), parent;
		if (result == B_OK && sourceEntry.GetParent(&parent) == B_OK)
			folder.SetTo(&parent);

		if (result == B_OK && message->what == sensei::cmd::kResolve) {
			Count(folder, "resolved", source.name);
			if (folder.Contains("notfound")) {
				result = B_ENTRY_NOT_FOUND;
			} else {
				std::vector<entry_ref> cited;
				entry_ref each;
				while (folder.GetNextRef(&each) == B_OK) {
					if (std::string(each.name).compare(0, 5, "cited") == 0)
						cited.push_back(each);
				}
				std::sort(cited.begin(), cited.end(), [](const entry_ref& a, const entry_ref& b) { return std::string(a.name) < std::string(b.name); });
				for (const entry_ref& ref : cited) {
					BMessage item;
					item.AddRef(sen::key::kTargetRef, &ref);
					item.AddString(sen::key::kItemId, (std::string("local:") + ref.name).c_str());
					item.AddInt32("schema:pageStart", 12);
					reply.AddMessage(sensei::key::kTargets, &item);
				}
				BMessage a1 = Pending("doi:10.1/a", "Work A", 46);
				BMessage a2 = Pending("doi:10.1/a", "Work A", 50);
				BMessage b = Pending("arxiv:2101.0001", "Work B", 3);
				reply.AddMessage(sensei::key::kTargets, &a1);
				reply.AddMessage(sensei::key::kTargets, &a2);
				reply.AddMessage(sensei::key::kTargets, &b);
			}
		} else if (result == B_OK) {
			Count(folder, "materialised", source.name);
			folder.CreateDirectory("made", NULL);
			BDirectory made(&folder, "made");
			BMessage item;
			for (int32 index = 0; message->FindMessage(sensei::key::kItems, index, &item) == B_OK; index++) {
				std::string key = item.GetString(sen::key::kItemId, "");
				if (key.compare(0, 5, "fail:") == 0)
					continue;
				std::string name = key;
				std::replace(name.begin(), name.end(), '/', '_');
				BFile file(&made, name.c_str(), B_CREATE_FILE | B_READ_WRITE);
				BNodeInfo(&file).SetType("text/plain");
				const char* title = item.GetString("dc:title", "");
				file.WriteAttr("dc:title", B_STRING_TYPE, 0, title, strlen(title) + 1);
				BEntry entry(&made, name.c_str());
				entry_ref ref;
				entry.GetRef(&ref);
				BMessage target;
				target.AddRef(sen::key::kTargetRef, &ref);
				target.AddString(sen::key::kItemId, key.c_str());
				reply.AddMessage(sensei::key::kTargets, &target);
			}
		}
		reply.AddInt32(sensei::key::kResult, result);
		message->SendReply(&reply, this);
		Quit();
	}
};

int
main()
{
	StubApp app;
	app.Run();
	return 0;
}
