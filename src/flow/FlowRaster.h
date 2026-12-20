/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file FlowRaster.h
 * @brief SEN Flow: draws the backdrop, the lines and the nodes of a frame into a buffer of pixels. Plain C++, no Haiku API.
 *
 * The frame is drawn here and not by the app_server so that nothing is ever scaled by it (app_server can crash when it draws a scaled bitmap with transparency, see
 * sento/docs/haiku-issues.md), and so that the same code can later write straight into the framebuffer. The text of the labels is the view's (it has the fonts).
 * The pixels are 4 bytes each, blue, green, red, alpha (B_RGB32).
 */

#include <cstdint>

#include "FlowScene.h"

namespace sen {
namespace flow {

struct Canvas {
	uint8_t*	bits = nullptr;
	int			width = 0;
	int			height = 0;
	int			stride = 0;		///< bytes per row
};

/** A square picture to put in a node: 4 bytes a pixel as in a Canvas (the alpha is not used). */
struct Picture {
	const uint8_t*	pixels = nullptr;
	int				size = 0;
};

/** the dark backdrop: a vertical blend of the colours of the theme with a soft darkening to the edges */
void DrawBackdrop(const Canvas& canvas, const Theme& theme);

/** a thin line (1 pixel, smooth), clipped to the canvas; @p alpha 0..1 */
void DrawLine(const Canvas& canvas, float x0, float y0, float x1, float y1, Rgb color, float alpha);

/** the part of a line that DrawLine draws: false if there is none; the end points are moved to the edge of a canvas of this size */
bool ClipLine(int width, int height, float* x0, float* y0, float* x1, float* y1);

/** how far from its centre a node draws (the disc, the second ring of a Context, the glow in focus), in pixels: the pixels that a node changes are within this distance */
float NodeReach(const Projected& node, Layer layer);

/**
 * A node: a muted disc in the colour of its layer with a ring (the Context has a second ring), its thumbnail in it if @p picture is given, and the glow of the focal band
 * (the colours of the theme) when it is in focus. Everything is as clear as the haze lets it be (Projected::alpha).
 */
void DrawNode(const Canvas& canvas, const Projected& node, Layer layer, const Theme& theme, const Picture* picture);

}	// namespace flow
}	// namespace sen
