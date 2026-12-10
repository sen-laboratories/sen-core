/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "CheckWindow.h"

#include "StatItem.h"

#include <Button.h>
#include <LayoutBuilder.h>
#include <OutlineListView.h>
#include <ScrollView.h>
#include <StringList.h>
#include <StringView.h>

#include <sen/Sen.h>

#include <spdlog/spdlog.h>

#include <vector>

namespace sen {
namespace ui {

static const uint32 kRunCheck = 'CWck';
static const uint32 kChecked = 'CWcd';
static const uint32 kActivate = 'CWac';
static const uint32 kRepair = 'CWrp';
static const uint32 kRepaired = 'CWrr';
static const uint32 kStep = 'CWst';


CheckWindow::CheckWindow()
	:
	BWindow(BRect(140, 140, 760, 560), "SEN Check & Repair", B_TITLED_WINDOW,
		B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fChecking(false),
	fRepairing(false),
	fWorker(new Worker("check SEN"))
{
	fList = new BOutlineListView("list", B_SINGLE_SELECTION_LIST);
	BScrollView* scroll = new BScrollView("scroll", fList, 0, false, true);
	scroll->SetExplicitMinSize(BSize(560, 340));
	fStatus = new BStringView("status", "");
	fCheck = new BButton("check", "Check again", new BMessage(kRunCheck));
	fRepair = new BButton("repair", "Repair", new BMessage(kRepair));
	fRepair->SetEnabled(false);

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(scroll)
		.AddGroup(B_HORIZONTAL)
			.Add(fStatus)
			.AddGlue()
			.Add(fRepair)
			.Add(fCheck)
		.End()
	.End();

	_Check();
}


CheckWindow::~CheckWindow()
{
	// (the worker quits when the check that it is running is done: the window does not wait for it)
	fWorker->Finish();
}


void
CheckWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kRunCheck:
			_Check();
			break;
		case kChecked:
			_Fill(message);
			break;
		case kStep:
		{
			const int32 level = message->GetInt32("level", 0);
			_Log(level, message->GetString("line", ""), level == 0, (stats::Mark)message->GetInt32("mark", (int32)stats::Mark::kNone));
			break;
		}
		case kRepair:
			_Repair();
			break;
		case kRepaired:
		{
			status_t status = message->GetInt32("status", B_ERROR);
			fRepairNote = "";
			if (status == B_OK)
				fRepairNote << stats::Plural(message->GetInt32(sen::key::kIndicesRepaired, 0), "index", "indices") << " made again ("
					<< stats::Plural(message->GetInt32(sen::key::kAttributesRewritten, 0), "attribute", "attributes") << " written again), "
					<< stats::Plural(message->GetInt32(sen::key::kDanglingRemoved, 0), "reference", "references") << " to deleted files removed. ";
			else
				fRepairNote << "The repair did not succeed: " << message->GetString(sen::key::kDetail, strerror(status)) << " ";
			// what the server did, line by line, and the check that follows below it
			BStringList lines;
			BString(message->GetString(sen::key::kDetail, "")).Split("\n", true, lines);
			for (int32 index = 0; index < lines.CountStrings(); index++)
				_Log(1, lines.StringAt(index));
			if (status == B_OK)
				_Log(1, stats::Plural(message->GetInt32(sen::key::kDanglingRemoved, 0), "reference", "references") << " to deleted files removed", false,
					stats::Mark::kOk);
			else
				_Log(1, "The repair did not succeed", false, stats::Mark::kError);
			fRepairing = false;
			_Check(true);
			break;
		}
		case kActivate:
			Activate();
			break;
		default:
			BWindow::MessageReceived(message);
	}
}


/** what the worker does: the check (the queries over all volumes), each step is sent to the window as it is done, then the result as a pointer */
static BMessage*
Check(const BMessenger& window)
{
	stats::CheckResult* result = new stats::CheckResult(stats::RunCheck([&window](int32 level, const BString& line, stats::Mark mark) {
		spdlog::info("check: {}", line.String());
		BMessage step(kStep);
		step.AddInt32("level", level);
		step.AddString("line", line);
		step.AddInt32("mark", (int32)mark);
		window.SendMessage(&step);
	}));

	BMessage* done = new BMessage(kChecked);
	done->AddPointer("result", result);
	return done;
}


/** what the worker does for the repair: it asks the server (the message of the script) and waits for the answer, which comes when the repair is done */
static BMessage*
Repair()
{
	BMessage request(sen::cmd::kRepairIndices);
	BMessage reply;
	// (a repair of a large volume can take minutes)
	status_t status = BMessenger(sen::kServerSignature).SendMessage(&request, &reply, 30 * 60 * 1000000LL, 30 * 60 * 1000000LL);

	BMessage* done = new BMessage(kRepaired);
	if (status == B_OK)
		status = reply.GetInt32(sen::key::kResult, B_ERROR);
	done->AddInt32("status", status);
	// (the report only for a repair that did not succeed: it says what is still wrong)
	done->AddString(sen::key::kDetail, reply.GetString(sen::key::kDetail, strerror(status)));
	done->AddInt32(sen::key::kIndicesRepaired, reply.GetInt32(sen::key::kIndicesRepaired, 0));
	done->AddInt32(sen::key::kAttributesRewritten, reply.GetInt32(sen::key::kAttributesRewritten, 0));
	done->AddInt32(sen::key::kDanglingRemoved, reply.GetInt32(sen::key::kDanglingRemoved, 0));
	return done;
}


void
CheckWindow::_Repair()
{
	if (fChecking || fRepairing)
		return;
	fRepairing = true;
	fCheck->SetEnabled(false);
	fRepair->SetEnabled(false);
	fStatus->SetText("Repairing" B_UTF8_ELLIPSIS);
	_Log(0, "Repairing the indices of SEN" B_UTF8_ELLIPSIS, true);
	if (fWorker->Post(Repair, BMessenger(this)) != B_OK) {
		fRepairing = false;
		fCheck->SetEnabled(true);
	}
}


void
CheckWindow::_Check(bool keepLog)
{
	if (fChecking)
		return;
	fChecking = true;
	fCheck->SetEnabled(false);
	fRepair->SetEnabled(false);
	fStatus->SetText("Checking" B_UTF8_ELLIPSIS);
	if (!keepLog)
		_Clear();

	// (the result of a window that is gone is freed here)
	const BMessenger window(this);
	status_t result = fWorker->Post([window]() { return Check(window); }, window, [](BMessage* message) {
		stats::CheckResult* checked = NULL;
		if (message->FindPointer("result", (void**)&checked) == B_OK)
			delete checked;
	});
	if (result != B_OK) {
		fChecking = false;
		fCheck->SetEnabled(true);
	}
}


void
CheckWindow::_Clear()
{
	std::vector<BListItem*> items;
	for (int32 index = 0; index < fList->FullListCountItems(); index++)
		items.push_back(fList->FullListItemAt(index));
	fList->MakeEmpty();
	for (BListItem* item : items)
		delete item;
}


void
CheckWindow::_Log(int32 level, const BString& line, bool bold, stats::Mark mark)
{
	StatItem* item = new StatItem(level, line, BString(), BString(), bold);
	switch (mark) {
		case stats::Mark::kOk:
			item->SetSymbol("\xe2\x9c\x94", (rgb_color){76, 175, 80, 255});		// check mark, light green
			break;
		case stats::Mark::kWarning:
			item->SetSymbol("\xe2\x9a\xa0", (rgb_color){230, 145, 0, 255});		// warning sign, orange
			break;
		case stats::Mark::kError:
			item->SetSymbol("\xe2\x9c\x96", (rgb_color){211, 47, 47, 255});		// cross, red
			break;
		case stats::Mark::kNone:
			if (level > 0)
				item->SetSymbol("", rgb_color());
			break;
	}
	fList->AddItem(item);
	// (the newest line stays in view)
	const BRect frame = fList->ItemFrame(fList->CountItems() - 1);
	if (frame.bottom > fList->Bounds().bottom)
		fList->ScrollTo(0, frame.bottom - fList->Bounds().Height());
}


void
CheckWindow::_Fill(BMessage* message)
{
	stats::CheckResult* result = NULL;
	if (message->FindPointer("result", (void**)&result) != B_OK || result == NULL)
		return;

	// the outcome ends the log, below what was done
	if (result->findings.empty())
		_Log(0, "No problems found", true, stats::Mark::kOk);
	else {
		stats::Mark worst = stats::Mark::kWarning;
		for (const stats::Finding& finding : result->findings) {
			if (finding.mark == stats::Mark::kError)
				worst = stats::Mark::kError;
		}
		_Log(0, stats::Plural((int32)result->findings.size(), "problem", "problems") << " found", true, worst);
		for (const stats::Finding& finding : result->findings) {
			_Log(1, finding.summary, true, finding.mark);
			for (const BString& detail : finding.details)
				_Log(2, detail);
		}
	}

	BString status(fRepairNote);
	fRepairNote = "";
	status << "Checked ";
	status << stats::Plural(result->objects, "SEN object", "SEN objects") << " on " << stats::Plural(result->volumes, "volume", "volumes")
		<< ": ";
	if (result->findings.empty())
		status << "no problems found";
	else
		status << stats::Plural((int32)result->findings.size(), "problem", "problems") << " found";
	fStatus->SetText(status.String());

	fRepair->SetEnabled(result->damagedIndices > 0 || result->danglingReferences > 0);
	delete result;
	fChecking = false;
	fCheck->SetEnabled(true);
}

}	// namespace ui
}	// namespace sen
