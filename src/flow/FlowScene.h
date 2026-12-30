/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */
#pragma once

/**
 * @file FlowScene.h
 * @brief SEN Flow: the model of the slow flight through the graph. Plain C++, no Haiku API (tests run on any machine).
 *
 * A Snapshot of the graph (the nodes with their layer and neighbours) is walked by a Walker (neighbours first, one Context after the other as a chapter), and a
 * Scene places what the walker finds in depth ahead of a camera that drifts forward: perspective, haze, roll and sway, the focal band. What enters the focal band is
 * reported as FocusEvent (the music of Flow listens to them). The renderer only draws what Scene::Project() says.
 */

#include <cmath>
#include <cstdint>
#include <deque>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <sen/SenGraph.h>

namespace sen {
namespace flow {

/** The role of a node in the music and in the look: what kind of thing it is. */
enum class Layer { Context, Topic, Concept, Label, Tag, Node };

/** The layer of a node from its type (`classification/x-vnd.sen-labs.entity.topic`); anything that is not a classification is a Node. */
Layer LayerOfType(const std::string& type);

/** A node of the snapshot. */
struct Item {
	std::string	id;
	std::string	label;
	std::string	type;
	Layer		layer = Layer::Node;
	int			degree = 0;
};

/** the access levels that a flight on the screen shows: public and restricted; private ones too while the current context is private (FlowView::SetGraph()) */
inline constexpr unsigned kFlightLevels = (1u << 0) | (1u << 1);

/** The graph as Flow sees it: a copy that the render loop reads without ever asking the disk. The files of ontologies are left out, nodes without a relation too (unless nothing else is left). */
class Snapshot {
public:
					Snapshot() {}
	/** of @p graph what has an access level in @p levels (bits, see SenGraph.h WithLevels()) */
	explicit		Snapshot(const graph::Graph& graph, unsigned levels = kFlightLevels);

	int				Count() const { return static_cast<int>(fItems.size()); }
	const Item&		At(int index) const { return fItems[index]; }
	const std::vector<int>&	Neighbors(int index) const { return fNeighbors[index]; }
	const std::vector<int>&	Contexts() const { return fContexts; }
	/** the index of the item of a node id, -1 if it is not in the snapshot */
	int				IndexOf(const std::string& id) const;

private:
	std::vector<Item>				fItems;
	std::vector<std::vector<int>>	fNeighbors;
	std::vector<int>				fContexts;
};

/**
 * The guided, semi-random walk: from the node it is at to one of its neighbours (the better connected ones more often), within a chapter, which is a Context and what is
 * around it, for some tens of nodes; then the next chapter begins with its Context and the journey goes on there. Without Contexts the whole graph is one chapter.
 */
class Walker {
public:
	/** @p tour: a walk with an end. First every Context has its chapter, with all that is around it (a node is shown once); without Contexts, that is every
	 * node. A second pass follows for the relations that were not on the screen yet: it brings nodes back only where that shows a new one. Then there is
	 * nothing more. */
					Walker(const Snapshot* snapshot, uint32_t seed, bool tour = false);

	/** the next node to show (an index of the snapshot), -1 if the snapshot is empty or a tour is done */
	int				Next();
	/** the Context of the chapter that is on, -1 without one */
	int				Chapter() const { return fChapter; }
	/** how many chapters have begun */
	int				Chapters() const { return fChapterCount; }
	/** the length of a chapter (nodes); the first chapter is not cut short by this */
	void			SetChapterLength(int nodes) { fChapterLength = nodes; }
	/** turns the walk towards another cluster: the chapter that is on ends after the node that is next, and the next one is a Context with a dense neighbourhood (the denser, the likelier) */
	void			Steer() { fSteer = true; }
	/** a tour is done: nothing more will come */
	bool			Done() const;
	/** after a tour: the walk goes on as that of an endless flight (Done() stays), so that the flight has something in front of it until it ends */
	void			GoOn();
	/** a tour: how many nodes had their turn, and how many there are to show */
	int				Shown() const { return fShownCount; }
	int				TourSize() const { return fTourSize; }
	/** a tour: the relations between its nodes (those of a Context aside: its chapter says what belongs to it), and how many were not on the screen yet */
	int				Relations() const { return fRelations; }
	int				UnseenRelations() const { return fUnseenCount; }
	/** a tour: how many of them the first pass left for the second one */
	int				LeftByFirstPass() const { return fLeftByFirstPass; }

private:
	void			_StartChapter();
	bool			_Recent(int item) const;
	/** how many nodes are within two relations of a Context (without other Contexts) */
	int				_Density(int context) const;
	/** a tour: whether the chapter that is on has something that was not shown yet */
	bool			_MoreInChapter() const;
	/** a tour: every Context had its chapter and every node its turn */
	bool			_FirstPassDone() const;
	/** a tour, second pass: the node that shows the most relations that were not seen with the nodes that are on the screen, else a new start */
	int				_NextRelation();
	/** a node takes its turn: it is remembered, and its relations to the nodes that are on the screen with it are seen */
	void			_Remember(int item);
	bool			_Counts(int a, int b) const;		///< a relation that a tour is to show
	/** a Context and what is within two relations of it (without the other Contexts): what its chapter is made of */
	std::vector<int>	_Around(int context) const;

	const Snapshot*	fSnapshot;
	std::mt19937	fRandom;
	std::deque<int>	fRecent;
	std::vector<int>	fMembers;		///< what the chapter is made of
	std::vector<char>	fMember;
	int				fAnchor;
	int				fChapter;
	int				fChapterCount;
	int				fChapterLength;
	int				fLeft;			///< nodes left in this chapter
	bool			fAnnounce;		///< the next node is the Context of the new chapter
	bool			fSteer = false;	///< the next chapter is chosen by its density, and the chapter that is on ends now
	bool			fTour = false;	///< every node once, Context by Context
	std::vector<char>	fShown;		///< a tour: the nodes that had their turn
	int				fShownCount = 0;
	int				fTourSize = 0;
	bool			fAllShown = false;	///< the tour is over, the walk goes on
	/** a tour: the last nodes, which are on the screen together */
	static constexpr size_t kTogether = 10;
	std::deque<int>	fWindow;
	std::set<std::pair<int, int>>	fSeen;
	std::vector<char>	fOfTour;		///< a tour: the nodes that it shows
	std::vector<int>	fUnseen;		///< per node, its relations not seen yet
	int				fRelations = 0;
	int				fUnseenCount = 0;
	int				fLeftByFirstPass = -1;
};

/** The colours and the pace of a theme (the music of the themes is in FlowMusic). */
struct Rgb {
	uint8_t	r, g, b;
};

struct Theme {
	const char*	name;
	Rgb			backdropTop;
	Rgb			backdropBottom;
	Rgb			accent;			///< the highlight of the focal node and its edges
	Rgb			accentSoft;
	float		speed;			///< the drift, 1 = balanced
	float		sway;			///< how much roll and sway
	float		pace;			///< how fast the roll, the sway and the turn go, in step with the tempo of the music (1 = a stroke every two seconds; a bar of Afterglow every three and a half: 0.57)
};

inline constexpr int kThemeCount = 7;
const Theme& ThemeAt(int index);	///< 0 Classical, 1 Cathedral, 2 Modern, 3 Asian (Zen), 4 Deep Space, 5 Warm Groove, 6 Afterglow

/** the look between two themes (@p t 0 is @p from, 1 is @p to; the name is that of @p to) */
Theme BlendThemes(const Theme& from, const Theme& to, float t);

/** The colour of a node by its layer: the main colours of SEN only (petrol-teal, terracotta, cyan). */
Rgb LayerColor(Layer layer);

/** What is in the world: a node at a place and a depth. */
struct Slot {
	int		item = -1;
	float	x = 0, y = 0;		///< world, from the axis of flight
	float	z = 0;				///< world depth
	uint32_t	serial = 0;	///< a number of its own: the same item may be in the world twice
	bool	triggered = false;	///< it was in the focal band
};

/** A node as it is drawn now. */
struct Projected {
	int		item = -1;
	float	x = 0, y = 0;		///< screen pixels
	float	radius = 0;			///< screen pixels
	float	depth = 0;			///< distance from the camera
	float	alpha = 0;			///< 0 haze .. 1 clear
	float	focus = 0;			///< 0 .. 1, how much it is in the focal band
	uint32_t	serial = 0;	///< that of its slot
};

/** A line between two nodes that are both in the world: indices into the list of Projected. */
struct EdgeLine {
	int		a = 0, b = 0;
	float	strength = 0;		///< 0 .. 1
};

/** A node that entered the focal band. */
struct FocusEvent {
	int		item = -1;
	Layer	layer = Layer::Node;
	int		degree = 0;
	float	pan = 0;			///< -1 left .. 1 right, where it is on the screen
};

/** The numbers of the world. */
struct SceneParams {
	int		slots = 37;				///< at most so many nodes in the world
	float	nearClip = 1.0f;		///< the camera is here (distance), nodes dissolve before it
	float	farClip = 13.0f;		///< nodes appear at this distance
	float	fadeIn = 4.5f;			///< they emerge from the haze over this depth
	float	fadeOut = 0.9f;			///< and dissolve over this depth before the camera
	float	bandCentre = 5.0f;		///< the focal band along the depth
	float	bandHalf = 1.9f;
	float	spread = 3.4f;			///< the half width of the world to the sides (and 0.6 of it up and down)
	float	speed = 0.7f;			///< units of depth per second at the speed 1
	float	trigger = 0.45f;			///< the focus from which a node is reported
	bool	tour = false;			///< a flight with an end (see Walker): it is over when every node and every relation was on the screen
	float	turnEvery = 0;			///< seconds between the turns that the flight makes by itself (a movie: no one is there to press R); 0 = none
};

/** The flight. Step() moves it on, Project() says what is to be seen. */
class Scene {
public:
					Scene(const Snapshot* snapshot, uint32_t seed, const SceneParams& params = SceneParams());

	/** moves on by @p seconds; the nodes that came into the focal band are added to @p events (if given) */
	void			Step(float seconds, std::vector<FocusEvent>* events = nullptr);
	/** the nodes of the world as they are drawn at this size, far ones first (so that the near ones cover them) */
	void			Project(float width, float height, std::vector<Projected>* nodes, std::vector<EdgeLine>* edges) const;

	/** a soft turn of the view about the axis of flight (an eased roll of 50 to 80 degrees, to the one side or the other), and the flight bends the same way towards a denser cluster of the graph: the walk steers to a Context with a rich neighbourhood */
	void			Turn();
	/** the angle of the turns that were made (radians), where it is now and where it comes to rest */
	float			TurnAngle() const { return fTurn; }
	float			TurnTarget() const { return fTurnTarget; }

	void			SetPaused(bool paused) { fPaused = paused; }
	bool			Paused() const { return fPaused; }
	/** the theme sets the pace and the sway (the change is eased in) */
	void			SetTheme(int theme) { fTheme = theme % kThemeCount; }
	int				ThemeIndex() const { return fTheme; }

	float			Time() const { return fTime; }
	/** a tour is over: all nodes and relations had their turn, and the last node has flown through the focal band */
	bool			Finished() const;
	/** a tour: how many nodes had their turn so far */
	int				Shown() const { return fWalker.Shown(); }
	int				TourSize() const { return fWalker.TourSize(); }
	float			Roll() const { return fRoll; }			///< radians
	float			Travelled() const { return fCamera; }
	const std::vector<Slot>&	Slots() const { return fSlots; }
	const Walker&	GetWalker() const { return fWalker; }
	const SceneParams&	Params() const { return fParams; }

private:
	void			_Fill();
	float			_Haze(float depth) const;
	/** how much a node at this depth and this place (from the axis, as seen: world x and y) is in the focal band; the same wherever the screen ends */
	float			_Focus(float depth, float x, float y) const;

	const Snapshot*	fSnapshot;
	SceneParams		fParams;
	Walker			fWalker;
	std::mt19937	fRandom;
	std::vector<Slot>	fSlots;
	float			fCamera;		///< how far the camera has flown
	float			fSpeed;			///< the current speed (eased towards the wanted one)
	float			fTime;
	float			fPace = 1, fPhase = 0;		///< the pace of the theme now (it eases over), and the time of the roll that runs at that pace
	float			fRoll;
	float			fUntilTurn = 0;		///< seconds to the next turn that the flight makes by itself
	float			fTurn = 0, fTurnSpeed = 0, fTurnTarget = 0;	///< the turn: angle, its speed, where it comes to rest
	float			fBendX = 0;		///< the path of the nodes is drawn to this side (in the picture as it is after the turn), and eases back
	float			fSwayX, fSwayY;
	float			fLastZ;			///< where the last node was put
	uint32_t		fSerial = 0;	///< of the last slot
	float			fTourZ = -1;		///< a tour: where the last node was put that had its first turn, -1 while there are more to come
	float			fCursorX, fCursorY;	///< the path of the nodes (a slow wandering line, so that they form a corridor)
	float			fSway;			///< eased
	bool			fPaused;
	int				fTheme;
};

}	// namespace flow
}	// namespace sen
