/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowCredits.h"

#include <cstdio>
#include <string>

using namespace sen::flow;

static int sFailures = 0;

#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			std::printf("FAIL line %d: %s\n", __LINE__, #condition); \
			sFailures++; \
		} \
	} while (0)


static bool
Has(const std::vector<CreditLine>& lines, CreditLine::Style style, const std::string& text)
{
	for (const CreditLine& line : lines) {
		if (line.style == style && line.text == text)
			return true;
	}
	return false;
}


static bool
Mentions(const std::vector<CreditLine>& lines, const std::string& text)
{
	for (const CreditLine& line : lines) {
		if (line.text.find(text) != std::string::npos)
			return true;
	}
	return false;
}


int
main()
{
	// (as Export writes it, see sento SenAttribution.h)
	const std::string file =
		"# Attribution: History\n\n"
		"- Shared by: A. Sharer\n"
		"- License of their own work: CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/)\n"
		"- Exported: 2026-12-22T17:56:05Z with SEN Server 1.0.0\n"
		"\n## Before you share\n\n- **Images without a recorded license: 1.** Check their rights before publishing.\n"
		"\n## Data sources\n\n| Source | License | Objects | What to know |\n|---|---|---|---|\n"
		"| [Wikidata](https://www.wikidata.org/) | [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) | 7 | Pictures differ. |\n"
		"| [Wikimedia Commons](https://commons.wikimedia.org/) | see the notes | 7 | Each file has its own license. |\n"
		"\n## Pictures and logos\n\n| Of | Picture | Credit | License |\n|---|---|---|---|\n"
		"| Ada \\| Lovelace | https://commons.wikimedia.org/wiki/Special:FilePath/Ada.jpg | A. Painter (Wikimedia Commons) | Public domain |\n"
		"| Paul | https://example.org/p.jpg | Wikidata | **not recorded** |\n"
		"\n## Publication copies (links)\n\n| Publication | Copy | License |\n|---|---|---|\n| A paper | https://example.org/a.pdf | not recorded |\n";
	const std::vector<CreditLine> lines = ParseCredits(file);
	CHECK(!lines.empty() && lines.front().style == CreditLine::kTitle && lines.front().text == "Credits: History");
	CHECK(lines.back().style != CreditLine::kGap);
	CHECK(Has(lines, CreditLine::kText, "Shared by: A. Sharer"));
	CHECK(Has(lines, CreditLine::kText, "License of their own work: CC BY 4.0"));
	CHECK(Has(lines, CreditLine::kHeading, "Data sources"));
	CHECK(Has(lines, CreditLine::kName, "Wikidata"));
	CHECK(Has(lines, CreditLine::kDetail, "CC0 1.0"));
	CHECK(Has(lines, CreditLine::kDetail, "each image under its own license"));
	CHECK(Has(lines, CreditLine::kHeading, "Public domain pictures"));
	CHECK(Has(lines, CreditLine::kText, "Ada | Lovelace \xe2\x80\x94 A. Painter (Wikimedia Commons)"));
	CHECK(Has(lines, CreditLine::kHeading, "Required attribution"));
	CHECK(Has(lines, CreditLine::kDetail, "Wikidata \xc2\xb7 license not recorded"));
	CHECK(!Mentions(lines, "http"));
	CHECK(!Mentions(lines, "Exported"));
	CHECK(!Mentions(lines, "Before you share"));
	CHECK(!Mentions(lines, "A paper"));
	CHECK(!Mentions(lines, "Pictures differ"));

	// (the pictures by what their licence asks for: before the data sources, the ones to be named first, with the address of the licence)
	const std::vector<CreditLine> grouped = ParseCredits("# Attribution\n\n- Shared by: not stated\n- License of their own work: none given\n"
		"\n## Data sources\n\n| Source | License |\n|---|---|\n| Wikidata | CC0 1.0 |\n"
		"\n## Pictures and logos\n\n| Of | Picture | Credit | License |\n|---|---|---|---|\n"
		"| Kurt | https://example.org/k.jpg | - | Public domain |\n"
		"| Doug | https://example.org/d.jpg | B. Shooter | [CC BY-SA 2.0](https://creativecommons.org/licenses/by-sa/2.0/) |\n");
	std::vector<std::string> headings;
	for (const CreditLine& line : grouped) {
		if (line.style == CreditLine::kHeading)
			headings.push_back(line.text);
	}
	CHECK(!grouped.empty() && grouped.front().style == CreditLine::kTitle && grouped.front().text == "Credits");
	CHECK(headings == std::vector<std::string>({"Required attribution", "Public domain pictures", "Data sources"}));
	CHECK(Has(grouped, CreditLine::kDetail, "B. Shooter \xc2\xb7 CC BY-SA 2.0 (creativecommons.org/licenses/by-sa/2.0)"));
	CHECK(Has(grouped, CreditLine::kText, "Kurt"));
	CHECK(Mentions(grouped, "cropped to a circle"));
	CHECK(!Mentions(grouped, "not stated"));
	CHECK(!Mentions(grouped, "none given"));
	CHECK(IsExportFile("/a/demo.sen.nq") && IsExportFile("demo.sen.jsonld") && !IsExportFile("demo.sen.nq.attribution.md") && !IsExportFile(".nq"));

	// (written by hand)
	const std::vector<CreditLine> own = ParseCredits("Thanks to the Haiku team\r\n\r\n## Music\r\n* [SEN Flow](https://example.org/(flow))\r\n");
	CHECK(own.size() == 5);
	CHECK(Has(own, CreditLine::kText, "Thanks to the Haiku team"));
	CHECK(Has(own, CreditLine::kHeading, "Music"));
	CHECK(Has(own, CreditLine::kText, "SEN Flow"));

	CHECK(ParseCredits("").empty());
	CHECK(ParseCredits("\n\n").empty());
	CHECK(CreditsSeconds(0, 720) >= 8.0f);
	CHECK(CreditsSeconds(1440, 720) == 36.0f);
	CHECK(CreditsSeconds(100, 0) == 0.0f);
	// (at most a fifth of the movie, the time at the end is not shortened)
	CHECK(CappedCreditsSeconds(50, 100, 2.5f) == 22.5f);
	CHECK(CappedCreditsSeconds(10, 100, 2.5f) == 10.0f);
	CHECK(CappedCreditsSeconds(50, 0, 2.5f) == 50.0f);
	CHECK(CappedCreditsSeconds(6, 10, 2.5f) == 3.0f);
	// (never more than three times as fast as its own pace: a short flight keeps a long list readable)
	CHECK(CappedCreditsSeconds(60, 10, 2.5f) == 20.0f);
	// (the roll goes in whole pixels, else the lines ripple)
	CHECK(WholeRollSpeed(2.75f, true) == 3.0f && WholeRollSpeed(2.75f, false) == 3.0f && WholeRollSpeed(1.2f, false) == 1.0f);
	CHECK(WholeRollSpeed(1.2f, true) == 2.0f && WholeRollSpeed(1.001f, true) == 1.0f && WholeRollSpeed(0.3f, false) == 1.0f);
	{
		// (between two rows of the layer the two are blended; black leaves the picture as it is)
		uint8_t layer[12] = {200, 200, 200, 255, 0, 0, 0, 255, 0, 0, 0, 255};
		uint8_t frame[8] = {10, 10, 10, 255, 10, 10, 10, 255};
		BlendShifted(frame, 4, layer, 4, 1, 2, 0);
		CHECK(frame[0] == 202 && frame[4] == 10);
		uint8_t half[8] = {0, 0, 0, 255, 0, 0, 0, 255};
		BlendShifted(half, 4, layer, 4, 1, 2, 128);
		CHECK(half[0] == 100 && half[4] == 0);
	}

	// (the roll: one speed, then slower until it stands where it ends; it starts and ends without a jump)
	CHECK(CreditsRoll(0, 100, 1000, 100).offset == 0.0f);
	CHECK(CreditsRoll(100, 100, 1000, 100).offset == 1000.0f && CreditsRoll(100, 100, 1000, 100).slowing == 1.0f);
	CHECK(CreditsRoll(500, 100, 1000, 100).offset == 1000.0f);
	CHECK(CreditsRoll(50, 100, 1000, 100).slowing == 0.0f);
	float previous = 0, step = 100;
	bool forward = true, slower = true;
	for (int frame = 1; frame <= 100; frame++) {
		const RollPosition at = CreditsRoll(static_cast<float>(frame), 100, 1000, 100);
		forward = forward && at.offset >= previous && at.offset <= 1000.001f;
		slower = slower && at.offset - previous <= step + 0.01f;
		step = at.offset - previous;
		previous = at.offset;
	}
	CHECK(forward);
	CHECK(slower);
	CHECK(step < 1.0f);

	// (still pages: a heading, then entries of a name and a credit, each 10 high)
	const std::vector<CreditSpan> rows = {{0, 10, true}, {10, 20, false}, {20, 30, false}, {30, 40, true}, {40, 50, false}, {50, 60, true}, {60, 70, false}};
	CHECK(CreditsPages({}, 100).empty());
	CHECK(CreditsPages(rows, 100) == std::vector<std::size_t>({0}));
	CHECK(CreditsPages(rows, 45) == std::vector<std::size_t>({0, 3}));
	CHECK(CreditsPages(rows, 30) == std::vector<std::size_t>({0, 3, 5}));
	// (a page that is too low for what belongs together: it is split)
	CHECK(CreditsPages(rows, 20) == std::vector<std::size_t>({0, 2, 3, 5}));
	CHECK(CreditsPageSeconds(10, 720) == 4.0f);
	CHECK(CreditsPageSeconds(720, 720) == 9.0f);

	std::printf("FlowCredits: %d failure(s)\n", sFailures);
	return sFailures == 0 ? 0 : 1;
}
