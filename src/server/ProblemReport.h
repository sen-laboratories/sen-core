/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file ProblemReport.h
 * @brief The log of the server, and the report of a problem that the user can send: the logs (and the debug report of a crash) packed into one file on the Desktop.
 *
 * Nothing is sent by the server: it writes the file, and opens a message in Mail or a new issue in the browser for the user to send.
 */

#include <Path.h>
#include <SupportDefs.h>

namespace sen {
namespace report {

/** Logs go to the terminal and to ~/config/settings/sen/sen_server.log. Each start of the server begins a new file and keeps the two before (sen_server.1.log has the run before). */
void StartLog();

/**
 * True, once, if there is a debug report of a crash of the server (sen_server-*.report on the Desktop, written by the debugger of Haiku) that is newer than the ones of earlier starts.
 * What is on the Desktop at the first start of all is not new.
 */
bool FindNewCrash();

/** Packs the logs, the newest debug report of a crash if there is one, and the versions of Haiku and the packages of SEN into a zip file on the Desktop. */
status_t Pack(BPath* archive);

/** A new message in Mail to the makers of SEN with @p archive attached. */
status_t WriteMail(const BPath& archive);

/** A new issue of SEN in the web browser; the user attaches the file. */
status_t OpenIssue();

}	// namespace report
}	// namespace sen
