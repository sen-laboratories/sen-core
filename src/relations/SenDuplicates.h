/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file SenDuplicates.h
 * @brief Copies of a SEN object: files that carry the same `SEN:ID`.
 *
 * A copy (Tracker, `cp -a`, a backup that is restored) carries all attributes of the original, among them its `SEN:ID` and its relations, and is a new object: of all files that
 * carry an id the oldest one is the object and keeps it; the others lose what makes a file an object (the id, the lists of targets and the relations themselves) and get their
 * own id when SEN needs one. Done when the server sees a new file (after its attributes have arrived: the copy is made first and its attributes after it, see SenServer.cpp),
 * when it finds an id on more than one file while looking it up, and by Check & Repair for the copies that were missed.
 */

#include <Node.h>
#include <SupportDefs.h>

namespace sen {
namespace duplicates {

/**
 * Remove the attributes that make a file an object of the SEN graph: its `SEN:ID`, the targets of its relations (`SEN:TO*`, `SEN:META*`) and the relations themselves
 * (`SEN:REL:*`). Other SEN attributes (e.g. annotations) are about the content and stay.
 * @return the number of attributes removed, or an error code
 */
int32 RemoveIdentity(BNode* node);

/**
 * The files with the id are looked for on all volumes (also in the Trash). If there are several, the oldest keeps it (creation time, then the inode as the tie breaker: a
 * copy has a younger creation time or a higher inode), the others are copies and lose their identity (RemoveIdentity).
 * @return the number of copies that were made new objects (0: the id is unique)
 */
int32 Resolve(const char* id);

}	// namespace duplicates
}	// namespace sen
