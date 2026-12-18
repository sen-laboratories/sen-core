/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

#include <Autolock.h>
#include <Entry.h>
#include <Locker.h>
#include <OS.h>

#include <deque>
#include <map>
#include <string>
#include <vector>

#include "FlowRaster.h"

namespace sen {
namespace flow {

/**
 * The thumbnails of the nodes (the attribute Media:Thumbnail of their files), read by a thread of its own so that the flight never waits for the disk. What is
 * asked for with Want() comes later with Get(): a square of 96 x 96 pixels as a Picture takes it.
 */
class PictureCache {
public:
					PictureCache();
					~PictureCache();

	/** the files by the id of the node (the cache keeps a copy) */
	void			SetFiles(const std::map<std::string, entry_ref>& files);
	/** read the thumbnail of a node (once; a node that has none is not asked again) */
	void			Want(int item, const std::string& id);
	/** the thumbnail of a node, false if there is none (yet) */
	bool			Get(int item, Picture* picture);

private:
	static int32	_Run(void* self);
	void			_Load(int item, const std::string& id);

	BLocker			fLock;
	std::map<std::string, entry_ref>	fFiles;
	std::deque<std::pair<int, std::string>>	fQueue;
	std::map<int, std::vector<uint8_t>>	fDone;		///< an empty list: it has none
	std::map<int, bool>	fAsked;
	sem_id			fWake;
	thread_id		fThread;
	bool			fQuit;
};

}	// namespace flow
}	// namespace sen
