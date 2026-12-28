/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowCredits.h"

#include <algorithm>
#include <cmath>

namespace sen {
namespace flow {

namespace {

std::string
Trimmed(const std::string& text)
{
	const size_t first = text.find_first_not_of(" \t\r");
	if (first == std::string::npos)
		return std::string();
	return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}


bool
StartsWith(const std::string& text, const char* start)
{
	return text.rfind(start, 0) == 0;
}


bool
IsAddress(const std::string& text)
{
	return (StartsWith(text, "http://") || StartsWith(text, "https://") || StartsWith(text, "<http")) && text.find(' ') == std::string::npos;
}


/** `[text](url)` is its text, `**` and backslashes before punctuation go away, so does an address in parentheses */
std::string
Plain(const std::string& markdown)
{
	std::string text;
	for (size_t i = 0; i < markdown.size(); i++) {
		const char c = markdown[i];
		if (c == '\\' && i + 1 < markdown.size() && std::string("\\|[]()*_#`").find(markdown[i + 1]) != std::string::npos) {
			text += markdown[++i];
			continue;
		}
		if (c == '*' && i + 1 < markdown.size() && markdown[i + 1] == '*') {
			i++;
			continue;
		}
		if (c == '[') {
			// (the end of the text of a link; brackets inside it are counted)
			size_t close = i + 1;
			for (int depth = 1; close < markdown.size(); close++) {
				if (markdown[close] == '[')
					depth++;
				else if (markdown[close] == ']' && --depth == 0)
					break;
			}
			if (close + 1 < markdown.size() && markdown[close + 1] == '(') {
				// (the address may hold parentheses of its own)
				size_t end = close + 2;
				for (int depth = 1; end < markdown.size(); end++) {
					if (markdown[end] == '(')
						depth++;
					else if (markdown[end] == ')' && --depth == 0)
						break;
				}
				if (end < markdown.size()) {
					text += Plain(markdown.substr(i + 1, close - i - 1));
					i = end;
					continue;
				}
			}
		}
		if (c == '(' && (markdown.compare(i + 1, 7, "http://") == 0 || markdown.compare(i + 1, 8, "https://") == 0)) {
			const size_t end = markdown.find(')', i);
			if (end != std::string::npos) {
				while (!text.empty() && text.back() == ' ')
					text.pop_back();
				i = end;
				continue;
			}
		}
		text += c;
	}
	return Trimmed(text);
}


/** the cells of a row of a table; `\|` is a bar in a cell */
std::vector<std::string>
Cells(const std::string& row)
{
	std::vector<std::string> cells;
	std::string cell;
	for (size_t i = 1; i < row.size(); i++) {
		if (row[i] == '\\' && i + 1 < row.size()) {
			cell += row[i];
			cell += row[++i];
		} else if (row[i] == '|') {
			cells.push_back(Trimmed(cell));
			cell.clear();
		} else
			cell += row[i];
	}
	if (!Trimmed(cell).empty())
		cells.push_back(Trimmed(cell));
	return cells;
}

/** the address of the first link in a cell, without its scheme and the last slash: as it is said on a screen */
std::string
LinkOf(const std::string& cell)
{
	const size_t start = cell.find("](http");
	if (start == std::string::npos)
		return std::string();
	const size_t end = cell.find(')', start + 2);
	const size_t host = cell.find("://", start);
	if (end == std::string::npos || host == std::string::npos || host > end)
		return std::string();
	std::string link = cell.substr(host + 3, end - host - 3);
	if (!link.empty() && link.back() == '/')
		link.pop_back();
	return link;
}


bool
IsPublicDomain(const std::string& text)
{
	std::string lower = text;
	for (char& c : lower) {
		if (c >= 'A' && c <= 'Z')
			c = static_cast<char>(c - 'A' + 'a');
	}
	return lower.find("public domain") != std::string::npos || lower.rfind("cc0", 0) == 0;
}


/** a row of the table of pictures */
struct PictureCredit {
	std::string	of, credit, license, link;
};


/** the two groups of pictures, as lines */
std::vector<CreditLine>
PictureLines(const std::vector<PictureCredit>& pictures)
{
	std::vector<CreditLine> required, free;
	for (const PictureCredit& picture : pictures) {
		if (IsPublicDomain(picture.license) || (picture.license == "see the credit" && IsPublicDomain(picture.credit))) {
			free.push_back({CreditLine::kText, picture.of + (picture.credit.empty() ? "" : " \xe2\x80\x94 " + picture.credit)});
			continue;
		}
		std::string license = picture.license;
		if (license == "not recorded")
			license = "licence not recorded";
		else if (license == "see the credit")
			license.clear();
		std::string detail = picture.credit;
		if (!license.empty())
			detail += (detail.empty() ? "" : " \xc2\xb7 ") + license;
		if (!picture.link.empty())
			detail += " (" + picture.link + ")";
		required.push_back({CreditLine::kName, picture.of});
		if (!detail.empty())
			required.push_back({CreditLine::kDetail, detail});
	}

	std::vector<CreditLine> lines;
	auto group = [&lines](const char* heading, const std::vector<CreditLine>& entries, const char* note) {
		if (entries.empty())
			return;
		lines.push_back({CreditLine::kHeading, heading});
		lines.push_back({CreditLine::kGap, std::string()});
		if (note != nullptr) {
			lines.push_back({CreditLine::kText, note});
			lines.push_back({CreditLine::kGap, std::string()});
		}
		lines.insert(lines.end(), entries.begin(), entries.end());
		lines.push_back({CreditLine::kGap, std::string()});
	};
	group("Required attribution", required, "Changed: pictures are shown scaled down and cropped to a circle.");
	group("Public domain pictures", free, nullptr);
	return lines;
}

}	// namespace


bool
IsExportFile(const std::string& path)
{
	auto ends = [&path](const char* end) {
		const std::string suffix(end);
		return path.size() > suffix.size() && path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0;
	};
	return ends(".nq") || ends(".jsonld");
}


std::vector<CreditLine>
ParseCredits(const std::string& markdown)
{
	std::vector<CreditLine> lines;
	auto add = [&lines](CreditLine::Style style, const std::string& text) {
		if (!text.empty())
			lines.push_back({style, text});
	};
	auto gap = [&lines]() {
		if (!lines.empty() && lines.back().style != CreditLine::kGap)
			lines.push_back({CreditLine::kGap, std::string()});
	};

	bool skipping = false;			// in a section that is not for the screen
	bool table = false;				// the header of a table has been read
	std::vector<bool> shown;		// its columns that are shown
	bool pictures = false;			// in the section of the pictures, whose rows are shown in groups
	std::vector<std::string> header;
	std::vector<PictureCredit> credits;
	size_t start = 0;
	while (start <= markdown.size()) {
		size_t end = markdown.find('\n', start);
		if (end == std::string::npos)
			end = markdown.size();
		const std::string line = Trimmed(markdown.substr(start, end - start));
		start = end + 1;

		if (line.empty()) {
			table = false;
			gap();
			continue;
		}
		if (line[0] == '#') {
			const size_t level = line.find_first_not_of('#');
			std::string text = level == std::string::npos ? std::string() : Plain(line.substr(level));
			table = false;
			skipping = level > 1 && (StartsWith(text, "Before you pass it on") || StartsWith(text, "Copies of publications")
				|| StartsWith(text, "Files that are part"));
			pictures = level > 1 && StartsWith(text, "Pictures and logos");
			if (skipping || pictures)
				continue;
			gap();
			if (level == 1) {
				// (on a screen they are the credits of the movie)
				if (text == "Attribution")
					text = "Credits";
				else if (StartsWith(text, "Attribution: "))
					text = "Credits: " + text.substr(13);
				add(CreditLine::kTitle, text);
			} else
				add(CreditLine::kHeading, text);
			gap();
			continue;
		}
		if (skipping)
			continue;
		if (line[0] == '|') {
			const std::vector<std::string> cells = Cells(line);
			if (!table) {
				table = true;
				shown.clear();
				header.clear();
				for (const std::string& cell : cells)
					header.push_back(Plain(cell));
				for (const std::string& cell : cells) {
					const std::string name = Plain(cell);
					shown.push_back(name != "Picture" && name != "Copy" && name != "Objects" && name != "What to know");
				}
				continue;
			}
			if (line.find_first_not_of("|-: \t") == std::string::npos)
				continue;	// (the line under the header)
			if (pictures) {
				PictureCredit picture;
				for (size_t i = 0; i < cells.size() && i < header.size(); i++) {
					const std::string text = Plain(cells[i]) == "-" ? std::string() : Plain(cells[i]);
					if (header[i] == "Of")
						picture.of = text;
					else if (header[i] == "Credit")
						picture.credit = text;
					else if (header[i] == "Licence") {
						picture.license = text;
						picture.link = LinkOf(cells[i]);
					}
				}
				if (!picture.of.empty())
					credits.push_back(picture);
				continue;
			}
			std::string name, detail;
			for (size_t i = 0; i < cells.size(); i++) {
				if (i < shown.size() && !shown[i])
					continue;
				std::string text = Plain(cells[i]);
				if (text.empty() || text == "-" || IsAddress(text))
					continue;
				if (text == "not recorded")
					text = "licence not recorded";
				else if (text == "see the notes")
					text = "each picture under its own licence";
				if (name.empty())
					name = text;
				else
					detail += (detail.empty() ? "" : " \xc2\xb7 ") + text;
			}
			add(CreditLine::kName, name);
			add(CreditLine::kDetail, detail);
			continue;
		}
		table = false;
		std::string text = line;
		if (StartsWith(text, "- ") || StartsWith(text, "* "))
			text = text.substr(2);
		text = Plain(text);
		// (what was not said is not shown)
		if (text != "Shared by: not stated" && text != "Licence of their own work: none given" && !StartsWith(text, "Exported: ") && !IsAddress(text))
			add(CreditLine::kText, text);
	}
	// (the pictures before the data sources)
	const std::vector<CreditLine> block = PictureLines(credits);
	if (!block.empty()) {
		size_t at = 0;
		while (at < lines.size() && lines[at].style != CreditLine::kHeading)
			at++;
		if (at == lines.size())
			gap();
		at = std::min(at, lines.size());
		lines.insert(lines.begin() + at, block.begin(), block.end());
	}
	while (!lines.empty() && lines.back().style == CreditLine::kGap)
		lines.pop_back();
	return lines;
}


float
CreditsSeconds(float textHeight, float pictureHeight)
{
	if (pictureHeight <= 0)
		return 0;
	// (the roll goes from below the picture until the last line has left it at the top)
	return std::max(8.0f, 12.0f * (textHeight + pictureHeight) / pictureHeight);
}


float
CappedCreditsSeconds(float seconds, float flightSeconds, float hold)
{
	if (flightSeconds <= 0)
		return seconds;
	return std::min(seconds, std::max({3.0f, flightSeconds / 4 - hold, seconds / 3}));
}


float
WholeRollSpeed(float speed, bool faster)
{
	return std::max(1.0f, faster ? std::ceil(speed - 0.05f) : std::floor(speed + 0.5f));
}


void
BlendShifted(uint8_t* frame, std::size_t frameRow, const uint8_t* layer, std::size_t layerRow, int width, int height, int part)
{
	for (int y = 0; y < height; y++) {
		uint8_t* to = frame + y * frameRow;
		const uint8_t* upper = layer + y * layerRow;
		const uint8_t* lower = upper + layerRow;
		for (int x = 0; x < width; x++, to += 4, upper += 4, lower += 4) {
			int colour[3], cover = 0;
			for (int i = 0; i < 3; i++) {
				colour[i] = (upper[i] * (256 - part) + lower[i] * part) >> 8;
				cover = std::max(cover, colour[i]);
			}
			if (cover == 0)
				continue;
			for (int i = 0; i < 3; i++)
				to[i] = static_cast<uint8_t>(std::min(255, colour[i] + to[i] * (255 - cover) / 255));
		}
	}
}


RollPosition
CreditsRoll(float frame, float frames, float travel, float ease)
{
	ease = std::max(0.0f, std::min(ease, travel / 2));
	if (frame >= frames || frames <= 0 || travel <= 0)
		return {travel, 1.0f};
	// (slowing down takes twice as long as the same way at the full speed)
	const float speed = (travel + ease) / frames;
	const float cruise = (travel - ease) / speed;
	if (frame <= cruise || ease <= 0)
		return {speed * frame, 0.0f};
	const float duration = 2 * ease / speed;
	const float since = frame - cruise;
	return {travel - ease + speed * since - speed * since * since / (2 * duration), std::min(1.0f, since / duration)};
}


std::vector<std::size_t>
CreditsPages(const std::vector<CreditSpan>& rows, float room)
{
	std::vector<std::size_t> pages;
	if (rows.empty())
		return pages;
	std::size_t start = 0;
	pages.push_back(start);
	for (std::size_t i = 1; i < rows.size(); i++) {
		if (rows[i].bottom - rows[start].top <= room)
			continue;
		// (the last row up to this one that a page may begin with)
		std::size_t next = i;
		while (next > start && !rows[next].mayStart)
			next--;
		if (next == start)
			next = i;
		start = next;
		pages.push_back(start);
		i = start;		// (the rows after it count for the new page)
	}
	return pages;
}


float
CreditsPageSeconds(float pageHeight, float pictureHeight)
{
	if (pictureHeight <= 0)
		return 0;
	return std::max(4.0f, 9.0f * pageHeight / pictureHeight);
}

}	// namespace flow
}	// namespace sen
