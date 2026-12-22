/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Message.h>

class RelationHandler;
class SenConfigHandler;

/**
 * @file Scripting.h
 * @brief The scripting suite of the SEN server (`suite/vnd.sen-labs.sen-server`): export and its attributions for other programs and scripts (SEN Flow asks for those of a movie).
 *
 * `GET Attributions` answers the list of attributions (Markdown) in `result`. What it is about:
 *   `ref` (entry_ref or path, repeated)    these objects, at every access level (the caller shows them already)
 *   or `file` (entry_ref or path)          an export file (N-Quads or JSON-LD)
 *   or `context` (repeated)                these contexts, as an export of them (without any: the current context)
 *   `onlyPictured` (bool), `pictured` (SEN:ID, repeated)   pictures are credited only for these (the ones that are shown)
 *   `creator`, `license` (IRI)             who shares it; without them what the user chose last in the Export window
 *   `restricted`, `private` (bool)         also these access levels of a context (public only without)
 *
 * `DO Export` writes contexts into a file, as the Export window does, and answers the path in `result`, the attributions beside it in `attributions`, and `entities`, `relations`, `uncredited`
 * (pictures without a recorded licence) and `unlicensed` (files). `path` is needed; `context`, `creator`, `license`, `restricted`, `private` as above; `format` (`nq` or
 * `jsonld`, else by the name of the file), `content` (bool: the bytes of the files, too), `overwrite` (bool: without it an existing file is left).
 *
 * Every answer has `error` (a status_t) and, if it is not B_OK, `message`. A script (`hey`) can name
 * the object instead: a context or an export for `GET Attributions`, the file for `DO Export`:
 *   hey application/x-vnd.sen-labs.sen-server GET Attributions Demo
 *   hey application/x-vnd.sen-labs.sen-server DO Export /boot/home/demo.sen.nq with context=Demo
 */
namespace sen {
namespace scripting {

inline constexpr char kSuiteName[] = "suite/vnd.sen-labs.sen-server";
inline constexpr char kAttributions[] = "Attributions";
inline constexpr char kExport[] = "Export";

/** the suite and its properties, for GetSupportedSuites() */
status_t AddSuite(BMessage* data);

/** whether the message asks for a property of the suite: ResolveSpecifier() answers with the application then */
bool Owns(BMessage* message, int32 index, BMessage* specifier, int32 form, const char* property);

/**
 * Handles a request of the suite in a thread of its own (the message is taken from the looper and answered when the work is done).
 * @return false if the message is none of the suite
 */
bool Handle(BMessage* message, RelationHandler* relations, SenConfigHandler* config);

}	// namespace scripting
}	// namespace sen
