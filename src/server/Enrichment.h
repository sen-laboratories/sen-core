/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Message.h>
#include <String.h>

class RelationHandler;

namespace sen {
namespace enrich {

/**
 * Handles sen::cmd::kEnrichRefs: for each file the enrichment plugin that handles its type is started (the plugin enriches the file, asks the user if it has several answers and tells what
 * it did with a notification). A client does not look for plugins, so that the choice is the same for all of them: the file types that a plugin declares are what counts, a plugin for
 * papers does not get a book.
 * @param request the message: the files as `refs`, `wipe` (default true) and `auto` (default false) are passed on to the plugin
 * @param detail receives a sentence for the reply
 * @param relations when it is given, a file that a person asks to be enriched again (not an automatic enrichment) is cleared of the relations that the plugin made before (their provenance is
 *        the signature of the plugin): the plugin makes them again from what it finds now, so that a relation that is not found any more, or is found under another name, is not kept besides the new
 *        one. If the plugin made no relation this time (it found nothing, or could not ask the services), the old ones are put back.
 * Each plugin is started once, with all of its files, so that it can keep to the limits of a service; a request for a plugin that is at work waits until it has ended, so that a plugin that
 * asks the user does not ask about two files at once. With `SEN:quiet` nothing is asked or told on the screen, and with `reply_to` the sender is told what became of each file (see
 * sen::key::kEnrichDone); no relations are removed then, as for an automatic enrichment.
 * @param handled when it is given, receives the files that a plugin was found for, as `refs`, and for each of them that plugin, as `plugin` (in the same order)
 * @return B_OK if a plugin is going to be started for at least one file, B_NOT_SUPPORTED if no plugin handles any of the files, B_BAD_VALUE if there is no file
 */
status_t Handle(const BMessage& request, BString* detail, RelationHandler* relations = NULL, BMessage* handled = NULL);

/** Whether a file is restricted or private and its plugin looks things up online: it needs a yes of the user. */
bool IsHeldBack(const entry_ref& ref);

}	// namespace enrich
}	// namespace sen
