/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <String.h>
#include <Window.h>

#include "Worker.h"
#include "../stats/SenStats.h"

class BButton;
class BOutlineListView;
class BStringView;

namespace sen {
namespace ui {

/**
 * The window of the Check & Repair item of the Deskbar menu: the consistency check (what the command line does with --check): duplicate SEN:IDs, files
 * of types that are not installed, volumes without an index, damaged indices. The list is a log of what is done, a line as each step is done, also when all is in
 * order, with a symbol for how it turned out (in order, warning, error); the outcome ends it, a problem with the files that it is about below it. The check is run by a
 * worker (Worker.h). "Repair" (enabled when indices are damaged) asks the server to make them again with sen::cmd::kRepairIndices, the message that
 * the command line and the script repair-sen-indices.sh send, then checks again.
 */
class CheckWindow : public BWindow {
public:
					CheckWindow();
	virtual			~CheckWindow();

	virtual void	MessageReceived(BMessage* message);

private:
	/** @param keepLog  the log is continued (the check after a repair), not started again */
	void			_Check(bool keepLog = false);
	void			_Repair();
	/** Adds a line; one below a step, or one with a result, has room for its symbol. */
	void			_Log(int32 level, const BString& line, bool bold = false, stats::Mark mark = stats::Mark::kNone);
	void			_Fill(BMessage* result);
	void			_Clear();

	BOutlineListView*	fList;
	BStringView*		fStatus;
	BButton*			fCheck;
	BButton*			fRepair;
	bool				fChecking;
	bool				fRepairing;
	BString				fRepairNote;	///< what the last repair did, shown with the result of the check after it
	Worker*				fWorker;
};

}	// namespace ui
}	// namespace sen
