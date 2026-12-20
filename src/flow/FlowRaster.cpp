/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowRaster.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace sen {
namespace flow {

namespace {

float
Clamp01(float x)
{
	return x < 0 ? 0.0f : (x > 1 ? 1.0f : x);
}

float
SmoothStep(float edge0, float edge1, float x)
{
	const float t = Clamp01((x - edge0) / (edge1 - edge0));
	return t * t * (3 - 2 * t);
}

/** the pixel at x, y moved towards the colour by alpha (0..1) */
inline void
Blend(const Canvas& canvas, int x, int y, float r, float g, float b, float alpha)
{
	if (alpha <= 0.002f || x < 0 || y < 0 || x >= canvas.width || y >= canvas.height)
		return;
	uint8_t* pixel = canvas.bits + static_cast<size_t>(y) * canvas.stride + static_cast<size_t>(x) * 4;
	pixel[0] = static_cast<uint8_t>(pixel[0] + (b - pixel[0]) * alpha + 0.5f);
	pixel[1] = static_cast<uint8_t>(pixel[1] + (g - pixel[1]) * alpha + 0.5f);
	pixel[2] = static_cast<uint8_t>(pixel[2] + (r - pixel[2]) * alpha + 0.5f);
}

struct Color {
	float r, g, b;
};

Color
Of(Rgb color)
{
	return {static_cast<float>(color.r), static_cast<float>(color.g), static_cast<float>(color.b)};
}

Color
Mix(Color a, Color b, float t)
{
	return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

/** the colour of the picture at u, v (0..1), smooth */
Color
Sample(const Picture& picture, float u, float v)
{
	const float x = Clamp01(u) * (picture.size - 1), y = Clamp01(v) * (picture.size - 1);
	const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
	const int x1 = std::min(x0 + 1, picture.size - 1), y1 = std::min(y0 + 1, picture.size - 1);
	const float fx = x - x0, fy = y - y0;
	const auto at = [&picture](int px, int py) { return picture.pixels + (static_cast<size_t>(py) * picture.size + px) * 4; };
	const uint8_t *a = at(x0, y0), *b = at(x1, y0), *c = at(x0, y1), *d = at(x1, y1);
	Color result;
	float* out[3] = {&result.b, &result.g, &result.r};
	for (int i = 0; i < 3; i++) {
		const float top = a[i] + (b[i] - a[i]) * fx, bottom = c[i] + (d[i] - c[i]) * fx;
		*out[i] = top + (bottom - top) * fy;
	}
	return result;
}

}	// namespace


void
DrawBackdrop(const Canvas& canvas, const Theme& theme)
{
	if (canvas.bits == nullptr || canvas.width <= 0 || canvas.height <= 0)
		return;
	const Color top = Of(theme.backdropTop), bottom = Of(theme.backdropBottom);
	// (darker to the corners: the middle is where things are) The vignette only depends on the distance from the middle, so it is a table of 1024 steps of the square
	// of that distance (at most 0.6 + 1 = 1.6) and a column and a row each have a number that is added: no root and no float in the loop over the pixels.
	const int kSteps = 1024;
	const float perUnit = (kSteps - 1) / 1.6f;
	static std::vector<int> table;
	if (table.empty()) {
		table.resize(kSteps);
		for (int i = 0; i < kSteps; i++)
			table[i] = static_cast<int>(256 * (1 - 0.38f * SmoothStep(0.3f, 1.5f, std::sqrt(i / perUnit))));
	}
	std::vector<int> column(canvas.width);
	for (int x = 0; x < canvas.width; x++) {
		const float dx = (static_cast<float>(x) / canvas.width - 0.5f) * 2;
		column[x] = static_cast<int>(dx * dx * 0.6f * perUnit);
	}
	for (int y = 0; y < canvas.height; y++) {
		const float t = static_cast<float>(y) / std::max(canvas.height - 1, 1);
		const float dy = (static_cast<float>(y) / canvas.height - 0.5f) * 2;
		const int row = static_cast<int>(dy * dy * perUnit);
		const Color c = Mix(top, bottom, t);
		const int r = static_cast<int>(c.r), g = static_cast<int>(c.g), b = static_cast<int>(c.b);
		uint8_t* pixel = canvas.bits + static_cast<size_t>(y) * canvas.stride;
		for (int x = 0; x < canvas.width; x++, pixel += 4) {
			const int v = table[std::min(column[x] + row, kSteps - 1)];
			pixel[0] = static_cast<uint8_t>((b * v) >> 8);
			pixel[1] = static_cast<uint8_t>((g * v) >> 8);
			pixel[2] = static_cast<uint8_t>((r * v) >> 8);
			pixel[3] = 255;
		}
	}
}


void
DrawLine(const Canvas& canvas, float x0, float y0, float x1, float y1, Rgb rgb, float alpha)
{
	if (canvas.bits == nullptr || alpha <= 0.002f)
		return;
	// clipped to the canvas (a node that is near the camera is far outside it): Liang and Barsky
	const float dx = x1 - x0, dy = y1 - y0;
	float low = 0, high = 1;
	const float p[4] = {-dx, dx, -dy, dy};
	const float q[4] = {x0, canvas.width - 1.0f - x0, y0, canvas.height - 1.0f - y0};
	for (int i = 0; i < 4; i++) {
		if (p[i] == 0) {
			if (q[i] < 0)
				return;
			continue;
		}
		const float t = q[i] / p[i];
		if (p[i] < 0)
			low = std::max(low, t);
		else
			high = std::min(high, t);
	}
	if (low >= high)
		return;
	const float ax = x0 + dx * low, ay = y0 + dy * low, bx = x0 + dx * high, by = y0 + dy * high;

	// (Wu: two pixels across the line share its width)
	const bool steep = std::fabs(by - ay) > std::fabs(bx - ax);
	float u0 = steep ? ay : ax, v0 = steep ? ax : ay, u1 = steep ? by : bx, v1 = steep ? bx : by;
	if (u0 > u1) {
		std::swap(u0, u1);
		std::swap(v0, v1);
	}
	const float gradient = u1 - u0 < 1e-4f ? 0.0f : (v1 - v0) / (u1 - u0);
	float v = v0;
	const Color color = Of(rgb);
	for (int u = static_cast<int>(std::floor(u0)); u <= static_cast<int>(std::floor(u1)); u++) {
		const int whole = static_cast<int>(std::floor(v));
		const float fraction = v - whole;
		if (steep) {
			Blend(canvas, whole, u, color.r, color.g, color.b, alpha * (1 - fraction));
			Blend(canvas, whole + 1, u, color.r, color.g, color.b, alpha * fraction);
		} else {
			Blend(canvas, u, whole, color.r, color.g, color.b, alpha * (1 - fraction));
			Blend(canvas, u, whole + 1, color.r, color.g, color.b, alpha * fraction);
		}
		v += gradient;
	}
}


bool
ClipLine(int width, int height, float* x0, float* y0, float* x1, float* y1)
{
	// Liang and Barsky, the same as DrawLine
	const float dx = *x1 - *x0, dy = *y1 - *y0;
	float low = 0, high = 1;
	const float p[4] = {-dx, dx, -dy, dy};
	const float q[4] = {*x0, width - 1.0f - *x0, *y0, height - 1.0f - *y0};
	for (int i = 0; i < 4; i++) {
		if (p[i] == 0) {
			if (q[i] < 0)
				return false;
			continue;
		}
		const float t = q[i] / p[i];
		if (p[i] < 0)
			low = std::max(low, t);
		else
			high = std::min(high, t);
	}
	if (low >= high)
		return false;
	const float ax = *x0 + dx * low, ay = *y0 + dy * low, bx = *x0 + dx * high, by = *y0 + dy * high;
	*x0 = ax;
	*y0 = ay;
	*x1 = bx;
	*y1 = by;
	return true;
}


float
NodeReach(const Projected& node, Layer layer)
{
	const float radius = std::max(node.radius, 1.2f);
	const bool context = layer == Layer::Context;
	return std::max(context ? 1.35f * radius : radius, node.focus > 0.02f ? 2.4f * radius : radius) + 2;
}


void
DrawNode(const Canvas& canvas, const Projected& node, Layer layer, const Theme& theme, const Picture* picture)
{
	if (canvas.bits == nullptr || node.alpha <= 0.004f)
		return;
	const float radius = std::max(node.radius, 1.2f);
	const float haze = node.alpha;
	const float focus = node.focus;
	const bool context = layer == Layer::Context;
	const Color base = Of(LayerColor(layer)), accent = Of(theme.accent), soft = Of(theme.accentSoft), ground = Of(theme.backdropBottom);
	const Color body = Mix(base, ground, 0.55f);
	const Color ring = Mix(base, accent, focus * 0.8f);
	const float reach = NodeReach(node, layer);

	const int left = std::max(static_cast<int>(std::floor(node.x - reach)), 0), right = std::min(static_cast<int>(std::ceil(node.x + reach)), canvas.width - 1);
	const int top = std::max(static_cast<int>(std::floor(node.y - reach)), 0), bottom = std::min(static_cast<int>(std::ceil(node.y + reach)), canvas.height - 1);
	const bool showPicture = picture != nullptr && picture->pixels != nullptr && picture->size > 1 && radius >= 5;

	// The middle of a disc without a picture is one colour over the same pixels (no glow, no ring, a full cover): a row of it is filled with whole numbers, and only the
	// edge, the ring and the glow around go through the loop of the pixels below. (A large node close to the viewer is most of the time of a frame.)
	const float solid = showPicture ? 0.0f : (focus > 0.02f ? std::min(radius - 1.7f, radius * 0.8f) : radius - 1.7f);
	const int fill = std::min(256, std::max(0, static_cast<int>(haze * 0.92f * 256 + 0.5f)));
	const int bodyB = static_cast<int>(body.b + 0.5f), bodyG = static_cast<int>(body.g + 0.5f), bodyR = static_cast<int>(body.r + 0.5f);

	for (int y = top; y <= bottom; y++) {
		int solidFrom = 0, solidTo = -1;		// the pixels of this row that are filled at once
		if (solid > 1.5f && std::fabs(y + 0.5f - node.y) < solid) {
			const float dy = y + 0.5f - node.y;
			const float half = std::sqrt(solid * solid - dy * dy);
			solidFrom = std::max(left, static_cast<int>(std::ceil(node.x - half - 0.5f)));
			solidTo = std::min(right, static_cast<int>(std::floor(node.x + half - 0.5f)));
			if (fill > 0) {
				uint8_t* pixel = canvas.bits + static_cast<size_t>(y) * canvas.stride + static_cast<size_t>(solidFrom) * 4;
				for (int x = solidFrom; x <= solidTo; x++, pixel += 4) {
					pixel[0] = static_cast<uint8_t>((bodyB * fill + pixel[0] * (256 - fill) + 128) >> 8);
					pixel[1] = static_cast<uint8_t>((bodyG * fill + pixel[1] * (256 - fill) + 128) >> 8);
					pixel[2] = static_cast<uint8_t>((bodyR * fill + pixel[2] * (256 - fill) + 128) >> 8);
				}
			}
		}
		for (int x = left; x <= right; x++) {
			if (x == solidFrom && solidTo >= solidFrom) {
				x = solidTo;
				continue;
			}
			const float dx = x + 0.5f - node.x, dy = y + 0.5f - node.y;
			const float distance = std::sqrt(dx * dx + dy * dy);
			if (distance > reach)
				continue;
			// the glow of the focal band, behind the disc
			if (focus > 0.02f && distance > radius * 0.8f) {
				const float t = Clamp01((distance - radius) / (1.4f * radius));
				Blend(canvas, x, y, soft.r, soft.g, soft.b, 0.30f * focus * haze * (1 - t) * (1 - t));
			}
			// the second ring of a Context
			if (context) {
				const float outer = 1 - Clamp01(std::fabs(distance - 1.28f * radius) / 1.1f);
				Blend(canvas, x, y, base.r, base.g, base.b, outer * 0.55f * haze);
			}
			const float cover = Clamp01(radius - distance + 0.5f);
			if (cover <= 0)
				continue;
			Color fill = body;
			if (showPicture)
				fill = Sample(*picture, dx / (2 * radius) + 0.5f, dy / (2 * radius) + 0.5f);
			// the ring: the last pixels of the disc, a little more than one
			const float rim = SmoothStep(radius - 1.7f, radius - 0.5f, distance);
			fill = Mix(fill, ring, rim * (showPicture ? 0.85f : 1.0f));
			Blend(canvas, x, y, fill.r, fill.g, fill.b, cover * haze * 0.92f);
		}
	}
}

}	// namespace flow
}	// namespace sen
