/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file SenDuplicates.h
 * @brief Copies of a SEN object: files that carry the same `SEN:ID`.
 *
 * A copy (Tracker, `cp -a`, a backup that is restored) is a new file that gets all attributes of its original, among them its `SEN:ID` and its relations, and is a new object: it
 * loses what makes a file an object (the id, the lists of targets and the relations themselves) and gets its own id when SEN needs one.
 *
 * Which of two files is the copy is never guessed from times or inode numbers (Tracker gives a copy the creation time of its original in whole seconds, so it looks older; inode numbers
 * follow no order). It is known from what the server SEES: the volume is watched, and a copy is a file that is CREATED (B_ENTRY_CREATED, which names its node) and then gets a `SEN:ID`
 * that the server did not write itself (B_ATTR_CHANGED of the same node, cause B_ATTR_CREATED: the attribute is new on this node, so it came from outside and the other holder had it
 * before). A node is made new only then, and only if another file has the id. Two files that share an id without such events (they were copied while the server did not run) are
 * only reported by Check & Repair: nobody can tell which is the original, the user decides.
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
 * @p copy is a file that was just made and now carries a `SEN:ID` (see above). If any other file on any volume (also in the Trash) has the same id, @p copy is a copy of it and loses
 * its identity (RemoveIdentity); the other files are left alone. Nothing happens if the id is unique.
 * @return 1 if @p copy was made a new object, else 0
 */
int32 MakeCopyNew(const entry_ref& copy);

/**
 * The server writes an id itself when it makes a file an object (RelationHandler::GetOrCreateId). The attribute event of that write is not the id of a copy arriving: the file is
 * noted before it is written, and the watcher leaves the event alone (TakeOwnIdWrite).
 */
void NoteOwnIdWrite(dev_t device, ino_t node);
/** @return true if the write of an id to this node was noted (and forgets it), so the event is the server's own */
bool TakeOwnIdWrite(dev_t device, ino_t node);

}	// namespace duplicates
}	// namespace sen
