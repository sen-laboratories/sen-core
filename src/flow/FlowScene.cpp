/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "FlowScene.h"

#include <algorithm>
#include <map>

namespace sen {
namespace flow {

namespace {

/** the focal length as a part of the height of the screen: a node at the distance 1 and the place 1 is at 0.9 heights from the middle */
constexpr float kFocal = 0.9f;
constexpr float kPi = 3.14159265358979f;

float
SmoothStep(float edge0, float edge1, float x)
{
	const float t = std::min(std::max((x - edge0) / (edge1 - edge0), 0.0f), 1.0f);
	return t * t * (3 - 2 * t);
}

float
Unit(std::mt19937& random)
{
	return std::uniform_real_distribution<float>(0.0f, 1.0f)(random);
}

const Theme kThemes[kThemeCount] = {
	{"Classical", {0x0d, 0x35, 0x40}, {0x07, 0x18, 0x1e}, {0xe0, 0x7a, 0x52}, {0x38, 0xc5, 0xd8}, 1.0f, 1.0f, 1.0f},
	{"Cathedral", {0x14, 0x20, 0x3a}, {0x0a, 0x0f, 0x1f}, {0xe6, 0xa7, 0x57}, {0xc8, 0x68, 0x3f}, 0.75f, 0.5f, 0.75f},
	{"Modern", {0x17, 0x33, 0x3a}, {0x10, 0x1a, 0x1d}, {0x3f, 0xd8, 0xec}, {0x7b, 0xe0, 0xee}, 1.2f, 1.2f, 1.2f},
	// muted ink-indigo over deep jade, warm terracotta and a soft cyan; unhurried
	{"Asian (Zen)", {0x15, 0x2a, 0x3f}, {0x09, 0x11, 0x21}, {0xe0, 0x7a, 0x52}, {0x6c, 0xc8, 0xd6}, 0.85f, 0.8f, 0.8f},
	// the deepest midnight-teal, luminous cyan and a little terracotta; slow, with a wide weightless roll
	{"Deep Space", {0x07, 0x22, 0x2c}, {0x02, 0x08, 0x0e}, {0x4f, 0xe6, 0xf5}, {0xc8, 0x68, 0x3f}, 0.8f, 1.4f, 0.8f},
	// a warmer petrol-teal with an amber dusk, bright terracotta and a warm cyan; an upbeat, fluid drive that goes with the pulse of the bass
	{"Warm Groove", {0x17, 0x36, 0x38}, {0x0e, 0x1d, 0x1d}, {0xee, 0x80, 0x4c}, {0x62, 0xd2, 0xd0}, 1.25f, 1.0f, 1.25f},
	// a deep storm-petrol over an indigo horizon, radiant terracotta and a luminous cyan; a sweeping, majestic glide with a slow, cinematic roll
	{"Afterglow", {0x12, 0x2b, 0x47}, {0x07, 0x0f, 0x24}, {0xf2, 0x8a, 0x56}, {0x5c, 0xe4, 0xf2}, 0.9f, 0.7f, 0.57f},
};

Rgb
MixRgb(Rgb a, Rgb b, float t)
{
	auto channel = [t](uint8_t from, uint8_t to) { return static_cast<uint8_t>(from + (to - from) * t + 0.5f); };
	return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b)};
}

}	// namespace


Layer
LayerOfType(const std::string& type)
{
	if (type.find("classification/") != 0)
		return Layer::Node;
	if (type.find(".entity.context") != std::string::npos)
		return Layer::Context;
	if (type.find(".entity.topic") != std::string::npos)
		return Layer::Topic;
	if (type.find(".entity.concept") != std::string::npos)
		return Layer::Concept;
	if (type.find(".entity.label") != std::string::npos)
		return Layer::Label;
	if (type.find(".entity.collection") != std::string::npos)
		return Layer::Tag;
	return Layer::Node;
}


const Theme&
ThemeAt(int index)
{
	return kThemes[((index % kThemeCount) + kThemeCount) % kThemeCount];
}


Theme
BlendThemes(const Theme& from, const Theme& to, float t)
{
	t = std::min(std::max(t, 0.0f), 1.0f);
	Theme theme = to;
	theme.backdropTop = MixRgb(from.backdropTop, to.backdropTop, t);
	theme.backdropBottom = MixRgb(from.backdropBottom, to.backdropBottom, t);
	theme.accent = MixRgb(from.accent, to.accent, t);
	theme.accentSoft = MixRgb(from.accentSoft, to.accentSoft, t);
	theme.speed = from.speed + (to.speed - from.speed) * t;
	theme.sway = from.sway + (to.sway - from.sway) * t;
	theme.pace = from.pace + (to.pace - from.pace) * t;
	return theme;
}


Rgb
LayerColor(Layer layer)
{
	switch (layer) {
		case Layer::Context:	return {0xd9, 0x69, 0x3f};
		case Layer::Topic:		return {0xe0, 0x8c, 0x61};
		case Layer::Concept:	return {0x5f, 0xb8, 0xc4};
		case Layer::Label:		return {0x3f, 0xd0, 0xe0};
		case Layer::Tag:		return {0x8f, 0xdc, 0xe6};
		default:				return {0xcf, 0xe2, 0xe4};
	}
}


// #pragma mark - Snapshot


Snapshot::Snapshot(const graph::Graph& whole, unsigned levels)
{
	// (what must not be seen is not in the snapshot, nor its relations: private things in a flight, and in a movie what its dialog did not tick)
	const graph::Graph graph = whole.WithLevels(levels);
	const auto& nodes = graph.Nodes();
	std::vector<int> degree(nodes.size(), 0);
	for (const graph::Edge& edge : graph.Edges()) {
		if (edge.from == edge.to || nodes[edge.from].ontology || nodes[edge.to].ontology)
			continue;
		degree[edge.from]++;
		degree[edge.to]++;
	}
	// (the files of the ontologies are the meta level; a node without a relation has nowhere to lead, unless that leaves almost nothing)
	size_t connected = 0;
	for (size_t i = 0; i < nodes.size(); i++)
		connected += !nodes[i].ontology && degree[i] > 0;
	const bool lonely = connected < 8;

	std::vector<int> index(nodes.size(), -1);
	for (size_t i = 0; i < nodes.size(); i++) {
		if (nodes[i].ontology || (!lonely && degree[i] == 0))
			continue;
		index[i] = static_cast<int>(fItems.size());
		Item item;
		item.id = nodes[i].id;
		item.label = nodes[i].label;
		item.type = nodes[i].group;
		item.layer = LayerOfType(nodes[i].group);
		item.degree = degree[i];
		if (item.layer == Layer::Context)
			fContexts.push_back(index[i]);
		fItems.push_back(item);
	}
	fNeighbors.assign(fItems.size(), std::vector<int>());
	for (const graph::Edge& edge : graph.Edges()) {
		const int a = index[edge.from], b = index[edge.to];
		if (a < 0 || b < 0 || a == b)
			continue;
		if (std::find(fNeighbors[a].begin(), fNeighbors[a].end(), b) == fNeighbors[a].end())
			fNeighbors[a].push_back(b);
		if (std::find(fNeighbors[b].begin(), fNeighbors[b].end(), a) == fNeighbors[b].end())
			fNeighbors[b].push_back(a);
	}
}


int
Snapshot::IndexOf(const std::string& id) const
{
	for (size_t i = 0; i < fItems.size(); i++) {
		if (fItems[i].id == id)
			return static_cast<int>(i);
	}
	return -1;
}


// #pragma mark - Walker


Walker::Walker(const Snapshot* snapshot, uint32_t seed, bool tour)
	:
	fSnapshot(snapshot),
	fRandom(seed),
	fAnchor(-1),
	fChapter(-1),
	fChapterCount(0),
	fChapterLength(36),
	fLeft(0),
	fAnnounce(false),
	fTour(tour)
{
	if (!fTour)
		return;
	fShown.assign(fSnapshot->Count(), 0);
	fOfTour.assign(fSnapshot->Count(), fSnapshot->Contexts().empty() ? 1 : 0);
	for (int context : fSnapshot->Contexts()) {
		for (int each : _Around(context))
			fOfTour[each] = 1;
	}
	fTourSize = static_cast<int>(std::count(fOfTour.begin(), fOfTour.end(), 1));
	fUnseen.assign(fSnapshot->Count(), 0);
	for (int each = 0; each < fSnapshot->Count(); each++) {
		for (int neighbor : fSnapshot->Neighbors(each)) {
			if (neighbor > each && _Counts(each, neighbor)) {
				fUnseen[each]++;
				fUnseen[neighbor]++;
				fRelations++;
			}
		}
	}
	fUnseenCount = fRelations;
}


bool
Walker::_Counts(int a, int b) const
{
	return fOfTour[a] && fOfTour[b] && fSnapshot->At(a).layer != Layer::Context && fSnapshot->At(b).layer != Layer::Context;
}


void
Walker::_Remember(int item)
{
	if (!fTour)
		return;
	if (!fShown[item]) {
		fShown[item] = 1;
		fShownCount++;
	}
	const std::vector<int>& neighbors = fSnapshot->Neighbors(item);
	for (int other : fWindow) {
		if (std::find(neighbors.begin(), neighbors.end(), other) == neighbors.end() || !_Counts(item, other))
			continue;
		if (fSeen.insert(std::make_pair(std::min(item, other), std::max(item, other))).second) {
			fUnseen[item]--;
			fUnseen[other]--;
			fUnseenCount--;
		}
	}
	fWindow.push_back(item);
	while (fWindow.size() > kTogether)
		fWindow.pop_front();
}


int
Walker::_NextRelation()
{
	const auto onScreen = [this](int item) { return std::find(fWindow.begin(), fWindow.end(), item) != fWindow.end(); };
	// (a relation that is not seen yet has at most one of its nodes on the screen: the other one completes it)
	std::vector<int> completes(fSnapshot->Count(), 0);
	int most = 0;
	for (int each : fWindow) {
		for (int neighbor : fSnapshot->Neighbors(each)) {
			if (!_Counts(each, neighbor) || onScreen(neighbor) || fSeen.count(std::make_pair(std::min(each, neighbor), std::max(each, neighbor))) != 0)
				continue;
			most = std::max(most, ++completes[neighbor]);
		}
	}
	std::vector<int> best;
	for (int each = 0; each < fSnapshot->Count(); each++) {
		if (most > 0 ? completes[each] == most : fUnseen[each] > 0 && !onScreen(each)) {
			// (of those that complete as many, the one with the most left; without one, the node with the most left starts anew)
			if (!best.empty() && fUnseen[each] < fUnseen[best.front()])
				continue;
			if (!best.empty() && fUnseen[each] > fUnseen[best.front()])
				best.clear();
			best.push_back(each);
		}
	}
	if (best.empty())
		return -1;
	return best[std::uniform_int_distribution<size_t>(0, best.size() - 1)(fRandom)];
}


std::vector<int>
Walker::_Around(int context) const
{
	std::vector<char> seen(fSnapshot->Count(), 0);
	std::vector<int> around(1, context), front(1, context);
	seen[context] = 1;
	// (a timed flight needs no more than some hundred per chapter; a tour shows all)
	for (int depth = 0; depth < 2 && (fTour || around.size() < 400); depth++) {
		std::vector<int> next;
		for (int each : front) {
			for (int neighbor : fSnapshot->Neighbors(each)) {
				if (seen[neighbor] || fSnapshot->At(neighbor).layer == Layer::Context)
					continue;
				seen[neighbor] = 1;
				around.push_back(neighbor);
				next.push_back(neighbor);
			}
		}
		front.swap(next);
	}
	return around;
}


void
Walker::GoOn()
{
	fAllShown = true;
	fTour = false;
	fLeft = 0;
}


bool
Walker::Done() const
{
	if (fAllShown)
		return true;
	if (!fTour)
		return false;
	return _FirstPassDone() && fUnseenCount == 0;
}


bool
Walker::_FirstPassDone() const
{
	if (fSnapshot->Contexts().empty())
		return fShownCount >= fSnapshot->Count();
	if (fChapterCount == 0 || fAnnounce || _MoreInChapter())
		return false;
	for (int context : fSnapshot->Contexts()) {
		if (!fShown[context])
			return false;
	}
	return true;
}


bool
Walker::_Recent(int item) const
{
	return std::find(fRecent.begin(), fRecent.end(), item) != fRecent.end();
}


int
Walker::_Density(int context) const
{
	std::vector<char> seen(fSnapshot->Count(), 0);
	std::vector<int> front(1, context);
	seen[context] = 1;
	int count = 0;
	for (int depth = 0; depth < 2; depth++) {
		std::vector<int> next;
		for (int each : front) {
			for (int neighbor : fSnapshot->Neighbors(each)) {
				if (seen[neighbor] || fSnapshot->At(neighbor).layer == Layer::Context)
					continue;
				seen[neighbor] = 1;
				count++;
				next.push_back(neighbor);
			}
		}
		front.swap(next);
	}
	return count;
}


void
Walker::_StartChapter()
{
	const int count = fSnapshot->Count();
	const std::vector<int>& contexts = fSnapshot->Contexts();
	const std::vector<int> old = fMembers;

	int context = -1;
	if (!contexts.empty()) {
		// the next Context is one that the chapter that is ending touches, if there is one (a shared relation is the bridge), else any other one
		std::vector<int> bridges, others;
		for (int each : contexts) {
			if (each == fChapter || (fTour && fShown[each]))
				continue;
			others.push_back(each);
			for (int neighbor : fSnapshot->Neighbors(each)) {
				if (std::find(old.begin(), old.end(), neighbor) != old.end()) {
					bridges.push_back(each);
					break;
				}
			}
		}
		// (a tour has every Context once, and it is done when all of them had their chapter, so there is always one left here)
		const std::vector<int>& from = !bridges.empty() && Unit(fRandom) < 0.7f ? bridges : (others.empty() && !fTour ? contexts : others);
		if (from.empty()) {
			context = -1;
		} else if (fSteer && from.size() > 1) {
			// steered: the denser the neighbourhood, the likelier (squared: a dense cluster is worth the turn)
			std::vector<float> weights;
			for (int each : from) {
				const float density = static_cast<float>(_Density(each));
				weights.push_back(1.0f + density * density);
			}
			context = from[std::discrete_distribution<size_t>(weights.begin(), weights.end())(fRandom)];
		} else
			context = from[std::uniform_int_distribution<size_t>(0, from.size() - 1)(fRandom)];
	}

	// what the chapter is made of: the Context and what is within two relations of it (without the other Contexts); a Context with too little around it is a chapter of the whole graph
	fMember.assign(count, 0);
	fMembers.clear();
	if (context >= 0) {
		fMembers = _Around(context);
		for (int each : fMembers)
			fMember[each] = 1;
	}
	if (fTour ? context < 0 : fMembers.size() < 6) {
		fMembers.clear();
		for (int i = 0; i < count; i++) {
			if (fTour && fShown[i])
				continue;
			fMember[i] = 1;
			fMembers.push_back(i);
		}
	}

	fChapter = context;
	fChapterCount++;
	fLeft = fChapterLength + std::uniform_int_distribution<int>(0, fChapterLength / 3)(fRandom);
	fSteer = false;
	fAnchor = context >= 0 ? context : fMembers[std::uniform_int_distribution<size_t>(0, fMembers.size() - 1)(fRandom)];
	fAnnounce = context >= 0;
}


int
Walker::Next()
{
	if (fSnapshot->Count() == 0)
		return -1;
	if (fSteer && fChapterCount > 0)
		fLeft = 0;		// (turned: this chapter ends here)
	if (fTour && Done())
		return -1;
	if (fTour && _FirstPassDone()) {
		if (fLeftByFirstPass < 0)
			fLeftByFirstPass = fUnseenCount;
		const int item = _NextRelation();
		if (item >= 0) {
			fAnchor = item;
			_Remember(item);
		}
		return item;
	}
	// (a chapter of a tour ends when all of it was shown, not after a number of nodes)
	if (fChapterCount == 0 || (fTour ? !fAnnounce && !_MoreInChapter() : fLeft <= 0))
		_StartChapter();

	const size_t keep = static_cast<size_t>(std::min<size_t>(40, std::max<size_t>(1, fMembers.size() / 2)));
	const auto remember = [this, keep](int item) {
		_Remember(item);
		fRecent.push_back(item);
		while (fRecent.size() > keep)
			fRecent.pop_front();
	};
	if (fAnnounce) {
		fAnnounce = false;
		fLeft--;
		remember(fChapter);
		return fChapter;
	}

	std::vector<int> candidates;
	std::vector<float> weights;
	for (int neighbor : fSnapshot->Neighbors(fAnchor)) {
		if (fMember[neighbor] && (fTour ? !fShown[neighbor] : !_Recent(neighbor))) {
			candidates.push_back(neighbor);
			weights.push_back(1.0f + std::min(fSnapshot->At(neighbor).degree, 8));
		}
	}
	int pick = -1;
	if (!candidates.empty()) {
		pick = candidates[std::discrete_distribution<size_t>(weights.begin(), weights.end())(fRandom)];
	} else if (fTour) {
		// (a dead end: the tour goes on with something of the chapter that was not shown yet)
		std::vector<int> rest;
		for (int each : fMembers) {
			if (!fShown[each])
				rest.push_back(each);
		}
		pick = rest[std::uniform_int_distribution<size_t>(0, rest.size() - 1)(fRandom)];
	} else {
		// (a dead end: the walk goes on somewhere else in the chapter)
		for (int tries = 0; tries < 24 && pick < 0; tries++) {
			const int each = fMembers[std::uniform_int_distribution<size_t>(0, fMembers.size() - 1)(fRandom)];
			if (!_Recent(each))
				pick = each;
		}
		if (pick < 0)
			pick = fMembers[std::uniform_int_distribution<size_t>(0, fMembers.size() - 1)(fRandom)];
	}
	fAnchor = pick;
	fLeft--;
	remember(pick);
	return pick;
}


bool
Walker::_MoreInChapter() const
{
	for (int each : fMembers) {
		if (!fShown[each])
			return true;
	}
	return false;
}


// #pragma mark - Scene


Scene::Scene(const Snapshot* snapshot, uint32_t seed, const SceneParams& params)
	:
	fSnapshot(snapshot),
	fParams(params),
	fWalker(snapshot, seed, params.tour),
	fRandom(seed * 2654435761u + 1),
	fCamera(0),
	fSpeed(params.speed),
	fTime(0),
	fRoll(0),
	fSwayX(0),
	fSwayY(0),
	fLastZ(params.nearClip + 0.5f),
	fCursorX(0),
	fCursorY(0),
	fSway(1),
	fPaused(false),
	fTheme(0)
{
	fSpeed = params.speed * ThemeAt(0).speed;
	fSway = ThemeAt(0).sway;
	fPace = ThemeAt(0).pace;
	// (the first turn comes soon, so that a short movie has one)
	fUntilTurn = std::min(6.0f, params.turnEvery);
	_Fill();
}


void
Scene::_Fill()
{
	while (static_cast<int>(fSlots.size()) < fParams.slots && fLastZ < fCamera + fParams.farClip) {
		// (what was new is all in the world: the walk goes on, so that the flight does not run out of things to fly through)
		if (fTourZ < 0 && fWalker.Done()) {
			fTourZ = fLastZ;
			fWalker.GoOn();
		}
		const int item = fWalker.Next();
		if (item < 0)
			return;
		Slot slot;
		slot.item = item;
		slot.serial = ++fSerial;
		// the nodes wander along a slow line (a corridor to fly through); the Context that begins a chapter is near the axis, in the middle of the picture
		const bool context = fSnapshot->At(item).layer == Layer::Context;
		fCursorX += (Unit(fRandom) - 0.5f) * 1.7f - (fCursorX - fBendX) * 0.12f;
		fCursorY += (Unit(fRandom) - 0.5f) * 1.0f - fCursorY * 0.12f;
		fCursorX = std::min(std::max(fCursorX, -fParams.spread), fParams.spread);
		fCursorY = std::min(std::max(fCursorY, -0.6f * fParams.spread), 0.6f * fParams.spread);
		// (half the place is that of the wandering line, half is free: the picture is filled, and the nodes that follow each other are still near)
		const float freeX = (Unit(fRandom) * 2 - 1) * fParams.spread * 1.5f, freeY = (Unit(fRandom) * 2 - 1) * fParams.spread * 0.75f;
		const float x = (0.5f * fCursorX + 0.5f * freeX) * (context ? 0.25f : 1.0f);
		const float y = (0.5f * fCursorY + 0.5f * freeY) * (context ? 0.25f : 1.0f);
		// (made in the picture as it will be when the turn has come to rest: the world is turned back by the turn that is on its way, the roll turns it into place)
		slot.x = x * std::cos(fTurnTarget) + y * std::sin(fTurnTarget);
		slot.y = -x * std::sin(fTurnTarget) + y * std::cos(fTurnTarget);
		fLastZ += 0.3f + 0.28f * Unit(fRandom) + (context ? 0.5f : 0.0f);
		slot.z = fLastZ;
		fSlots.push_back(slot);
	}
}


float
Scene::_Haze(float depth) const
{
	const float in = 1 - SmoothStep(fParams.farClip - fParams.fadeIn, fParams.farClip, depth);
	const float out = SmoothStep(fParams.nearClip, fParams.nearClip + fParams.fadeOut, depth);
	return in * out;
}


float
Scene::_Focus(float depth, float x, float y) const
{
	const float into = std::min(std::max((depth - fParams.bandCentre) / fParams.bandHalf, -1.0f), 1.0f);
	const float band = 0.5f * (1 + std::cos(kPi * into));
	// (how far from the middle of the picture, in half heights: the same wherever the screen ends)
	const float radial = 2 * kFocal * std::hypot(x, y) / std::max(depth, 0.05f);
	return band * (1 - SmoothStep(0.42f, 1.05f, radial));
}


bool
Scene::Finished() const
{
	if (!fWalker.Done())
		return false;
	const float last = fTourZ >= 0 ? fTourZ : fLastZ;
	return last - fCamera < fParams.bandCentre - fParams.bandHalf;
}


void
Scene::Turn()
{
	// a quarter turn or a bit less, to the one side or the other; the flight bends to the side that it banks to, the walk goes to a denser cluster
	const float side = Unit(fRandom) < 0.5f ? -1.0f : 1.0f;
	fTurnTarget += side * (0.9f + 0.5f * Unit(fRandom));
	fBendX = -side * fParams.spread * 0.7f;
	fWalker.Steer();
}


void
Scene::Step(float seconds, std::vector<FocusEvent>* events)
{
	seconds = std::min(std::max(seconds, 0.0f), 0.1f);
	const Theme& theme = ThemeAt(fTheme);
	const float target = fPaused ? 0.0f : fParams.speed * theme.speed;
	const float ease = 1 - std::exp(-1.6f * seconds);
	fSpeed += (target - fSpeed) * ease;
	fSway += (theme.sway - fSway) * (1 - std::exp(-0.8f * seconds));
	fPace += (theme.pace - fPace) * (1 - std::exp(-0.8f * seconds));
	fCamera += fSpeed * seconds;
	fTime += seconds;
	if (fParams.turnEvery > 0 && !fPaused) {
		fUntilTurn -= seconds;
		if (fUntilTurn <= 0) {
			Turn();
			fUntilTurn += fParams.turnEvery;
		}
	}

	// roll and sway: slow sines of different lengths, so that it does not repeat at once; +-6 degrees at the most
	// (the time of the roll, the sway and the turn runs at the pace of the theme: in step with its music, a slow theme turns slowly)
	fPhase += seconds * fPace;
	const float turn = 2 * kPi * fPhase;
	// the turn: a spring that is critically damped (about ten seconds to come to rest, and it starts and ends softly); the bend of the path eases back
	const float turnSeconds = seconds * fPace;
	fTurnSpeed += (0.12f * (fTurnTarget - fTurn) - 0.7f * fTurnSpeed) * turnSeconds;
	fTurn += fTurnSpeed * turnSeconds;
	fBendX *= std::exp(-0.05f * seconds);
	if (std::fabs(fTurnTarget) > 2 * kPi && std::fabs(fTurn) > 2 * kPi) {
		const float whole = 2 * kPi * (fTurnTarget > 0 ? 1.0f : -1.0f);
		fTurnTarget -= whole;
		fTurn -= whole;
	}
	fRoll = (std::sin(turn / 23.0f) * 0.105f + std::sin(turn / 9.7f) * 0.02f) * fSway + fTurn;
	fSwayX = std::sin(turn / 31.0f) * 0.35f * fSway;
	fSwayY = std::sin(turn / 37.0f + 1.0f) * 0.2f * fSway;

	// what passed behind the camera is recycled: its place is taken by the next hop of the walk
	fSlots.erase(std::remove_if(fSlots.begin(), fSlots.end(), [this](const Slot& slot) { return slot.z - fCamera < fParams.nearClip; }), fSlots.end());
	_Fill();

	if (events == nullptr)
		return;
	for (Slot& slot : fSlots) {
		if (slot.triggered)
			continue;
		const float depth = slot.z - fCamera;
		const float x = slot.x - fSwayX, y = slot.y - fSwayY;
		if (_Focus(depth, x, y) < fParams.trigger)
			continue;
		slot.triggered = true;
		const Item& item = fSnapshot->At(slot.item);
		FocusEvent event;
		event.item = slot.item;
		event.layer = item.layer;
		event.degree = item.degree;
		// (where it is on the screen across, in half widths of a screen of 16:10)
		const float across = kFocal * (x * std::cos(fRoll) - y * std::sin(fRoll)) / depth / 0.8f;
		event.pan = std::min(std::max(across, -1.0f), 1.0f);
		events->push_back(event);
	}
}


void
Scene::Project(float width, float height, std::vector<Projected>* nodes, std::vector<EdgeLine>* edges) const
{
	nodes->clear();
	if (edges != nullptr)
		edges->clear();
	const float focal = kFocal * height, centreX = width / 2, centreY = height / 2;
	const float cosine = std::cos(fRoll), sine = std::sin(fRoll);
	for (const Slot& slot : fSlots) {
		const float depth = slot.z - fCamera;
		if (depth <= 0.05f)
			continue;
		const float x = slot.x - fSwayX, y = slot.y - fSwayY;
		const float across = focal * x / depth, down = focal * y / depth;
		const Item& item = fSnapshot->At(slot.item);
		Projected node;
		node.item = slot.item;
		node.serial = slot.serial;
		node.x = centreX + across * cosine - down * sine;
		node.y = centreY + across * sine + down * cosine;
		const float size = (0.12f + 0.02f * std::min(std::sqrt(static_cast<float>(item.degree)), 6.0f)) * (item.layer == Layer::Context ? 1.5f : 1.0f);
		node.radius = focal * size / depth;
		node.depth = depth;
		node.alpha = _Haze(depth);
		node.focus = _Focus(depth, x, y);
		nodes->push_back(node);
	}
	// far ones first: the near ones cover them
	std::sort(nodes->begin(), nodes->end(), [](const Projected& a, const Projected& b) { return a.depth > b.depth; });

	if (edges == nullptr)
		return;
	std::multimap<int, int> where;
	for (size_t i = 0; i < nodes->size(); i++)
		where.emplace((*nodes)[i].item, static_cast<int>(i));
	std::set<std::pair<int, int>> drawn;
	for (size_t i = 0; i < nodes->size(); i++) {
		for (int neighbor : fSnapshot->Neighbors((*nodes)[i].item)) {
			// (a node can be in the world twice: the line goes to the one that is nearer in depth)
			int other = -1;
			const auto range = where.equal_range(neighbor);
			for (auto each = range.first; each != range.second; ++each) {
				if (other < 0 || std::fabs((*nodes)[each->second].depth - (*nodes)[i].depth) < std::fabs((*nodes)[other].depth - (*nodes)[i].depth))
					other = each->second;
			}
			if (other < 0 || !drawn.insert(std::make_pair(std::min<int>(i, other), std::max<int>(i, other))).second)
				continue;
			const Projected& a = (*nodes)[i];
			const Projected& b = (*nodes)[other];
			EdgeLine line;
			line.a = static_cast<int>(i);
			line.b = other;
			// (the neighbours of the node in focus light up: the local constellation)
			line.strength = std::min(a.alpha, b.alpha) * (0.16f + 0.84f * std::max(a.focus, b.focus));
			if (line.strength > 0.01f)
				edges->push_back(line);
		}
	}
}

}	// namespace flow
}	// namespace sen
