/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Message.h>
#include <Path.h>
#include <SupportDefs.h>

#include <string>

namespace sen {
namespace library {

/**
 * The Library of a context: the folder where the entities that are made new go (see SenLibrary.h, sen::cmd::kContextLibrary).
 *
 * The Library of the default context is `~/Library`, that of another context `~/Library/<name>` (the folder of the context in it, next to the folders of the types); a context can name another folder in the attribute
 * `SEN:libraryPath` of its folder (an absolute path, or one that starts with `~/`). The folder of an entity type in it is named by the plural of the type (the
 * resource `SEN:PLURAL`, the slot `plural` of the root class Entity of the ontology), else by the short description of the type. The name of the Library folder in the home folder is the setting
 * `SEN:libraryName` (default `Library`).
 */

/** The name of the folder for an entity type: `People`. Empty for a type that is not an entity type (`entity/...`). */
std::string FolderNameOf(const char* mimeType);

/**
 * The folder that holds all Libraries: the Library folder in the home folder, as the setting `SEN:libraryName` names it (`~/Library` by default). The Library of the default context is this
 * folder itself, those of the other contexts are folders in it. The folder is not made.
 * @return B_OK, or the error of finding the home folder
 */
status_t Root(const BMessage& settings, BPath* root);

/**
 * A context was renamed: its Library, the folder with the old name in the root of the Libraries, gets the new name (the files in it stay what they are: the folder is moved, nothing is copied).
 * Nothing is moved for the default context (its Library is the root), for a context whose folder names its Library (`SEN:libraryPath`), or if the context had no Library.
 * @return B_OK if it was moved, B_ENTRY_NOT_FOUND if there was nothing to move, B_FILE_EXISTS if a folder with the new name is there already (nothing is touched), B_BAD_VALUE for names
 *         that are no names of contexts, else the error of moving the folder
 */
status_t Rename(const BMessage& settings, const char* from, const char* to);

/**
 * Finds (and makes) the Library of a context, or the folder of a type in it.
 * @param settings the settings of SEN (the current context is in them)
 * @param context the name of the context, NULL or empty: the current one
 * @param type an entity type, NULL: the Library itself
 * @param create make the folders that are missing
 * @param folder gets the path
 * @param contextUsed gets the name of the context
 * @return B_OK, B_ENTRY_NOT_FOUND (no such context), B_BAD_VALUE (not an entity type), or the error of making the folders
 */
status_t Resolve(const BMessage& settings, const char* context, const char* type, bool create, BPath* folder, std::string* contextUsed);

/**
 * Fills an empty Library with the folders of all entity types that are installed, each named by the plural of its type, so that a new context starts with the same skeleton as the others have
 * grown (and its menu in the Deskbar is not a dead end). A Library that has anything in it is left alone: a folder that the user removed is not made again.
 * @param library the folder of the Library (made already)
 * @return B_OK (also when nothing was to be done), or the error of making a folder
 */
status_t MakeSkeleton(const BPath& library);

}	// namespace library
}	// namespace sen
