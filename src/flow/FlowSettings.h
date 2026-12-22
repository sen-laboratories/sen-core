/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#pragma once

#include <File.h>
#include <FindDirectory.h>
#include <Message.h>
#include <Path.h>
#include <Point.h>
#include <Rect.h>

#include <string>

namespace sen {
namespace flow {

/**
 * What Flow remembers between two starts, as Haiku programs keep their settings: one BMessage with typed fields, flattened into a file of the settings folder
 * (`~/config/settings/sen/flow`). The fields: `theme` (int32, chosen with a number key), `sound` (bool), `cycle` (bool, a new theme with every Context), `window` (BRect),
 * `full_screen` (bool), and for the dialog of the movie `movie_length`, `movie_rate`, `movie_width`, `movie_time_frame` (int32), `movie_format`, `movie_file` (string),
 * `movie_music` (bool), `movie_window` (BPoint), and for the end credits `movie_credits` (bool), `movie_credits_rolling` (bool) and
 * `movie_credits_seconds` (int32, 0 = at reading speed). A field that Flow does not know stays in the message when it writes.
 */
inline bool
FlowSettingsPath(BPath* path)
{
	return find_directory(B_USER_SETTINGS_DIRECTORY, path) == B_OK && path->Append("sen/flow") == B_OK;
}


inline BMessage
ReadFlowSettings()
{
	BMessage settings;
	BPath path;
	if (FlowSettingsPath(&path)) {
		BFile file(path.Path(), B_READ_ONLY);
		if (file.InitCheck() != B_OK || settings.Unflatten(&file) != B_OK)
			settings.MakeEmpty();
	}
	return settings;
}


inline void
WriteFlowSettings(const BMessage& settings)
{
	BPath path;
	if (!FlowSettingsPath(&path))
		return;
	BFile file(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() == B_OK)
		settings.Flatten(&file);
}


inline int32
GetFlowInt(const char* name, int32 fallback)
{
	return ReadFlowSettings().GetInt32(name, fallback);
}


inline bool
GetFlowBool(const char* name, bool fallback)
{
	return ReadFlowSettings().GetBool(name, fallback);
}


inline std::string
GetFlowString(const char* name)
{
	return ReadFlowSettings().GetString(name, "");
}


/** a rectangle, or false if there is none */
inline bool
GetFlowRect(const char* name, BRect* rect)
{
	return ReadFlowSettings().FindRect(name, rect) == B_OK;
}


inline bool
GetFlowPoint(const char* name, BPoint* point)
{
	return ReadFlowSettings().FindPoint(name, point) == B_OK;
}


inline void
SetFlowInt(const char* name, int32 value)
{
	BMessage settings = ReadFlowSettings();
	settings.RemoveName(name);
	settings.AddInt32(name, value);
	WriteFlowSettings(settings);
}


inline void
SetFlowBool(const char* name, bool value)
{
	BMessage settings = ReadFlowSettings();
	settings.RemoveName(name);
	settings.AddBool(name, value);
	WriteFlowSettings(settings);
}


inline void
SetFlowString(const char* name, const std::string& value)
{
	BMessage settings = ReadFlowSettings();
	settings.RemoveName(name);
	settings.AddString(name, value.c_str());
	WriteFlowSettings(settings);
}


inline void
SetFlowRect(const char* name, BRect value)
{
	BMessage settings = ReadFlowSettings();
	settings.RemoveName(name);
	settings.AddRect(name, value);
	WriteFlowSettings(settings);
}


inline void
SetFlowPoint(const char* name, BPoint value)
{
	BMessage settings = ReadFlowSettings();
	settings.RemoveName(name);
	settings.AddPoint(name, value);
	WriteFlowSettings(settings);
}

}	// namespace flow
}	// namespace sen
