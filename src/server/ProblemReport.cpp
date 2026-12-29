/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "ProblemReport.h"

#include <sen/Sen.h>

#include <Directory.h>
#include <Entry.h>
#include <FindDirectory.h>
#include <Roster.h>
#include <String.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/spdlog.h>

namespace sen {
namespace report {

static const char* const kLogName = "sen_server.log";
/** the logs of the runs before this one, as the rotating log of spdlog names them */
static const char* const kOlderLogs[] = {"sen_server.1.log", "sen_server.2.log"};
static const char* const kOntologyLog = "ontologies-update.log";
/** the time of the newest debug report that the user was asked about */
static const char* const kSeenName = "last_crash";
static const size_t kLogSize = 1024 * 1024;

static const char* const kReportAddress = "semantic.extensions@gmail.com";
static const char* const kIssuePage = "https://github.com/sen-laboratories/sen-core/issues/new";
static const char* const kMailSignature = "application/x-vnd.Be-MAIL";
static const char* const kBrowserType = "application/x-vnd.Be.URL.https";


/** ~/config/settings/sen/<name>, the folder is made if it is missing */
static bool
SettingsFile(BPath* path, const char* name)
{
	if (find_directory(B_USER_SETTINGS_DIRECTORY, path) != B_OK || path->Append("sen") != B_OK)
		return false;
	create_directory(path->Path(), 0755);
	return path->Append(name) == B_OK;
}


/** the newest debug report of the server on the Desktop (the debugger of Haiku names them sen_server-<team>-debug-<date>.report); 0 if there is none */
static time_t
NewestCrash(BPath* found)
{
	BPath desktop;
	if (find_directory(B_DESKTOP_DIRECTORY, &desktop) != B_OK)
		return 0;
	BDirectory directory(desktop.Path());
	BEntry entry;
	time_t newest = 0;
	while (directory.GetNextEntry(&entry) == B_OK) {
		char name[B_FILE_NAME_LENGTH];
		time_t modified;
		if (entry.GetName(name) != B_OK || entry.GetModificationTime(&modified) != B_OK)
			continue;
		const BString text(name);
		if (!text.StartsWith("sen_server-") || !text.EndsWith(".report") || modified <= newest)
			continue;
		newest = modified;
		if (found != NULL)
			entry.GetPath(found);
	}
	return newest;
}


void
StartLog()
{
	BPath path;
	if (!SettingsFile(&path, kLogName))
		return;
	// (a second server that is started ends right away: it leaves the log of the one that runs alone)
	const team_id running = be_roster->TeamFor(sen::kServerSignature);
	if (running >= 0 && running != getpid())
		return;
	try {
		auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(path.Path(), kLogSize, 2, true);
		file->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
		spdlog::default_logger()->sinks().push_back(file);
		// (what was logged just before a crash is what matters: it must not wait in a buffer)
		spdlog::flush_on(spdlog::level::info);
	} catch (const spdlog::spdlog_ex& error) {
		spdlog::warn("no log file: {}", error.what());
	}
}


bool
FindNewCrash()
{
	BPath state;
	if (!SettingsFile(&state, kSeenName))
		return false;
	long long seen = -1;
	if (FILE* file = fopen(state.Path(), "r")) {
		if (fscanf(file, "%lld", &seen) != 1)
			seen = -1;
		fclose(file);
	}
	BPath crash;
	const long long newest = NewestCrash(&crash);
	if (seen >= 0 && newest <= seen)
		return false;
	FILE* file = fopen(state.Path(), "w");
	if (file == NULL)
		return false;	// (asking at every start would be worse than not asking)
	fprintf(file, "%lld\n", newest);
	fclose(file);
	if (seen < 0)
		return false;
	spdlog::warn("the server crashed before this start: {}", crash.Path());
	return true;
}


/** the versions of Haiku and of the packages of SEN */
static status_t
WriteSystemInfo(const char* path)
{
	FILE* file = fopen(path, "w");
	if (file == NULL)
		return B_ERROR;
	utsname system;
	if (uname(&system) == 0)
		fprintf(file, "%s %s %s %s\n\n", system.sysname, system.release, system.version, system.machine);
	const directory_which folders[] = {B_SYSTEM_PACKAGES_DIRECTORY, B_USER_PACKAGES_DIRECTORY};
	for (directory_which which : folders) {
		BPath packages;
		if (find_directory(which, &packages) != B_OK)
			continue;
		BDirectory directory(packages.Path());
		BEntry entry;
		while (directory.GetNextEntry(&entry) == B_OK) {
			char name[B_FILE_NAME_LENGTH];
			if (entry.GetName(name) != B_OK)
				continue;
			const BString package(name);
			if (package.StartsWith("sen_") || package.StartsWith("shoji-") || package.StartsWith("akita-") || package.StartsWith("haiku-"))
				fprintf(file, "%s\n", name);
		}
	}
	fclose(file);
	return B_OK;
}


/** the text in single quotes for a shell */
static BString
Quoted(const char* text)
{
	BString quoted(text);
	quoted.ReplaceAll("'", "'\\''");
	return BString("'") << quoted << "'";
}


status_t
Pack(BPath* archive)
{
	BPath desktop;
	status_t result = find_directory(B_DESKTOP_DIRECTORY, &desktop);
	if (result != B_OK)
		return result;
	const time_t now = time(NULL);
	char stamp[32];
	strftime(stamp, sizeof(stamp), "%Y-%m-%d %H.%M.%S", localtime(&now));
	result = archive->SetTo(desktop.Path(), (BString("SEN report ") << stamp << ".zip").String());
	if (result != B_OK)
		return result;

	spdlog::default_logger()->flush();
	BString command("zip -j -q ");
	command << Quoted(archive->Path());
	BPath path;
	const auto add = [&command](const char* file) {
		if (BEntry(file).Exists())
			command << " " << Quoted(file);
	};
	if (SettingsFile(&path, kLogName))
		add(path.Path());
	for (const char* name : kOlderLogs) {
		if (SettingsFile(&path, name))
			add(path.Path());
	}
	if (SettingsFile(&path, kOntologyLog))
		add(path.Path());
	BPath system;
	if (SettingsFile(&system, "system.txt") && WriteSystemInfo(system.Path()) == B_OK)
		add(system.Path());
	BPath crash;
	if (NewestCrash(&crash) > 0)
		add(crash.Path());

	const int status = ::system(command.String());
	if (system.InitCheck() == B_OK)
		BEntry(system.Path()).Remove();
	return status == 0 && BEntry(archive->Path()).Exists() ? B_OK : B_ERROR;
}


status_t
WriteMail(const BPath& archive)
{
	const BString to = BString("mailto:") << kReportAddress;
	const BString enclosure = BString("enclosure:") << archive.Path();
	const char* arguments[] = {
		to.String(), "-subject", "SEN server log", "-body", "What happened, and what were you doing right before?\n\n", enclosure.String()
	};
	const status_t result = be_roster->Launch(kMailSignature, 6, arguments);
	// (a Mail that runs gets the arguments, too)
	return result == B_ALREADY_RUNNING ? B_OK : result;
}


status_t
OpenIssue()
{
	const char* arguments[] = {kIssuePage};
	const status_t result = be_roster->Launch(kBrowserType, 1, arguments);
	return result == B_ALREADY_RUNNING ? B_OK : result;
}

}	// namespace report
}	// namespace sen
