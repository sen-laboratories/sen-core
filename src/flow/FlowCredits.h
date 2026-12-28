/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file FlowCredits.h
 * @brief SEN Flow: the end credits of a movie, read from a credits file in Markdown (the `.attribution.md` that Export writes beside an export, or one that
 * was edited or written by hand). Plain C++, no Haiku API.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sen {
namespace flow {

/** A line of the end credits; how large and in which colour it is drawn follows from the style. */
struct CreditLine {
	enum Style {
		kTitle,		///< `#`
		kHeading,	///< `##` and below
		kName,		///< the first column of a table row (what or who)
		kDetail,	///< the other columns of the row (credit, licence)
		kText,		///< a list item or a paragraph
		kGap		///< room between two blocks
	};
	Style		style;
	std::string	text;
};

/** Whether credits are read from an export (N-Quads or JSON-LD, which the SEN server reads) and not from a list of credits in Markdown. */
bool IsExportFile(const std::string& path);

/**
 * The lines of the credits in @p markdown, as they are to be read on a screen: links are their text, web addresses are left out, and so is what is meant for
 * whoever gets the data and not for who watches a movie (the sections "Before you pass it on", "Copies of publications" and "Files that are part of the
 * export", the time of the export, and the table columns that hold addresses or notes).
 *
 * The pictures come before the data sources: first those whose licence asks to be named ("Required attribution", with the address of the licence and a word on
 * how they were changed), then those in the public domain, a line for each.
 */
std::vector<CreditLine> ParseCredits(const std::string& markdown);

/**
 * How long the roll of a movie of this height takes when it is left to the text: a line needs about 12 seconds from the bottom edge to the top (90 pixels a
 * second in a picture that is 1080 high).
 * @p textHeight is the height of all lines as they are drawn, in pixels.
 */
float CreditsSeconds(float textHeight, float pictureHeight);

/**
 * How long the moving part of the credits gets, so that all of the credits are at most a fifth of the movie (a quarter of the flight): @p seconds is what the
 * text would take at its own pace, @p hold what the end stays after it (that time is not shortened). Never under 3 seconds, and never more than three times as
 * fast as its own pace, or a short flight would leave a long list unreadable (its credits are then more than a fifth). A flight of unknown length (0) has no
 * limit.
 */
float CappedCreditsSeconds(float seconds, float flightSeconds, float hold);

/** how long the movie takes to go to black at its end */
inline constexpr float kFadeSeconds = 1.5f;

/**
 * The speed of a roll in whole pixels a frame, at least one: with a fraction, every line is rounded to the pixels on its own and the lines ripple against each
 * other. @p faster rounds up (the time is a limit), else to the nearest.
 */
float WholeRollSpeed(float speed, bool faster);

/**
 * @p layer (black, with the text on it, one row higher than the picture) over @p frame, moved up by @p part / 256 of a pixel: between two pixels the two rows
 * are blended. Both are 4 bytes a pixel; where the layer is black the frame stays as it is.
 */
void BlendShifted(uint8_t* frame, std::size_t frameRow, const uint8_t* layer, std::size_t layerRow, int width, int height, int part);

/** Where a roll is, at one frame. */
struct RollPosition {
	float	offset;		///< how far it has gone, in pixels
	float	slowing;	///< 0 while it goes at its speed, up to 1 where it has stopped
};

/**
 * A roll of @p travel pixels in @p frames that goes at one speed and then slows down evenly over its last @p ease pixels until it stands: at frame @p frame
 * (from 0; it stays at the end afterwards).
 */
RollPosition CreditsRoll(float frame, float frames, float travel, float ease);

/** A row of the credits as it is drawn, for still pages: where it begins and ends from the top of all rows, and whether a page may begin with it. */
struct CreditSpan {
	float	top;
	float	bottom;
	bool	mayStart;	///< false: it stays with the row above (a credit with its picture, the first entry with its heading)
};

/**
 * The still pages of the credits (the other way to show them: they do not roll): the index of the first row of every page, for pages of at most @p room pixels.
 * A page begins where one may; rows that belong together and are higher than a page are split all the same.
 */
std::vector<std::size_t> CreditsPages(const std::vector<CreditSpan>& rows, float room);

/** How long a still page of this height stays when it is left to the text. */
float CreditsPageSeconds(float pageHeight, float pictureHeight);

}	// namespace flow
}	// namespace sen
