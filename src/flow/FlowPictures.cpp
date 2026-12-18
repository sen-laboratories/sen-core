/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowPictures.h"

#include <Bitmap.h>
#include <DataIO.h>
#include <Node.h>
#include <TranslationUtils.h>
#include <fs_attr.h>

#include "../graph/NodePicture.h"

namespace sen {
namespace flow {

PictureCache::PictureCache()
	:
	fLock("flow pictures"),
	fWake(create_sem(0, "flow pictures")),
	fThread(-1),
	fQuit(false)
{
	fThread = spawn_thread(_Run, "flow pictures", B_LOW_PRIORITY, this);
	if (fThread >= 0)
		resume_thread(fThread);
}


PictureCache::~PictureCache()
{
	fLock.Lock();
	fQuit = true;
	fLock.Unlock();
	release_sem(fWake);
	status_t result;
	if (fThread >= 0)
		wait_for_thread(fThread, &result);
	delete_sem(fWake);
}


void
PictureCache::SetFiles(const std::map<std::string, entry_ref>& files)
{
	BAutolock lock(fLock);
	fFiles = files;
}


void
PictureCache::Want(int item, const std::string& id)
{
	{
		BAutolock lock(fLock);
		if (fAsked.find(item) != fAsked.end())
			return;
		fAsked[item] = true;
		fQueue.push_back(std::make_pair(item, id));
	}
	release_sem(fWake);
}


bool
PictureCache::Get(int item, Picture* picture)
{
	BAutolock lock(fLock);
	const auto found = fDone.find(item);
	if (found == fDone.end() || found->second.empty())
		return false;
	// (the list is never changed after it was put here, and the map does not move what it holds)
	picture->pixels = found->second.data();
	picture->size = graph::kPictureSize;
	return true;
}


int32
PictureCache::_Run(void* self)
{
	PictureCache* cache = static_cast<PictureCache*>(self);
	for (;;) {
		acquire_sem(cache->fWake);
		for (;;) {
			std::pair<int, std::string> next;
			{
				BAutolock lock(cache->fLock);
				if (cache->fQuit)
					return 0;
				if (cache->fQueue.empty())
					break;
				next = cache->fQueue.front();
				cache->fQueue.pop_front();
			}
			cache->_Load(next.first, next.second);
		}
	}
}


void
PictureCache::_Load(int item, const std::string& id)
{
	entry_ref ref;
	{
		BAutolock lock(fLock);
		const auto found = fFiles.find(id);
		if (found == fFiles.end()) {
			fDone[item];
			return;
		}
		ref = found->second;
	}

	std::vector<uint8_t> pixels;
	BNode node(&ref);
	attr_info info;
	if (node.InitCheck() == B_OK && node.GetAttrInfo("Media:Thumbnail", &info) == B_OK && info.size > 0 && info.size <= 4 * 1024 * 1024) {
		BMallocIO data;
		data.SetSize(info.size);
		if (node.ReadAttr("Media:Thumbnail", info.type, 0, (void*) data.Buffer(), info.size) == info.size) {
			BBitmap* picture = BTranslationUtils::GetBitmap(&data);
			if (picture != NULL && picture->ColorSpace() != B_RGB32 && picture->ColorSpace() != B_RGBA32) {
				// (a translator may give grey or indexed pixels)
				BBitmap* converted = new BBitmap(picture->Bounds(), B_RGB32);
				if (!converted->IsValid() || converted->ImportBits(picture) != B_OK) {
					delete converted;
					converted = NULL;
				}
				delete picture;
				picture = converted;
			}
			if (picture != NULL) {
				pixels = graph::DiscPixels((const uint8_t*) picture->Bits(), picture->Bounds().IntegerWidth() + 1, picture->Bounds().IntegerHeight() + 1,
					picture->BytesPerRow(), picture->ColorSpace() == B_RGBA32, graph::kPictureSize, false);
				delete picture;
			}
		}
	}
	BAutolock lock(fLock);
	fDone[item] = pixels;
}

}	// namespace flow
}	// namespace sen
