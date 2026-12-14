/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file NodePicture.h
 * @brief The thumbnail of an object as the disc that its node shows in the graph. Plain C++, no Haiku API.
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sen {
namespace graph {

/** From this zoom on the nodes of objects that have a thumbnail show it. */
inline constexpr float kPictureZoom = 1.2f;

/** The pixels of the square that is kept of a picture; the disc of a node is made from it at the size of the zoom. */
inline constexpr int kPictureSize = 96;

/** A node that shows its picture does not grow beyond this (a hub with many relations is larger anyway). */
inline constexpr float kMaxPictureRadius = 36.0f;

/** The radius of a node that shows its picture: it grows with the zoom, a bit larger with more relations. */
inline float
PictureRadius(int degree, float scale)
{
	return std::min(14.0f * scale + 0.5f * std::min(degree, 8), kMaxPictureRadius);
}

/**
 * The width in pixels of the disc of a node with this radius. The graph draws it at exactly this size: app_server is never asked to scale a bitmap with transparency
 * (it can read outside the bitmap and crash, see sento/docs/haiku-issues.md).
 */
inline int
DiscDiameter(float radius)
{
	return std::max(1, std::min(static_cast<int>(std::lround(2.0f * radius)) + 1, 512));
}

/**
 * A square of the picture (a tall one from near its top, where a page has its title and a portrait its face; a wide one from its middle), averaged down to @p size pixels and
 * round, with a soft edge. What is transparent in the picture is white (a logo).
 *
 * @param bits the pixels, 4 bytes each: blue, green, red, alpha (B_RGBA32, B_RGB32)
 * @param hasAlpha false if the fourth byte means nothing (B_RGB32)
 * @param round false for the whole square, without the round edge (what is kept of a picture, see kPictureSize)
 * @return size * size pixels in the same order, empty for a picture without pixels
 */
inline std::vector<uint8_t>
DiscPixels(const uint8_t* bits, int width, int height, int bytesPerRow, bool hasAlpha, int size, bool round = true)
{
	if (bits == nullptr || width <= 0 || height <= 0 || size <= 0)
		return std::vector<uint8_t>();
	const int side = std::min(width, height);
	const int left = (width - side) / 2, top = (height - side) / 6;
	std::vector<uint8_t> disc(static_cast<size_t>(size) * size * 4, 0);
	const float centre = size / 2.0f;
	for (int y = 0; y < size; y++) {
		const int fromY = top + y * side / size, toY = std::max(fromY + 1, top + (y + 1) * side / size);
		for (int x = 0; x < size; x++) {
			const float inside = round ? centre - std::hypot(x + 0.5f - centre, y + 0.5f - centre) + 0.5f : 1.0f;
			if (inside <= 0)
				continue;
			const int fromX = left + x * side / size, toX = std::max(fromX + 1, left + (x + 1) * side / size);
			uint32_t sum[3] = {0, 0, 0};
			for (int row = fromY; row < toY; row++) {
				const uint8_t* pixel = bits + static_cast<size_t>(row) * bytesPerRow + fromX * 4;
				for (int column = fromX; column < toX; column++, pixel += 4) {
					const uint32_t alpha = hasAlpha ? pixel[3] : 255;
					for (int channel = 0; channel < 3; channel++)
						sum[channel] += (pixel[channel] * alpha + 255 * (255 - alpha)) / 255;
				}
			}
			const uint32_t count = static_cast<uint32_t>((toY - fromY) * (toX - fromX));
			uint8_t* out = &disc[(static_cast<size_t>(y) * size + x) * 4];
			for (int channel = 0; channel < 3; channel++)
				out[channel] = static_cast<uint8_t>(sum[channel] / count);
			out[3] = static_cast<uint8_t>(std::min(inside, 1.0f) * 255);
		}
	}
	return disc;
}

}	// namespace graph
}	// namespace sen
