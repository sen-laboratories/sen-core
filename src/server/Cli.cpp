/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "Cli.h"
#include "../relations/SenDuplicates.h"

#include "../migrations/Migrations.h"
#include "../stats/SenStats.h"
#include "../stats/SenIndices.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include <File.h>
#include <FindDirectory.h>
#include <Message.h>
#include <Messenger.h>
#include <Path.h>
#include <Roster.h>
#include <String.h>

#include <sen/Sen.h>
#include <sen/SenLibrary.h>

using namespace sen::stats;

namespace {

/** The number of characters (not bytes) of a text: the width of it in a terminal, for the columns. */
int32
Width(const BString& text)
{
	return text.CountChars();
}

/** The types of a group as a tree, in three columns: the name of the type (as people read it), the type, and the number of files. */
void
PrintTypeTree(const TypeGroup& group)
{
	printf("%s  %s \xc2\xb7 %s\n", group.supertype.String(), Plural((int32)group.types.size(), "type", "types").String(),
		Plural(group.files, "file", "files").String());

	// the rows with the lines of the tree in front, then the columns can be aligned
	struct Row {
		BString		tree;	// the lines of the ancestors and this branch
		BString		name;
		BString		type;
		int32		files;
	};
	std::vector<Row> rows;
	struct Collector {
		const TypeGroup& group;
		std::vector<Row>* rows;
		void Collect(size_t index, const BString& prefix, bool last) const
		{
			const TypeNode& node = group.types[index];
			Row row;
			row.tree = prefix;
			row.tree << (last ? "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80 " : "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80 ");
			row.name = node.name;
			row.type = node.subtype;
			row.files = node.files;
			rows->push_back(row);

			BString childPrefix(prefix);
			childPrefix << (last ? "    " : "\xe2\x94\x82   ");
			for (size_t child = 0; child < node.children.size(); child++)
				Collect(node.children[child], childPrefix, child + 1 == node.children.size());
		}
	} collector{group, &rows};
	for (size_t root = 0; root < group.roots.size(); root++)
		collector.Collect(group.roots[root], BString(), root + 1 == group.roots.size());

	int32 nameWidth = 0, typeWidth = 0, countWidth = 1;
	for (const Row& row : rows) {
		nameWidth = std::max(nameWidth, Width(row.tree) + Width(row.name));
		typeWidth = std::max(typeWidth, Width(row.type));
		BString count;
		count << row.files;
		countWidth = std::max(countWidth, Width(count));
	}
	for (const Row& row : rows) {
		printf("%s%s", row.tree.String(), row.name.String());
		for (int32 pad = Width(row.tree) + Width(row.name); pad < nameWidth + 2; pad++)
			putchar(' ');
		printf("%s", row.type.String());
		for (int32 pad = Width(row.type); pad < typeWidth + 2; pad++)
			putchar(' ');
		printf("%*d\n", (int)countWidth, (int)row.files);
	}
}


// ---- the commands

int
Version()
{
	printf("%s\n", VersionLine().String());
	return 0;
}

int
Info()
{
	Overview overview = GatherOverview();
	printf("%s\n", overview.version.String());
	printf("Server     %s\n", overview.serverRunning ? "running" : "not running");

	BString perVolume, notCounted;
	for (const VolumeObjects& volume : overview.volumes) {
		BString& list = volume.indexed ? perVolume : notCounted;
		if (volume.indexed && volume.objects == 0)
			continue;
		if (!list.IsEmpty())
			list << ", ";
		list << volume.name;
		if (volume.indexed)
			list << " " << volume.objects;
	}
	printf("Objects    %d", (int)overview.objects);
	if (!perVolume.IsEmpty())
		printf("  (%s)", perVolume.String());
	printf("\n");
	if (!notCounted.IsEmpty())
		printf("           not counted, no index for SEN:ID (see create-sen-indices.sh): %s\n", notCounted.String());

	printf("Types      %s\n", TypesSummary(overview).String());
	printf("Relations  %d\n", (int)overview.relations);
	return 0;
}

int
Types()
{
	std::vector<BString> notes;
	std::vector<TypeGroup> groups = GatherTypes(&notes);

	for (size_t group = 0; group < groups.size(); group++) {
		if (group > 0)
			printf("\n");
		if (groups[group].types.empty())
			printf("%s  no types installed\n", groups[group].supertype.String());
		else
			PrintTypeTree(groups[group]);
	}

	for (const BString& name : notes)
		printf("\nVolume %s cannot query the type of files: only its files with a SEN:ID are counted.\n", name.String());
	return 0;
}

int
Check()
{
	CheckResult result = RunCheck();
	printf("Checked %s on %s.\n", Plural(result.objects, "SEN object", "SEN objects").String(),
		Plural(result.volumes, "volume", "volumes").String());

	for (const Finding& finding : result.findings) {
		printf("PROBLEM: %s\n", finding.summary.String());
		for (const BString& detail : finding.details)
			printf("    %s\n", detail.String());
	}

	if (result.findings.empty())
		printf("No problems found.\n");
	else
		printf("%s found.\n", Plural((int32)result.findings.size(), "problem", "problems").String());
	return result.findings.empty() ? 0 : 1;
}

/**
 * The changes to the data of the user that the steps in Migrations.h make: which are done, which are still to do. Without the server running, they are run;
 * with --dry-run they are only counted. (The server runs them itself when it starts.)
 * @return 0, or 1 if a step could not change everything
 */
int MigrateOptional(const char* word, bool dryRun);

int
Migrate(bool dryRun, const char* type)
{
	// "sen migrate person": one of the steps that the user decides on, for the files of that type (the server asks first, this is asking for it)
	if (type != NULL)
		return MigrateOptional(type, dryRun);

	if (!dryRun && be_roster->IsRunning(sen::kServerSignature)) {
		fprintf(stderr, "The SEN server is running: it runs the steps itself when it starts (stop it with 'sen stop' to run them here), --dry-run only counts.\n");
		return 1;
	}

	sen::migration::VersionStore store = sen::migration::SettingsFileStore();
	printf("Data version %d, current %d.\n", (int) store.read(), (int) sen::migration::Steps().back().version);

	bool failed = false;
	for (const sen::migration::Report& report : sen::migration::Run(store, dryRun)) {
		BString state;
		if (report.wasDone)
			state = "done";
		else if (report.counts.failed > 0)
			state << (int) report.counts.failed << " could not be changed, will be tried again";
		else if (dryRun)
			state << (report.counts.changed == 0 ? BString("nothing to change") : BString() << (int) report.counts.changed << " to change");
		else
			state << (report.counts.changed == 0 ? BString("nothing to change") : BString() << (int) report.counts.changed << " changed") << ", done";
		printf("  %d %-20s %s: %s\n", (int) report.step->version, report.step->name, report.step->what, state.String());
		failed = failed || report.counts.failed > 0;
	}

	// the steps that the user decides on: what they would do, and what the user said
	BMessage settings;
	{
		BPath path;
		if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) == B_OK && path.Append("sen") == B_OK && path.Append(sen::config::kSettingsFile) == B_OK) {
			BFile file(path.Path(), B_READ_ONLY);
			if (file.InitCheck() == B_OK)
				settings.Unflatten(&file);
		}
	}
	for (const sen::migration::OptionalStep& step : sen::migration::OptionalSteps()) {
		const int32 state = settings.GetInt32((BString(sen::migration::kOptionalPrefix) << step.name).String(), sen::migration::kOptionalToAsk);
		BString text;
		if (state == sen::migration::kOptionalDone)
			text = "done";
		else {
			sen::migration::Counts counts = step.run(true);
			text << (int) counts.changed << " to change, " << (state == sen::migration::kOptionalDeclined ? "declined (the server does not ask)" : "the server asks");
		}
		printf("  - %-20s %s: %s\n", step.name, step.what, text.String());
	}
	return failed ? 1 : 0;
}

/**
 * An optional step, run on request ("sen migrate person", "sen migrate application/x-person"): who asks for it has said yes, whatever the server was told. It
 * counts with --dry-run, and it does not matter whether the server is running (it only adds).
 */
int
MigrateOptional(const char* word, bool dryRun)
{
	for (const sen::migration::OptionalStep& step : sen::migration::OptionalSteps()) {
		if (!sen::migration::NamesOptionalStep(step, word))
			continue;
		sen::migration::Counts counts = step.run(dryRun);
		printf("%s (%s): %d %s%s\n", step.name, step.type, (int) counts.changed, dryRun ? "to change" : "changed", counts.failed > 0 ? ", some could not be changed" : "");
		return counts.failed > 0 ? 1 : 0;
	}

	fprintf(stderr, "no migration for '%s'. There is one for:", word);
	for (const sen::migration::OptionalStep& step : sen::migration::OptionalSteps())
		fprintf(stderr, " %s (%s)", step.shortName, step.type);
	fprintf(stderr, "\n");
	return 2;
}

/** `--library [--create] [--context <name>] [<type>]`: where new entities go; the type is an entity type or a short name (person, book, movie) */
int
Library(int argc, char* argv[])
{
	bool create = false;
	const char* context = NULL;
	BString type;
	for (int i = 2; i < argc; i++) {
		if (strcmp(argv[i], "--create") == 0)
			create = true;
		else if (strcmp(argv[i], "--context") == 0 && i + 1 < argc)
			context = argv[++i];
		else if (strchr(argv[i], '/') != NULL)
			type = argv[i];
		else
			type << "entity/x-vnd.sen-labs.entity." << argv[i];
	}
	BString path;
	status_t result = sen::library::PathFor(type.IsEmpty() ? NULL : type.String(), &path, context, create);
	if (result == B_NAME_NOT_FOUND) {
		fprintf(stderr, "the SEN server is not running.\n");
		return 1;
	}
	if (result != B_OK) {
		fprintf(stderr, "no Library: %s\n", strerror(result));
		return 1;
	}
	printf("%s\n", path.String());
	return 0;
}


/**
 * `--repair [--force] [--deep]`: make the indices of SEN that are damaged again (see SenIndices.h). The running server does it when it is asked with
 * sen::cmd::kRepairIndices (it knows what it writes itself); without a server it is done here.
 * @return 0 if all indices are in order now, 1 if not
 */
int
Repair(int argc, char* argv[])
{
	bool force = false;
	bool deep = false;
	for (int i = 2; i < argc; i++) {
		if (strcmp(argv[i], "--force") == 0)
			force = true;
		else if (strcmp(argv[i], "--deep") == 0)
			deep = true;
		else {
			fprintf(stderr, "unknown argument '%s'\n", argv[i]);
			return 2;
		}
	}

	if (be_roster->IsRunning(sen::kServerSignature)) {
		BMessage request(sen::cmd::kRepairIndices);
		request.AddBool(sen::key::kForce, force);
		request.AddBool(sen::key::kDeep, deep);
		BMessage reply;
		// (a deep repair of a large volume takes minutes)
		status_t result = BMessenger(sen::kServerSignature).SendMessage(&request, &reply, 30 * 60 * 1000000LL, 30 * 60 * 1000000LL);
		if (result != B_OK) {
			fprintf(stderr, "the SEN server did not answer: %s\n", strerror(result));
			return 1;
		}
		printf("%s", reply.GetString(sen::key::kDetail, ""));
		const int32 copies = reply.GetInt32(sen::key::kDuplicatesResolved, 0);
		if (copies > 0)
			printf("%d cop%s made new objects (they shared a SEN:ID with an older file)\n", (int)copies, copies == 1 ? "y" : "ies");
		const int32 dangling = reply.GetInt32(sen::key::kDanglingRemoved, 0);
		if (dangling > 0)
			printf("%d reference%s to deleted files removed\n", (int)dangling, dangling == 1 ? "" : "s");
		return reply.GetInt32(sen::key::kResult, B_ERROR) == B_OK ? 0 : 1;
	}

	printf("(the SEN server is not running: repairing here)\n");
	RepairResult result;
	status_t status = RepairIndices(&result, force, deep, [](const BString& line) { printf("%s\n", line.String()); fflush(stdout); });
	if (status == B_OK) {
		// (the copies that share an id: the oldest file is the object; the references to deleted files need the server, which does it)
		int32 copies = 0;
		for (const std::string& id : RunCheck().duplicateIds)
			copies += sen::duplicates::Resolve(id.c_str());
		if (copies > 0)
			printf("%d cop%s made new objects (they shared a SEN:ID with an older file)\n", (int)copies, copies == 1 ? "y" : "ies");
	}
	return status == B_OK ? 0 : 1;
}


void
Usage(FILE* out, const char* program)
{
	fprintf(out,
		"usage: %s [option]\n"
		"Without an option the SEN server is started. Options:\n"
		"  --version  the name and version of the server\n"
		"  --info     an overview: SEN objects, types and relations installed\n"
		"  --types    the installed types and relations as a tree, with the number of files of each\n"
		"  --check    look for inconsistencies: duplicate SEN:IDs, files of types that are not installed, missing or damaged indices, references to files that are gone\n"
		"  --repair [--force] [--deep]  make the indices of SEN that are damaged again (a query that does not find files that have the attribute): remove, create,\n"
		"             write the attributes of the SEN objects again; --force all indices, --deep every file of the volumes (slow); the server does it if it runs\n"
		"  --migrate  make the data of the user what this version expects (renamed relation types...): the steps that are done and to do\n"
		"             (--migrate --dry-run only counts; the server runs the steps itself when it starts)\n"
		"  --migrate <type>  a change that adds to what other programs keep, for the files of a type (a short name like person, or application/x-person):\n"
		"             the server asks the user first, this is asking for it (--migrate --dry-run <type> counts)\n"
		"  --library [--create] [--context <name>] [<type>]  where new entities go: the Library of a context (the current one), or the folder of an\n"
		"             entity type in it (a type like entity/x-vnd.sen-labs.entity.person, or person, book, movie); needs the server\n"
		"  --help     this text\n",
		program);
}

}	// namespace


int
RunCommandLine(int argc, char* argv[])
{
	if (argc < 2)
		return -1;

	const char* option = argv[1];
	if (strcmp(option, "--version") == 0)
		return Version();
	if (strcmp(option, "--info") == 0)
		return Info();
	if (strcmp(option, "--types") == 0)
		return Types();
	if (strcmp(option, "--check") == 0)
		return Check();
	if (strcmp(option, "--repair") == 0)
		return Repair(argc, argv);
	if (strcmp(option, "--library") == 0)
		return Library(argc, argv);
	if (strcmp(option, "--migrate") == 0) {
		// (--dry-run and the name of a type, in any order)
		bool dryRun = false;
		const char* type = NULL;
		for (int i = 2; i < argc; i++) {
			if (strcmp(argv[i], "--dry-run") == 0)
				dryRun = true;
			else
				type = argv[i];
		}
		return Migrate(dryRun, type);
	}
	if (strcmp(option, "--help") == 0 || strcmp(option, "-h") == 0) {
		Usage(stdout, argv[0]);
		return 0;
	}

	fprintf(stderr, "unknown option '%s'\n", option);
	Usage(stderr, argv[0]);
	return 2;
}
