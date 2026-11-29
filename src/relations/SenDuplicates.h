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
#include <OS.h>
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
 * The files with the id are looked for on all volumes (also in the Trash). If there are several, one is the object and keeps the id, the others are copies and lose their
 * identity (RemoveIdentity). Which one is the original is not told by the times alone: Tracker gives a copy the creation time of its original **in whole seconds** (the original
 * has fractions of a second), so the copy looks older, and the inode numbers do not follow the order in which files were made. So:
 *  - the creation time counts in whole seconds: an older one is the original;
 *  - at the same second the file that was just written is the copy (@p written: the file whose `SEN:ID` the attribute event is about; a copy gets the id of its original when its
 *    attributes are copied, which is the one moment that tells the two apart);
 *  - then the one with fractions of a second is the original (a copy that came through Tracker has none), then the lower inode.
 * @param written the file whose id was just written, or NULL (the check of a volume: copies that were missed)
 * @return the number of copies that were made new objects (0: the id is unique)
 */
int32 Resolve(const char* id, const entry_ref* written = NULL);

/**
 * The server writes an id itself when it makes a file an object (RelationHandler::GetOrCreateId). The attribute event of that write is not the id of a copy arriving: the file is
 * noted before it is written, and the watcher leaves the event alone (TakeOwnIdWrite).
 */
void NoteOwnIdWrite(dev_t device, ino_t node);
/** @return true if the write of an id to this node was noted (and forgets it), so the event is the server's own */
bool TakeOwnIdWrite(dev_t device, ino_t node);

}	// namespace duplicates
}	// namespace sen
