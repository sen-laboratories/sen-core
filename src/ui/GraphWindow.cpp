/*
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 SEN Labs e.U.
 */

#include "GraphWindow.h"

#include "../config/SenConfigHandler.h"
#include "../graph/GraphData.h"
#include "../graph/NodePicture.h"
#include "../graph/TimeFrameSlider.h"

#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <Directory.h>
#include <Entry.h>
#include <Node.h>
#include <File.h>
#include <FilePanel.h>
#include <Font.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <Messenger.h>
#include <MessageRunner.h>
#include <NodeInfo.h>
#include <NodeMonitor.h>
#include <Roster.h>
#include <DataIO.h>
#include <TranslationUtils.h>
#include <Query.h>
#include <Volume.h>
#include <VolumeRoster.h>
#include <ScrollBar.h>
#include <StringView.h>
#include <View.h>

#include <math.h>
#include <string.h>

#include <algorithm>
#include <set>
#include <vector>

#include <sen/Sen.h>
#include <sen/SenContexts.h>
#include <sen/SenEntityCard.h>
#include <sen/SenLookup.h>
#include <sen/SenOntoCore.h>

#include <Bitmap.h>
#include <MimeType.h>
#include <functional>
#include <map>

namespace sen {
namespace ui {

using sen::graph::Edge;
using sen::graph::Node;

static const uint32 kRefresh = 'GWrf';
static const uint32 kTimeFrame = 'GWtf';			///< the time frame slider was moved
static const uint32 kShowMeta = 'GWsm';			///< an item of the menu "Show": the marks are the state
static const uint32 kShowUnconnected = 'GWsu';
static const uint32 kShowPrivate = 'GWsp';
static const uint32 kShowSelection = 'GWso';		///< "Selection only"
static const uint32 kShowNeighbors = 'GWsn';		///< "Direct neighbors" (of the selection)
static const uint32 kLayout = 'GWly';				///< "layout": "neural" or "circular"
static const uint32 kSave = 'GWsv';
static const uint32 kSaveSelection = 'GWss';
static const uint32 kSelectionChanged = 'GWse';
static const uint32 kPreviewToggled = 'GWpv';
#ifdef SEN_TESTING
static const uint32 kTestMouse = 'GWtm';	///< the mouse of a test: "screen_where", "down" (compiled only into a test build)
#endif
static const uint32 kDark = 'GWdk';
static const uint32 kWorkDone = 'GWdn';
static const uint32 kLiveRefresh = 'GWlr';			///< after a moment of quiet since the last change on the disk
static const uint32 kOpenNode = 'GWop';
static const uint32 kOpenRelations = 'GWor';
static const uint32 kSelectNode = 'GWsl';
static const uint32 kActivate = 'GWac';
static const uint32 kSyncToggled = 'GWsy';
static const uint32 kSyncStart = 'GWsb';
static const uint32 kNodeClicked = 'GWnc';			///< a single click on a node ("id")
static const uint32 kShowNode = 'GWsh';				///< ... and no second one followed: the file is shown in Akita
static const uint32 kLoadPictures = 'GWlp';			///< the view reads some thumbnails that it wants to show

/** the most objects that are shown (the layout and the drawing are made for some thousands, not more) */
static const size_t kMaxObjects = 2000;
/** the most nodes that are watched (a team has a limit of monitors; the live query tells of what comes and goes) */
static const size_t kMaxWatched = 1500;
/** the quiet that a change has to be followed by (an enrichment writes hundreds of attributes: the graph is read once after it) */
static const bigtime_t kLiveQuietTime = 700000;

static const char* const kTrackerSignature = "application/x-vnd.Be-TRAK";


static rgb_color
Color(const sen::graph::Rgb& color, uint8 alpha = 255)
{
	rgb_color result = {color.r, color.g, color.b, alpha};
	return result;
}


/** whether the colours of the system are dark (the background of documents) */
static bool
SystemIsDark()
{
	const rgb_color background = ui_color(B_DOCUMENT_BACKGROUND_COLOR);
	return (background.red * 299 + background.green * 587 + background.blue * 114) / 1000 < 128;
}


static BString
EdgeLabel(const Edge& edge)
{
	BString label(edge.label.c_str());
	if (edge.reciprocal && !edge.inverseLabel.empty() && edge.inverseLabel != edge.label) {
		if (!label.IsEmpty())
			label << " / ";
		label << edge.inverseLabel.c_str();
	}
	return label;
}


/** the distance of a point from the line between two points (not beyond its ends) */
static float
DistanceToSegment(BPoint point, BPoint a, BPoint b)
{
	const float dx = b.x - a.x, dy = b.y - a.y;
	const float length2 = dx * dx + dy * dy;
	if (length2 < 0.0001f)
		return hypotf(point.x - a.x, point.y - a.y);
	float t = ((point.x - a.x) * dx + (point.y - a.y) * dy) / length2;
	t = std::min(std::max(t, 0.0f), 1.0f);
	return hypotf(point.x - (a.x + t * dx), point.y - (a.y + t * dy));
}


/** the circle of the circular layout and what is on it */
static const float kPi = 3.14159265358979f;


/** the name of a relation type for people, as far as it is in the name: "relation/x-vnd.sen-labs.relation.person.friend" is "person.friend" */
static BString
ShortTypeName(const std::string& type)
{
	BString name(type.c_str());
	name.RemoveFirst("relation/");
	name.RemoveFirst("x-vnd.sen-labs.relation.");
	return name;
}


// ---- the view

/** The graph, drawn: moved by dragging, zoomed with the wheel, a click selects a node, a double click asks to open it. */
class GraphView : public BView {
public:
	GraphView()
		:
		BView("graph", B_WILL_DRAW | B_FRAME_EVENTS | B_FULL_UPDATE_ON_RESIZE | B_NAVIGABLE),
		fScale(1),
		fOffset(0, 0),
		fNeedFit(true),
		fAutoFit(true),
		fSize(0, 0),
		fHover(-1),
		fSelected(-1),
		fCard(NULL),
		fCardKind(kNoCard),
		fCardIndex(-1),
		fCardNearFrom(true),
		fCardDistance(0),
		fCardAlign(sen::EntityCard::kCentred),
		fCardHot(false),
		fOverlays(true),
		fHoverEdge(-1),
		fSelectedEdge(-1),
		fDragging(false),
		fDark(SystemIsDark())
	{
		SetViewColor(B_TRANSPARENT_COLOR);
		SetExplicitMinSize(BSize(400, 300));
	}

	void SetGraph(const sen::graph::Graph& graph)
	{
		fGraph = graph;
		_NameGroups();
		_ClearCard();
		_ForgetPictures(false);	// (read again: they may have changed)
		fHover = fSelected = fHoverEdge = fSelectedEdge = -1;
		fMarking = false;
		fNeighbors.assign(fGraph.Nodes().size(), false);
		fNeedFit = true;
		fAutoFit = true;
		_SelectionChanged();
		Invalidate();
	}

	/** A graph that replaces the one shown because something changed on the disk: the zoom and the place stay, and what was selected stays selected (by its id). */
	void ReplaceGraph(const sen::graph::Graph& graph)
	{
		std::string node, from, to;
		const bool marking = fMarking;
		fMarking = false;
		if (fSelected >= 0 && fSelected < static_cast<int32>(fGraph.Nodes().size()))
			node = fGraph.Nodes()[fSelected].id;
		if (fSelectedEdge >= 0 && fSelectedEdge < static_cast<int32>(fGraph.Edges().size())) {
			const Edge& edge = fGraph.Edges()[fSelectedEdge];
			from = fGraph.Nodes()[edge.from].id;
			to = fGraph.Nodes()[edge.to].id;
		}
		fGraph = graph;
		_NameGroups();
		_ClearCard();
		_ForgetPictures(true);	// (an object may have got a thumbnail meanwhile)
		fHover = fHoverEdge = fSelected = fSelectedEdge = -1;
		fNeighbors.assign(fGraph.Nodes().size(), false);
		int32 again = node.empty() ? -1 : fGraph.IndexOf(node);
		if (again >= 0) {
			_Select(again);
		} else if (!from.empty()) {
			const int32 a = fGraph.IndexOf(from), b = fGraph.IndexOf(to);
			for (size_t i = 0; i < fGraph.Edges().size() && a >= 0 && b >= 0; i++) {
				if (fGraph.Edges()[i].from == a && fGraph.Edges()[i].to == b) {
					_SelectEdge(static_cast<int32>(i));
					break;
				}
			}
		}
		if (marking)
			fMarking = _ApplyMarks();
		_SelectionChanged();
		if (fAutoFit)
			fNeedFit = true;
		Invalidate();
	}

	/** fit the whole graph into the view again */
	void Refit()
	{
		fNeedFit = true;
		fAutoFit = true;
		Invalidate();
	}

	void SetMessage(const char* text)
	{
		fMessage = text;
		Invalidate();
	}

	const sen::graph::Graph& Graph() const { return fGraph; }

	bool Dark() const { return fDark; }

	bool HasSelection() const { return fSelected >= 0 || fSelectedEdge >= 0; }
	virtual ~GraphView()
	{
		_ForgetPictures(false);
		delete fCard;
		_ForgetPictures(false);
	}

#ifdef SEN_TESTING
	/** a move of the mouse, or a click, from a test (the real ones come from the app_server with the view that is under the mouse) */
	void TestMouse(BPoint where, bool down)
	{
		if (down)
			MouseDown(where);
		else
			MouseMoved(where, B_INSIDE_VIEW, NULL);
	}
#endif

	/** whether what is under the mouse gets a card (its attributes, or the relation) next to it */
	void SetOverlays(bool on)
	{
		fOverlays = on;
		if (!on)
			_ClearCard();
		Invalidate();	// (the pictures in the nodes are previews, too)
	}

	/** how the card of an object is made (the window knows the files of the nodes): by the id of the node, NULL if there is no file */
	void SetCardLoader(std::function<sen::EntityCard*(const std::string&)> loader) { fLoadCard = loader; }

	/** how the thumbnail of an object is read, as the disc of its node: by the id of the node, NULL if it has none */
	void SetPictureLoader(std::function<BBitmap*(const std::string&)> loader) { fLoadPicture = loader; }

	/** a name for the file of the selection: the node, or the nodes of the line */
	BString SelectionName() const
	{
		BString name;
		if (fSelected >= 0)
			name = fGraph.Nodes()[fSelected].label.c_str();
		else if (fSelectedEdge >= 0) {
			const Edge& edge = fGraph.Edges()[fSelectedEdge];
			name << fGraph.Nodes()[edge.from].label.c_str() << "-" << fGraph.Nodes()[edge.to].label.c_str();
		}
		// A name that needs no escaping anywhere: a viewer that makes a page with the file in it by its URL (a browser does that for an image) has trouble
		// with a space, and an escaped name (%20) is the name of another file for one that does not decode it. So everything that means something in a path
		// or a URL is a hyphen (letters of any language stay).
		const char* special = " /\\:*?\"<>|#%&;=+,'";
		for (const char* c = special; *c != '\0'; c++)
			name.ReplaceAll(BString().Append(*c, 1).String(), "-");
		return name;
	}

	/**
	 * The graph as SVG. The view as it is seen (its size, zoom and place, what is selected and dimmed, the names that are there), or, if only the
	 * selection is wanted, the selected node with the nodes it is connected to and its own lines (a selected line: its two nodes), as they are placed here
	 * and fitted into the picture. Empty if there is nothing to save.
	 */
	std::string Svg(bool selectionOnly) const
	{
		sen::graph::SvgOptions options;
		options.dark = fDark;
		options.fontSize = be_plain_font->Size();
		options.groupNames = &fGroupNames;
		if (selectionOnly) {
			options.emphasiseLines = false;	// (all its lines are those of the node: they are plain, the node stands out)
			options.fontSize = 10;	// (a part is a picture of its own, fitted at the size that its nodes have: not the font of the system, which is for the view)
			if (fSelected >= 0) {
				sen::graph::Graph part = fGraph.Neighborhood(fSelected);
				options.selectedNode = part.IndexOf(fGraph.Nodes()[fSelected].id);
				options.edgeLabels = part.Edges().size() <= 8;	// (as in the view: the labels of many lines lie on each other, the names of the nodes tell more)
				return part.ToSvg(options);
			}
			if (fSelectedEdge >= 0) {
				sen::graph::Graph part = fGraph.Subgraph(std::vector<int>(), std::vector<int>(1, fSelectedEdge));
				options.selectedEdge = 0;
				return part.ToSvg(options);
			}
			return std::string();
		}
		if (fGraph.Nodes().empty())
			return std::string();
		options.width = Bounds().Width();
		options.height = Bounds().Height();
		options.scale = fScale;
		options.offsetX = fOffset.x;
		options.offsetY = fOffset.y;
		options.selectedNode = fSelected;
		options.selectedEdge = fSelectedEdge;
		options.nodeExtent = _Extent();
		if (fGraph.Circular().active && fNodeTexts.size() == fGraph.Nodes().size())
			options.nodeTexts = &fNodeTexts;
		if (fNodeLabelShown.size() == fGraph.Nodes().size() && fEdgeLabelShown.size() == fGraph.Edges().size()) {
			options.nodeLabelShown = &fNodeLabelShown;
			options.edgeLabelShown = &fEdgeLabelShown;
		}
		return fGraph.ToSvg(options);
	}

	/** Select the node of an id and put it in the middle of the view, zoomed in a little. */
	void Focus(const char* id)
	{
		const int32 node = fGraph.IndexOf(id);
		if (node < 0)
			return;
		_Select(node);
		const BRect bounds(Bounds());
		// (the circle stays as it is, unless the node is out of sight)
		if (fGraph.Circular().active && (fAutoFit || bounds.Contains(_ToView(fGraph.Nodes()[node]))))
			return;
		fScale = std::max(fScale, 1.4f);
		fAutoFit = false;
		fNeedFit = false;
		fOffset.x = bounds.Width() / 2 - fGraph.Nodes()[node].x * fScale;
		fOffset.y = bounds.Height() / 2 - fGraph.Nodes()[node].y * fScale;
		Invalidate();
	}

	/** select the node of an id (what a click does) */
	void SelectId(const char* id)
	{
		_Select(fGraph.IndexOf(id));
	}

	/** the id of the selected node, empty if none is */
	std::string SelectedId() const
	{
		return fSelected >= 0 ? fGraph.Nodes()[fSelected].id : std::string();
	}

	/** Emphasise a set of nodes (the files of a folder, a selection of several) and fit them into the view; none: nothing is emphasised or selected. */
	void Mark(const std::vector<std::string>& ids)
	{
		_ClearCard();
		fMarked = ids;
		fSelected = fSelectedEdge = -1;
		fMarking = _ApplyMarks();
		_SelectionChanged();
		if (fMarking && !fGraph.Circular().active)
			_FitMarked();
		Invalidate();
	}

	void SetDark(bool dark)
	{
		fDark = dark;
		Invalidate();
	}

	virtual void AttachedToWindow()
	{
		BView::AttachedToWindow();
		SetFlags(Flags() | B_SUBPIXEL_PRECISE);
		MakeFocus(true);
		fSize = BSize(Bounds().Width(), Bounds().Height());
	}

	virtual void Draw(BRect updateRect);

	virtual void MouseDown(BPoint where)
	{
		MakeFocus(true);
		BMessage* current = Window()->CurrentMessage();
		uint32 buttons = current->GetInt32("buttons", 0);
		if ((buttons & B_PRIMARY_MOUSE_BUTTON) == 0)
			return;

		// a click on the card does what a double click on the object does: it opens the file, or the relations of its type
		if (fCard != NULL && _CardFrame().Contains(where)) {
			_OpenCard();
			return;
		}

		const bool doubleClick = current->GetInt32("clicks", 1) >= 2;
		int32 node = _NodeAt(where);
		bool nearFrom = true;
		int32 edge = node < 0 ? _EdgeAt(where, &nearFrom) : -1;
		if (node >= 0) {
			_Select(node);
			if (!doubleClick) {
				BMessage clicked(kNodeClicked);
				clicked.AddString("id", fGraph.Nodes()[node].id.c_str());
				Window()->PostMessage(&clicked);
			}
			if (doubleClick) {
				BMessage open(kOpenNode);
				open.AddString("id", fGraph.Nodes()[node].id.c_str());
				Window()->PostMessage(&open);
			}
		} else if (edge >= 0) {
			_SelectEdge(edge);
			if (doubleClick) {
				// a relation is in both nodes (reciprocal): the relations of its type of the node that is nearer to the click
				const Edge& selected = fGraph.Edges()[edge];
				BMessage open(kOpenRelations);
				open.AddString("id", fGraph.Nodes()[nearFrom ? selected.from : selected.to].id.c_str());
				open.AddString("type", selected.type.c_str());
				Window()->PostMessage(&open);
			}
		} else
			_Select(-1);
		fDragging = true;
		fLast = where;
		SetMouseEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
	}

	virtual void MouseUp(BPoint)
	{
		fDragging = false;
	}

	virtual void MouseMoved(BPoint where, uint32 transit, const BMessage*)
	{
		if (transit == B_ENTERED_VIEW && !IsFocus())
			MakeFocus(true);	// (the keys, +, - and F, are for the graph when the mouse is over it)
		if (fDragging) {
			fAutoFit = false;
			fOffset.x += where.x - fLast.x;
			fOffset.y += where.y - fLast.y;
			fLast = where;
			_ClearCard();
			Invalidate();
			return;
		}
		if (transit == B_EXITED_VIEW) {
			fHover = fHoverEdge = -1;
			_ClearCard();
			Invalidate();
			return;
		}

		// the card stays while the mouse is on its way to it (the gap between the object and the card) and on it, where it lights up
		if (fCard != NULL && _InCardZone(where)) {
			const bool hot = _CardFrame().Contains(where);
			if (hot != fCardHot) {
				fCardHot = hot;
				Invalidate();
			}
			return;
		}

		int32 node = _NodeAt(where);
		bool nearFrom = true;
		int32 edge = node < 0 ? _EdgeAt(where, &nearFrom) : -1;
		if (node != fHover || edge != fHoverEdge || node >= 0 || edge >= 0) {
			fHover = node;
			fHoverEdge = edge;
			fMouse = where;
			if (!fOverlays) {
				Invalidate();
				return;
			}
			if (node >= 0) {
				if (fCardKind != kNodeCard || fCardIndex != node)
					_ShowNodeCard(node);
			} else if (edge >= 0) {
				_ShowEdgeCard(edge, nearFrom, where);
			} else
				_ClearCard();
			Invalidate();
		}
	}

	virtual void MessageReceived(BMessage* message)
	{
		if (message->what == kLoadPictures) {
			_LoadPictures();
			return;
		}
		if (message->what == B_MOUSE_WHEEL_CHANGED && Wheel(message))
			return;
		BView::MessageReceived(message);
	}

	/** The wheel zooms (around the mouse); false if the message turns nothing. */
	bool Wheel(const BMessage* message)
	{
		float delta = 0;
		int32 steps;
		if (message->FindFloat("be:wheel_delta_y", &delta) != B_OK && message->FindInt32("be:wheel_delta_y", &steps) == B_OK)
			delta = steps;
		if (delta == 0)
			return false;
		BPoint where;
		uint32 buttons;
		GetMouse(&where, &buttons, false);
		if (!Bounds().Contains(where))
			where = BPoint(Bounds().Width() / 2, Bounds().Height() / 2);
		_Zoom(where, powf(1.15f, -delta));
		return true;
	}

	/** A view that has been resized shows what it showed: the whole graph again if it was fitted, else around the same middle. */
	virtual void FrameResized(float width, float height)
	{
		BView::FrameResized(width, height);
		if (fSize.width > 0 && !fAutoFit) {
			fOffset.x += (width - fSize.width) / 2;
			fOffset.y += (height - fSize.height) / 2;
		} else if (fAutoFit)
			fNeedFit = true;
		fSize = BSize(width, height);
		Invalidate();
	}

	virtual void KeyDown(const char* bytes, int32 count)
	{
		if (count != 1) {
			BView::KeyDown(bytes, count);
			return;
		}
		switch (bytes[0]) {
			case 'f':
			case 'F':
				fNeedFit = true;
				Invalidate();
				break;
			case '+':
			case '=':
				_Zoom(BPoint(Bounds().Width() / 2, Bounds().Height() / 2), 1.25f);
				break;
			case '-':
				_Zoom(BPoint(Bounds().Width() / 2, Bounds().Height() / 2), 0.8f);
				break;
			default:
				BView::KeyDown(bytes, count);
		}
	}

private:
	BPoint _ToView(const Node& node) const
	{
		return BPoint(node.x * fScale + fOffset.x, node.y * fScale + fOffset.y);
	}

	/** the size of a node on the screen: the zoom does not make the nodes as big as the distances; one that shows its thumbnail is larger */
	float _Radius(const Node& node) const
	{
		const float plain = fGraph.Circular().active ? sen::graph::CircularNodeRadius(node.degree, fScale)
			: sen::graph::NodeRadiusAt(node.degree, fScale);
		return _Picture(node) != NULL ? std::max(plain, sen::graph::PictureRadius(node.degree, fScale)) : plain;
	}

	// ---- the thumbnails in the nodes

	bool _ShowsPictures() const { return fOverlays && fScale >= sen::graph::kPictureZoom && fLoadPicture != NULL; }

	/** the thumbnail of a node if it is shown and was read */
	BBitmap* _Picture(const Node& node) const
	{
		if (!_ShowsPictures())
			return NULL;
		auto found = fPictures.find(node.id);
		return found != fPictures.end() ? found->second : NULL;
	}

	/** reads a few of the thumbnails that the last drawing missed (the view stays responsive; the next drawing asks for the next ones) */
	void _LoadPictures()
	{
		const size_t kAtOnce = 6;
		for (size_t i = 0; i < fPicturesWanted.size() && i < kAtOnce; i++)
			fPictures[fPicturesWanted[i]] = fLoadPicture(fPicturesWanted[i]);	// (NULL: it has none, and is not asked again)
		fPicturesWanted.clear();
		fLoadPending = false;
		Invalidate();
	}

	static BBitmap* _NewBitmap(const std::vector<uint8_t>& pixels, int size)
	{
		if (pixels.empty())
			return NULL;
		BBitmap* bitmap = new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32);
		if (!bitmap->IsValid() || bitmap->BitsLength() < static_cast<int32>(pixels.size())) {
			delete bitmap;
			return NULL;
		}
		memcpy(bitmap->Bits(), pixels.data(), pixels.size());
		return bitmap;
	}

	/** the disc of a node at the size at which it is drawn now (kept until the size changes, with the zoom or under the mouse) */
	BBitmap* _Disc(const std::string& id, const BBitmap* picture, float radius)
	{
		const int diameter = sen::graph::DiscDiameter(radius);
		BBitmap*& disc = fDiscs[id];
		if (disc != NULL && disc->Bounds().IntegerWidth() + 1 == diameter)
			return disc;
		delete disc;
		disc = _NewBitmap(sen::graph::DiscPixels((const uint8_t*)picture->Bits(), picture->Bounds().IntegerWidth() + 1,
			picture->Bounds().IntegerHeight() + 1, picture->BytesPerRow(), false, diameter), diameter);
		return disc;
	}

	void _ForgetPictures(bool onlyMissing)
	{
		if (!onlyMissing) {
			for (auto& each : fDiscs)
				delete each.second;
			fDiscs.clear();
		}
		for (auto each = fPictures.begin(); each != fPictures.end();) {
			if (onlyMissing && each->second != NULL) {
				++each;
				continue;
			}
			delete each->second;
			each = fPictures.erase(each);
		}
	}

	// ---- the card of what is under the mouse

	void _ClearCard()
	{
		delete fCard;
		fCard = NULL;
		fCardKind = kNoCard;
		fCardIndex = -1;
		fCardHot = false;
	}

	BRect _CardFrame() const
	{
		return fCard != NULL ? fCard->Frame(const_cast<GraphView*>(this), Bounds(), fCardAnchor, fCardDistance, fCardAlign) : BRect();
	}

	/** whether a point is on the card, on the object that it belongs to, or between the two */
	bool _InCardZone(BPoint where) const
	{
		const BRect frame = _CardFrame();
		if (frame.InsetByCopy(-4, -4).Contains(where))
			return true;
		if (hypotf(where.x - fCardAnchor.x, where.y - fCardAnchor.y) <= fCardDistance)
			return true;
		// the way from the anchor to the card
		BRect corridor = frame.left >= fCardAnchor.x
			? BRect(fCardAnchor.x - 6, fCardAnchor.y - 10, frame.left + 2, fCardAnchor.y + 10)
			: BRect(frame.right - 2, fCardAnchor.y - 10, fCardAnchor.x + 6, fCardAnchor.y + 10);
		return corridor.Contains(where);
	}

	void _ShowNodeCard(int32 node)
	{
		const Node& object = fGraph.Nodes()[node];
		_ClearCard();
		sen::EntityCard* card = fLoadCard ? fLoadCard(object.id) : NULL;
		if (card == NULL) {
			// no file to read (or no way to find it): what the graph knows
			card = new sen::EntityCard();
			card->SetTitle(object.label.c_str());
			if (!object.group.empty())
				card->AddRow("Type", object.group.c_str());
		}
		BString relations;
		relations << object.degree << (object.degree == 1 ? " relation" : " relations");
		card->SetFooter(relations.String());

		fCard = card;
		fCardKind = kNodeCard;
		fCardIndex = node;
		fCardAnchor = _ToView(object);
		fCardDistance = _Radius(object) + 10;
		fCardAlign = sen::EntityCard::kCentred;
		fCardHot = false;
	}

	/** how many objects a node is related to by a type: the lines of that type at the node */
	int32 _TargetsAt(int32 node, const std::string& type) const
	{
		int32 count = 0;
		for (const Edge& edge : fGraph.Edges()) {
			if (edge.type == type && (edge.from == node || edge.to == node))
				count++;
		}
		return count;
	}

	/** the card of a relation: its icon and its label as seen from the end that the mouse is nearer to, the two objects, and how many targets that end has */
	void _ShowEdgeCard(int32 index, bool nearFrom, BPoint where)
	{
		const Edge& edge = fGraph.Edges()[index];
		const BPoint a = _ToView(fGraph.Nodes()[edge.from]), b = _ToView(fGraph.Nodes()[edge.to]);

		// the point of the line that is nearest to the mouse: the card is next to it
		const float dx = b.x - a.x, dy = b.y - a.y;
		const float length2 = dx * dx + dy * dy;
		float t = length2 > 0.0001f ? ((where.x - a.x) * dx + (where.y - a.y) * dy) / length2 : 0;
		t = std::min(std::max(t, 0.0f), 1.0f);
		BPoint anchor(a.x + t * dx, a.y + t * dy);
		if (fGraph.Circular().active) {
			const sen::graph::Curve curve = _Curve(index);
			sen::graph::DistanceToBezier(where.x, where.y, curve, &t);
			const sen::graph::Point point = sen::graph::BezierPoint(curve, t);
			anchor.Set(point.x, point.y);
		}

		if (fCardKind == kEdgeCard && fCardIndex == index && fCardNearFrom == nearFrom) {
			fCardAnchor = anchor;	// (the same card follows the mouse along the line)
			return;
		}

		_ClearCard();
		const Node& near = fGraph.Nodes()[nearFrom ? edge.from : edge.to];
		const Node& other = fGraph.Nodes()[nearFrom ? edge.to : edge.from];
		sen::EntityCard* card = new sen::EntityCard();
		// the label of the relation from the nearer end: the inverse one at the other end
		const std::string& label = nearFrom || edge.inverseLabel.empty() ? edge.label : edge.inverseLabel;
		BString title(label.c_str());
		if (title.IsEmpty())
			title = ShortTypeName(edge.type);
		card->SetTitle(title.String());
		card->AddRow("From", near.label.c_str());
		card->AddRow("To", other.label.c_str());
		// the icon of the relation type, else the one that all relations have (as the folders of the relations in Akita)
		BBitmap* icon = new BBitmap(BRect(0, 0, 31, 31), B_RGBA32);
		if (!icon->IsValid() || (BMimeType(edge.type.c_str()).GetIcon(icon, B_LARGE_ICON) != B_OK
				&& BMimeType(sen::onto::core::mime::kContains).GetIcon(icon, B_LARGE_ICON) != B_OK)) {
			delete icon;
			icon = NULL;
		}
		card->SetPicture(icon);
		const int32 targets = _TargetsAt(nearFrom ? edge.from : edge.to, edge.type);
		BString count;
		count << targets << (targets == 1 ? " target" : " targets");
		card->SetFooter(count.String());

		fCard = card;
		fCardKind = kEdgeCard;
		fCardIndex = index;
		fCardNearFrom = nearFrom;
		fCardAnchor = anchor;
		fCardDistance = 12;
		// the card is beside the line and not over it: a line that leans to the right going down has its lower part under a card that is on the right,
		// so the card is above the point (and below it for the other lean), and the mouse can go on along the line to either end
		fCardAlign = dx * dy > 0 ? sen::EntityCard::kAbove : sen::EntityCard::kBelow;
		fCardHot = false;
	}

	/** what a click on the card does: the same as a double click on the object, or on the line (at the end that the card is of) */
	void _OpenCard()
	{
		if (fCardKind == kNodeCard) {
			_Select(fCardIndex);
			BMessage open(kOpenNode);
			open.AddString("id", fGraph.Nodes()[fCardIndex].id.c_str());
			Window()->PostMessage(&open);
		} else if (fCardKind == kEdgeCard) {
			const Edge& edge = fGraph.Edges()[fCardIndex];
			_SelectEdge(fCardIndex);
			BMessage open(kOpenRelations);
			open.AddString("id", fGraph.Nodes()[fCardNearFrom ? edge.from : edge.to].id.c_str());
			open.AddString("type", edge.type.c_str());
			Window()->PostMessage(&open);
		}
	}

	int32 _NodeAt(BPoint where) const
	{
		const std::vector<Node>& nodes = fGraph.Nodes();
		int32 found = -1;
		float best = 1e9f;
		for (size_t i = 0; i < nodes.size(); i++) {
			BPoint at = _ToView(nodes[i]);
			float distance = hypotf(at.x - where.x, at.y - where.y);
			if (distance <= _Radius(nodes[i]) + 3 && distance < best) {
				best = distance;
				found = static_cast<int32>(i);
			}
		}
		return found;
	}

	/** the line under a point (not at a node), and whether the point is nearer to the first of its nodes */
	int32 _EdgeAt(BPoint where, bool* nearFrom) const
	{
		const std::vector<Node>& nodes = fGraph.Nodes();
		const std::vector<Edge>& edges = fGraph.Edges();
		int32 found = -1;
		float best = 6.0f;	// the pixels around a line that are the line
		const bool circular = fGraph.Circular().active;
		for (size_t i = 0; i < edges.size(); i++) {
			const BPoint a = _ToView(nodes[edges[i].from]), b = _ToView(nodes[edges[i].to]);
			float along = 0;
			const float distance = circular ? sen::graph::DistanceToBezier(where.x, where.y, _Curve(static_cast<int32>(i)), &along)
				: DistanceToSegment(where, a, b);
			if (distance < best) {
				best = distance;
				found = static_cast<int32>(i);
				*nearFrom = circular ? along <= 0.5f : hypotf(where.x - a.x, where.y - a.y) <= hypotf(where.x - b.x, where.y - b.y);
			}
		}
		return found;
	}

	// ---- the circular layout

	/** the curve of a line, on the screen: from rim to rim, and an arrow is not under its node */
	sen::graph::Curve _Curve(int32 index) const
	{
		const Edge& edge = fGraph.Edges()[index];
		return fGraph.EdgeCurve(index, fScale, fOffset.x, fOffset.y, _Radius(fGraph.Nodes()[edge.from]),
			_Radius(fGraph.Nodes()[edge.to]) + (edge.reciprocal && !edge.directed ? 0 : 1));
	}

	/** the radius of the largest node on the screen: the arcs and the names are outside of it */
	float _Extent() const
	{
		float extent = 0;
		for (const Node& node : fGraph.Nodes())
			extent = std::max(extent, _Radius(node));
		return extent;
	}

	/** the names of the types on the arcs, for the legend */
	void _NameGroups()
	{
		fGroupNames.clear();
		for (const sen::graph::CircularArc& arc : fGraph.Circular().arcs)
			fGroupNames[arc.group] = sen::lookup::NameOfType(arc.group.c_str());
	}

	/** the arcs of the types around the circle */
	void _DrawArcs(float extent)
	{
		const sen::graph::CircularGeometry& circle = fGraph.Circular();
		if (circle.arcs.size() < 2)
			return;
		const BPoint center(circle.centerX * fScale + fOffset.x, circle.centerY * fScale + fOffset.y);
		const float radius = circle.radius * fScale + extent + 6;
		SetPenSize(3.0f);
		for (const sen::graph::CircularArc& arc : circle.arcs) {
			SetHighColor(Color(sen::graph::GroupColor(arc.group, fDark), 110));
			// (the view counts degrees counterclockwise, the layout radians clockwise)
			StrokeArc(center, radius, radius, -arc.endAngle * 180 / kPi, (arc.endAngle - arc.startAngle) * 180 / kPi);
		}
	}

	/** which colour is which type, in the corner */
	void _DrawLegend(const BFont& font, const font_height& height, const sen::graph::Palette& palette)
	{
		size_t more = 0;
		const float line = height.ascent + height.descent + 4;
		const std::vector<std::string> groups = fGraph.LegendGroups(std::max(1, static_cast<int>((Bounds().Height() - 4) / line)), &more);
		float top = 14;
		for (const std::string& group : groups) {
			const BString name(fGroupNames[group].c_str());
			rgb_color halo = Color(palette.background, 200);
			SetHighColor(halo);
			FillRect(BRect(6, top - height.ascent, 28 + font.StringWidth(name.String()), top + height.descent + 2));
			SetHighColor(Color(sen::graph::GroupColor(group, fDark)));
			FillEllipse(BPoint(14, top - height.ascent / 2 + 2), 4, 4);
			SetHighColor(Color(palette.text));
			DrawString(name.String(), BPoint(24, top + 2));
			top += line;
		}
		if (more > 0) {
			BString rest;
			rest.SetToFormat("+ %zu more", more);
			SetHighColor(Color(palette.edgeText));
			DrawString(rest.String(), BPoint(24, top + 2));
		}
	}

	/**
	 * The names around a circle that is fitted into the view end at its edge (the ones at the sides have more room than those at the top and the bottom).
	 * A view that was zoomed or moved shows them as they are.
	 */
	void _ShortenRadialLabels(const std::vector<bool>& shown, std::vector<BString>& texts, float extent, const BFont& font) const
	{
		const BRect bounds(Bounds());
		for (size_t i = 0; fAutoFit && i < fGraph.Nodes().size(); i++) {
			if (!shown[i])
				continue;
			const sen::graph::RadialLabel label = fGraph.RadialLabelAt(static_cast<int>(i), fScale, fOffset.x, fOffset.y, extent);
			const float angle = fGraph.Nodes()[i].angle;
			const float x = cosf(angle), y = sinf(angle);
			float room = 1e6f;
			if (fabsf(x) > 0.001f)
				room = std::min(room, (x > 0 ? bounds.right - label.x : label.x - bounds.left) / fabsf(x));
			if (fabsf(y) > 0.001f)
				room = std::min(room, (y > 0 ? bounds.bottom - label.y : label.y - bounds.top) / fabsf(y));
			// (half a line for the height of the text, and never so short that nothing is left of it)
			font.TruncateString(&texts[i], B_TRUNCATE_END, std::max(room - 8, 40.0f));
		}
	}

	/** the names around the circle, each along the line from the middle through its node */
	void _DrawRadialLabels(const std::vector<bool>& shown, const std::vector<BString>& texts, float extent, const BFont& font,
		const font_height& height)
	{
		for (size_t i = 0; i < fGraph.Nodes().size(); i++) {
			if (!shown[i])
				continue;
			const sen::graph::RadialLabel label = fGraph.RadialLabelAt(static_cast<int>(i), fScale, fOffset.x, fOffset.y, extent);
			const float turn = label.degrees * kPi / 180;
			const float alongX = cosf(turn), alongY = sinf(turn);
			BPoint start(label.x, label.y);
			if (label.endsThere) {
				const float width = font.StringWidth(texts[i].String());
				start.x -= alongX * width;
				start.y -= alongY * width;
			}
			// (the middle of the small letters is on the line)
			const float down = height.ascent * 0.35f;
			start.x -= alongY * down;
			start.y += alongX * down;
			BFont turned(font);
			turned.SetRotation(-label.degrees);
			SetFont(&turned);
			DrawString(texts[i].String(), start);
		}
		SetFont(&font);
	}

	/** the marked nodes are those that are not dimmed; false if none of them is in the graph */
	bool _ApplyMarks()
	{
		fNeighbors.assign(fGraph.Nodes().size(), false);
		bool any = false;
		for (const std::string& id : fMarked) {
			const int32 node = fGraph.IndexOf(id);
			if (node >= 0)
				fNeighbors[node] = any = true;
		}
		return any;
	}

	void _FitMarked()
	{
		float left = 0, top = 0, right = 0, bottom = 0;
		bool first = true;
		for (size_t i = 0; i < fGraph.Nodes().size(); i++) {
			if (!fNeighbors[i])
				continue;
			const Node& node = fGraph.Nodes()[i];
			left = first ? node.x : std::min(left, node.x);
			right = first ? node.x : std::max(right, node.x);
			top = first ? node.y : std::min(top, node.y);
			bottom = first ? node.y : std::max(bottom, node.y);
			first = false;
		}
		const float margin = 60;
		const BRect bounds(Bounds());
		const float width = std::max(right - left, 1.0f), height = std::max(bottom - top, 1.0f);
		fScale = std::min(std::max(bounds.Width() - 2 * margin, 50.0f) / width, std::max(bounds.Height() - 2 * margin, 50.0f) / height);
		fScale = std::min(std::max(fScale, 0.05f), 1.6f);
		fOffset.x = bounds.Width() / 2 - (left + right) / 2 * fScale;
		fOffset.y = bounds.Height() / 2 - (top + bottom) / 2 * fScale;
		fAutoFit = false;
		fNeedFit = false;
	}

	/** where the label of a line is */
	BPoint _Middle(int32 index) const
	{
		if (fGraph.Circular().active) {
			const sen::graph::Point point = sen::graph::BezierPoint(_Curve(index), 0.5f);
			return BPoint(point.x, point.y);
		}
		const Edge& edge = fGraph.Edges()[index];
		const BPoint a = _ToView(fGraph.Nodes()[edge.from]), b = _ToView(fGraph.Nodes()[edge.to]);
		return BPoint((a.x + b.x) / 2, (a.y + b.y) / 2);
	}

	void _SelectEdge(int32 edge)
	{
		fMarking = false;
		fSelected = -1;
		fSelectedEdge = edge;
		fNeighbors.assign(fGraph.Nodes().size(), false);
		if (edge >= 0) {
			fNeighbors[fGraph.Edges()[edge].from] = true;
			fNeighbors[fGraph.Edges()[edge].to] = true;
		}
		_SelectionChanged();
		Invalidate();
	}

	void _Select(int32 node)
	{
		fMarking = false;
		fSelectedEdge = -1;
		fSelected = node;
		fNeighbors.assign(fGraph.Nodes().size(), false);
		if (node >= 0) {
			for (const Edge& edge : fGraph.Edges()) {
				if (edge.from == node)
					fNeighbors[edge.to] = true;
				else if (edge.to == node)
					fNeighbors[edge.from] = true;
			}
		}
		_SelectionChanged();
		Invalidate();
	}

	void _SelectionChanged()
	{
		if (Window() != NULL)
			Window()->PostMessage(kSelectionChanged);
	}

	void _Zoom(BPoint where, float factor)
	{
		_ClearCard();
		float scale = std::min(std::max(fScale * factor, 0.05f), 6.0f);
		factor = scale / fScale;
		fAutoFit = false;
		fOffset.x = where.x - (where.x - fOffset.x) * factor;
		fOffset.y = where.y - (where.y - fOffset.y) * factor;
		fScale = scale;
		Invalidate();
	}

	/** the circle with its names around it */
	void _FitCircle()
	{
		const sen::graph::CircularGeometry& circle = fGraph.Circular();
		const BRect bounds(Bounds());
		BFont font(be_plain_font);
		float longest = 0;
		for (const Node& node : fGraph.Nodes())
			longest = std::max(longest, font.StringWidth(sen::graph::ShownName(node.label).c_str()));
		const float half = std::min(bounds.Width(), bounds.Height()) / 2;
		// (the names do not grow with the zoom: what they need is taken off first, but not more than a part of the view: they are shortened then)
		// (a few nodes do not need a large circle: their names get more of the view)
		const float margin = std::min(longest + 30, half * (fGraph.Nodes().size() <= 24 ? 0.56f : 0.42f));
		fScale = std::min(std::max((half - margin) / circle.radius, 0.05f), 2.5f);
		fOffset.x = bounds.Width() / 2 - circle.centerX * fScale;
		fOffset.y = bounds.Height() / 2 - circle.centerY * fScale;
		fNeedFit = false;
		fAutoFit = true;
	}

	void _Fit()
	{
		if (fGraph.Circular().active) {
			_FitCircle();
			return;
		}
		float left, top, right, bottom;
		fGraph.Bounds(&left, &top, &right, &bottom);
		const float margin = 50;
		BRect bounds(Bounds());
		float width = std::max(right - left, 1.0f), height = std::max(bottom - top, 1.0f);
		fScale = std::min(std::max(bounds.Width() - 2 * margin, 50.0f) / width, std::max(bounds.Height() - 2 * margin, 50.0f) / height);
		fScale = std::min(fScale, 2.5f);
		fOffset.x = bounds.Width() / 2 - (left + width / 2) * fScale;
		fOffset.y = bounds.Height() / 2 - (top + height / 2) * fScale;
		fNeedFit = false;
		fAutoFit = true;
	}

	sen::graph::Graph	fGraph;
	std::vector<bool>	fNeighbors;		///< the nodes that the selected one is connected to
	BString				fMessage;
	float				fScale;
	BPoint				fOffset;
	bool				fNeedFit;
	bool				fAutoFit;		///< the graph is fitted into the view, and stays so when the view is resized (until it is zoomed or moved)
	BSize				fSize;
	int32				fHover;
	int32				fSelected;
	enum { kNoCard, kNodeCard, kEdgeCard };
	sen::EntityCard*	fCard;			///< the card of what is under the mouse (an object or a line), drawn next to it with a translucent background
	int32				fCardKind;
	int32				fCardIndex;		///< the node or the line that the card is of
	bool				fCardNearFrom;	///< for a line: the card is of the first of its nodes (else of the second)
	BPoint				fCardAnchor;	///< where the card belongs to (the middle of the node, a point of the line)
	float				fCardDistance;	///< how far from the anchor the card starts
	sen::EntityCard::Align	fCardAlign;	///< beside the anchor: in the middle of it, or above or below it (a line must not run under the card)
	bool				fCardHot;		///< the mouse is on the card: it lights up
	bool				fOverlays;
	std::function<sen::EntityCard*(const std::string&)>	fLoadCard;
	std::function<BBitmap*(const std::string&)>	fLoadPicture;
	std::map<std::string, BBitmap*>	fPictures;		///< by the id of the node, NULL: the object has none
	std::map<std::string, BBitmap*>	fDiscs;			///< the pictures as discs of the size at which they were drawn last
	std::vector<std::string>	fPicturesWanted;	///< in view, not read yet
	bool				fLoadPending = false;
	std::vector<std::string>	fMarked;	///< emphasised from outside (Mark())
	bool				fMarking = false;	///< ... and some of them are in the graph: fNeighbors says which
	int32				fHoverEdge;
	int32				fSelectedEdge;
	BPoint				fMouse;
	BPoint				fLast;
	bool				fDragging;
	bool				fDark;
	std::map<std::string, std::string>	fGroupNames;	///< the names of the types on the arcs
	std::vector<bool>	fNodeLabelShown;	///< what the last drawing showed (the SVG has the same)
	std::vector<std::string>	fNodeTexts;	///< ... and the names around a circle, as they were shortened
	std::vector<bool>	fEdgeLabelShown;
};


void
GraphView::Draw(BRect)
{
	const sen::graph::Palette palette = sen::graph::PaletteFor(fDark);
	const rgb_color background = Color(palette.background);
	const rgb_color textColor = Color(palette.text);
	SetLowColor(background);
	FillRect(Bounds(), B_SOLID_LOW);

	BFont font(be_plain_font);
	SetFont(&font);
	font_height height;
	font.GetHeight(&height);

	const std::vector<Node>& nodes = fGraph.Nodes();
	if (nodes.empty()) {
		SetHighColor(Color(palette.edgeText));
		BRect bounds(Bounds());
		BString text(fMessage.IsEmpty() ? "No related objects yet" : fMessage.String());
		DrawString(text.String(), BPoint((bounds.Width() - font.StringWidth(text.String())) / 2, bounds.Height() / 2));
		return;
	}

	if (fNeedFit)
		_Fit();

	SetDrawingMode(B_OP_ALPHA);
	SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);

	const bool selectingNode = fSelected >= 0, selectingEdge = fSelectedEdge >= 0;
	const bool selecting = selectingNode || selectingEdge || fMarking;
	const bool manyNodes = nodes.size() > 60;
	const std::vector<Edge>& edges = fGraph.Edges();

	// is a line one of those that are emphasised: the ones of the selected node, the selected line, the one under the mouse
	auto emphasised = [&](size_t index) {
		const Edge& edge = edges[index];
		return (selectingNode && (edge.from == fSelected || edge.to == fSelected)) || static_cast<int32>(index) == fSelectedEdge
			|| static_cast<int32>(index) == fHoverEdge;
	};

	const bool circular = fGraph.Circular().active;
	const float extent = circular ? _Extent() : 0;
	if (circular)
		_DrawArcs(extent);

	// circular: a curve for each edge, the emphasised ones last, so that they are on top. They are see-through and hundreds lie on top of each other:
	// with a solid pattern the app_server darkens the pixels each time and leaves black patches (sento/docs/haiku-issues.md), so they are drawn with a
	// pattern of two colours that are the same.
	if (circular)
		PushState();
	for (int pass = 0; circular && pass < 2; pass++) {
		for (size_t index = 0; index < edges.size(); index++) {
			const Edge& edge = edges[index];
			const bool strong = emphasised(index);
			if (strong != (pass == 1))
				continue;
			const bool active = !selecting || strong || (fMarking && fNeighbors[edge.from] && fNeighbors[edge.to]);
			const sen::graph::Curve curve = _Curve(static_cast<int32>(index));
			BPoint points[4];
			for (int i = 0; i < 4; i++)
				points[i].Set(curve.p[i].x, curve.p[i].y);
			rgb_color color = Color(strong ? palette.emphasis : (edge.meta ? palette.metaEdge : palette.edge));
			color.alpha = sen::graph::CircularEdgeAlpha(strong, !active, nodes.size());
			SetHighColor(color);
			SetLowColor(color);
			SetPenSize(strong ? sen::graph::kStrongLineWidth : sen::graph::kLineWidth);
			StrokeBezier(points, B_MIXED_COLORS);

			const BPoint a = _ToView(nodes[edge.from]), b = _ToView(nodes[edge.to]);
			if ((!edge.reciprocal || edge.directed)
					&& hypotf(b.x - a.x, b.y - a.y) > _Radius(nodes[edge.from]) + _Radius(nodes[edge.to]) + 9) {
				const BPoint end = points[3];
				const float length = std::max(hypotf(end.x - points[2].x, end.y - points[2].y), 0.01f);
				const float dx = (end.x - points[2].x) / length, dy = (end.y - points[2].y) / length;
				const float size = 7;
				BPoint left(end.x - dx * size - dy * size / 2.5f, end.y - dy * size + dx * size / 2.5f);
				BPoint right(end.x - dx * size + dy * size / 2.5f, end.y - dy * size - dx * size / 2.5f);
				FillTriangle(end, left, right);
			}
		}
	}
	if (circular)
		PopState();

	// the edges: a line to the rim of the node, an arrow if the relation is in one direction only
	for (size_t index = 0; !circular && index < edges.size(); index++) {
		const Edge& edge = edges[index];
		const bool strong = emphasised(index);
		const bool active = !selecting || strong || (fMarking && fNeighbors[edge.from] && fNeighbors[edge.to]);
		const Node& from = nodes[edge.from];
		const Node& to = nodes[edge.to];
		BPoint a = _ToView(from), b = _ToView(to);
		float dx = b.x - a.x, dy = b.y - a.y;
		float length = std::max(hypotf(dx, dy), 0.01f);
		dx /= length;
		dy /= length;
		const float startRadius = _Radius(from), endRadius = _Radius(to) + (edge.reciprocal ? 0 : 1);
		BPoint start(a.x + dx * startRadius, a.y + dy * startRadius), end(b.x - dx * endRadius, b.y - dy * endRadius);

		rgb_color color = Color(edge.meta ? palette.metaEdge : palette.edge);
		if (strong)
			color = Color(palette.emphasis);
		color.alpha = active ? 255 : 50;
		SetHighColor(color);
		SetPenSize(strong ? sen::graph::kStrongLineWidth : sen::graph::kLineWidth);
		StrokeLine(start, end);

		if (!edge.reciprocal && length > startRadius + endRadius + 8) {
			const float size = 7;
			BPoint left(end.x - dx * size - dy * size / 2.5f, end.y - dy * size + dx * size / 2.5f);
			BPoint right(end.x - dx * size + dy * size / 2.5f, end.y - dy * size - dx * size / 2.5f);
			FillTriangle(end, left, right);
		}
	}

	// Which labels are drawn. The wanted ones are placed by their importance, and one that would lie on another that is placed is left out: the node that is
	// selected or under the mouse, the nodes it is connected to, the selected line, then the lines of the selected node (if it has not many), the hubs,
	// the rest.
	std::vector<bool> edgeLabelShown(edges.size(), false), nodeLabelShown(nodes.size(), false);
	std::vector<BString> nodeTexts(nodes.size()), edgeTexts(edges.size());
	{
		struct Candidate {
			bool	isNode;
			size_t	index;
			int		priority;
			BRect	rect;
		};
		std::vector<Candidate> candidates;
		const int selectedDegree = selectingNode ? nodes[fSelected].degree : 0;

		for (size_t i = 0; i < nodes.size(); i++) {
			const Node& node = nodes[i];
			const bool chosen = static_cast<int32>(i) == fSelected || static_cast<int32>(i) == fHover;
			const bool related = selecting && fNeighbors[i];
			bool wanted = chosen || related;
			if (!wanted && !selecting)
				wanted = circular || !manyNodes || fScale >= 1.0f || (node.degree >= 3 && fScale >= 0.4f);
			if (!wanted)
				continue;
			BString label(node.label.c_str());
			if (label.CountChars() > 28)
				label.TruncateChars(27).Append(B_UTF8_ELLIPSIS);
			nodeTexts[i] = label;
			if (circular)
				continue;	// (around the circle: placed below)
			const BPoint at = _ToView(node);
			const float width = font.StringWidth(label.String());
			const BPoint where(at.x - width / 2, at.y + _Radius(node) + height.ascent + 2);
			Candidate candidate = {true, i, chosen ? 0 : (related ? 1 : (node.degree >= 3 ? 4 : 6)),
				BRect(where.x - 2, where.y - height.ascent, where.x + width + 2, where.y + height.descent)};
			candidates.push_back(candidate);
		}

		for (size_t index = 0; index < edges.size(); index++) {
			const Edge& edge = edges[index];
			const bool direct = static_cast<int32>(index) == fSelectedEdge || static_cast<int32>(index) == fHoverEdge;
			const bool ofSelected = selectingNode && (edge.from == fSelected || edge.to == fSelected) && selectedDegree <= 8;
			bool wanted = direct || ofSelected;
			if (!wanted && !selecting)
				wanted = circular ? edges.size() <= 12 : !((manyNodes && fScale < 1.2f) || fScale < 0.7f);	// (in the circle the lines meet: few labels)
			if (!wanted)
				continue;
			BString label = EdgeLabel(edge);
			if (label.IsEmpty())
				continue;
			edgeTexts[index] = label;
			const BPoint middle = _Middle(static_cast<int32>(index));
			const float width = font.StringWidth(label.String());
			const BPoint at(middle.x - width / 2, middle.y + height.ascent / 2 - 1);
			Candidate candidate = {false, index, direct ? 0 : (ofSelected ? 2 : 5),
				BRect(at.x - 2, at.y - height.ascent, at.x + width + 2, at.y + height.descent)};
			candidates.push_back(candidate);
		}

		std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.priority < b.priority; });
		std::vector<BRect> placed;
		// no label runs over a thumbnail, except that of the node that is chosen or under the mouse
		std::vector<BRect> pictured;
		for (const Node& node : nodes) {
			if (_Picture(node) == NULL)
				continue;
			const BPoint at = _ToView(node);
			const float inner = _Radius(node) * 0.8f;
			pictured.push_back(BRect(at.x - inner, at.y - inner, at.x + inner, at.y + inner));
		}
		for (const Candidate& candidate : candidates) {
			bool free = Bounds().Intersects(candidate.rect);
			for (size_t i = 0; free && i < placed.size(); i++)
				free = !placed[i].Intersects(candidate.rect);
			for (size_t i = 0; free && candidate.priority > 0 && i < pictured.size(); i++)
				free = !pictured[i].Intersects(candidate.rect);
			if (!free)
				continue;
			placed.push_back(candidate.rect);
			(candidate.isNode ? nodeLabelShown : edgeLabelShown)[candidate.index] = true;
		}
	}

	// around the circle the names are kept apart by their angle: the chosen one first, then the related ones, the hubs, the others
	if (circular) {
		std::vector<int> priority(nodes.size(), -1);
		for (size_t i = 0; i < nodes.size(); i++) {
			if (nodeTexts[i].IsEmpty())
				continue;
			const bool chosen = static_cast<int32>(i) == fSelected || static_cast<int32>(i) == fHover;
			priority[i] = chosen ? 0 : (selecting && fNeighbors[i] ? 1 : (nodes[i].degree >= 3 ? 4 : 6));
		}
		nodeLabelShown = fGraph.RadialLabels(priority, fGraph.Circular().radius * fScale + fGraph.RadialLabelDistance(extent),
			height.ascent + height.descent);
		_ShortenRadialLabels(nodeLabelShown, nodeTexts, extent, font);
	}
	fNodeTexts.clear();
	for (size_t i = 0; circular && i < nodes.size(); i++)
		fNodeTexts.push_back(nodeTexts[i].String());

	fNodeLabelShown = nodeLabelShown;
	fEdgeLabelShown = edgeLabelShown;

	// the labels of the edges
	for (size_t index = 0; index < edges.size(); index++) {
		if (!edgeLabelShown[index])
			continue;
		const Edge& edge = edges[index];
		const bool strong = selecting ? emphasised(index) : static_cast<int32>(index) == fHoverEdge;
		const BPoint middle = _Middle(static_cast<int32>(index));
		float width = font.StringWidth(edgeTexts[index].String());
		BPoint at(middle.x - width / 2, middle.y + height.ascent / 2 - 1);
		rgb_color halo = background;
		halo.alpha = 200;
		SetHighColor(halo);
		FillRect(BRect(at.x - 2, at.y - height.ascent, at.x + width + 2, at.y + height.descent));
		SetHighColor(strong ? textColor : Color(palette.edgeText));
		DrawString(edgeTexts[index].String(), at);
	}

	// the nodes
	for (size_t i = 0; i < nodes.size(); i++) {
		const Node& node = nodes[i];
		const bool dimmed = selecting && static_cast<int32>(i) != fSelected && !fNeighbors[i];
		const bool strong = static_cast<int32>(i) == fSelected || static_cast<int32>(i) == fHover || (fMarking && fNeighbors[i]);
		BPoint at = _ToView(node);
		float radius = _Radius(node) + (strong ? 2 : 0);

		if (_ShowsPictures() && fPictures.find(node.id) == fPictures.end()
				&& Bounds().InsetByCopy(-sen::graph::kPictureSize, -sen::graph::kPictureSize).Contains(at))
			fPicturesWanted.push_back(node.id);

		rgb_color color = Color(sen::graph::GroupColor(node.group, fDark));
		color.alpha = dimmed ? 90 : 255;
		BBitmap* picture = _Picture(node);
		BBitmap* disc = picture != NULL ? _Disc(node.id, picture, radius) : NULL;
		if (disc != NULL) {
			// the thumbnail in a ring of the colour of its group, copied at its own size on whole pixels (see DiscDiameter)
			const float half = disc->Bounds().Width() / 2;
			DrawBitmap(disc, BPoint(roundf(at.x - half), roundf(at.y - half)));
			if (dimmed) {
				rgb_color veil = background;
				veil.alpha = 165;
				SetHighColor(veil);
				FillEllipse(at, radius, radius);
			}
			SetHighColor(color);
			SetPenSize(2.5f);
			StrokeEllipse(at, radius, radius);
			if (strong) {
				SetHighColor(Color(palette.emphasis));
				SetPenSize(2.0f);
				StrokeEllipse(at, radius + 2.5f, radius + 2.5f);
			}
			continue;
		}
		SetHighColor(color);
		FillEllipse(at, radius, radius);
		rgb_color ring = strong ? Color(palette.emphasis) : background;
		ring.alpha = dimmed ? 90 : 255;
		SetHighColor(ring);
		SetPenSize(strong ? 2.0f : 1.2f);
		StrokeEllipse(at, radius, radius);
	}
	if (!fPicturesWanted.empty() && !fLoadPending) {
		fLoadPending = true;
		BMessage load(kLoadPictures);
		Looper()->PostMessage(&load, this);
	}

	// the names
	if (circular) {
		SetHighColor(textColor);
		_DrawRadialLabels(nodeLabelShown, nodeTexts, extent, font, height);
		_DrawLegend(font, height, palette);
	}
	for (size_t i = 0; !circular && i < nodes.size(); i++) {
		if (!nodeLabelShown[i])
			continue;
		const Node& node = nodes[i];
		BPoint at = _ToView(node);
		float width = font.StringWidth(nodeTexts[i].String());
		BPoint where(at.x - width / 2, at.y + _Radius(node) + height.ascent + 2);
		rgb_color halo = background;
		halo.alpha = 210;
		SetHighColor(halo);
		FillRect(BRect(where.x - 2, where.y - height.ascent, where.x + width + 2, where.y + height.descent));
		SetHighColor(textColor);
		DrawString(nodeTexts[i].String(), where);
	}

	// the card of what is under the mouse: over everything, and the graph shows through
	if (fCard != NULL)
		fCard->Draw(this, Bounds(), fCardAnchor, fCardDistance, fDark, fCardHot, fCardAlign);
}


// ---- the window

struct WorkRequest {
	bool								collect;
	bool								withMeta;
	bool								withUnconnected;
	bool								withOntologies;
	bool								showPrivate;		///< off: what is marked private (access rights) is left out
	time_t								since;				///< 0, or the time from which on the objects that were changed (and what they are related to) are shown
	sen::graph::LayoutKind				layout;
	bool								scoped;				///< only the objects of @c seeds (and, with @c neighbors, what they are related to directly)
	bool								neighbors;
	std::vector<std::string>			seeds;
	sen::graph::Graph					all;
	std::map<std::string, entry_ref>	refs;
	std::map<std::string, time_t>		modified;
	bool								truncated;
	int32								objects;
};


struct WorkResult {
	sen::graph::Graph					shown;
	sen::graph::Graph					all;
	std::map<std::string, entry_ref>	refs;
	std::map<std::string, time_t>		modified;
	bool								truncated;
	int32								objects;
	status_t							error;
};


GraphWindow::GraphWindow(SenConfigHandler* config)
	:
	BWindow(BRect(100, 100, 1060, 740), "SEN Graph", B_DOCUMENT_WINDOW, B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fSavePanel(NULL),
	fConfig(config),
	fSelectionOnly(false),
	fContextPrivate(false),
	fWorker(new Worker("SEN graph")),
	fWorking(false),
	fTruncated(false),
	fObjects(0),
	fLiveRun(false),
	fCollecting(false),
	fLiveAgain(false),
	fLiveRunner(NULL),
	fHasFocus(false),
	fScopeFiles(0),
	fAgain(false),
	fKeepView(false),
	fShowRunner(NULL),
	fShowingSince(0)
{
	fView = new GraphView();
	fView->SetCardLoader([this](const std::string& id) { return _LoadCard(id); });
	fView->SetPictureLoader([this](const std::string& id) { return _LoadPicture(id); });
	fMeta = new BMenuItem("Classifications and contexts", new BMessage(kShowMeta));
	fUnconnected = new BMenuItem("Objects without relations", new BMessage(kShowUnconnected));
	fShowPrivate = new BMenuItem("Private objects", new BMessage(kShowPrivate));
	fScopeItem = new BMenuItem("Selection only", new BMessage(kShowSelection));
	fScopeItem->SetEnabled(false);
	fNeighborsItem = new BMenuItem("Direct neighbors", new BMessage(kShowNeighbors));
	fNeighborsItem->SetMarked(true);
	fNeighborsItem->SetEnabled(false);
	BPopUpMenu* show = new BPopUpMenu("Show", false, false);
	show->AddItem(fMeta);
	show->AddItem(fUnconnected);
	show->AddSeparatorItem();
	show->AddItem(fShowPrivate);
	show->AddSeparatorItem();
	show->AddItem(fScopeItem);
	show->AddItem(fNeighborsItem);
	fShowField = new BMenuField("show", "Show:", show);
	_UpdateShowLabel();
	_FollowContext();

	BPopUpMenu* layout = new BPopUpMenu("Layout");	// (one of them is marked and is the label)
	BMessage* neural = new BMessage(kLayout);
	neural->AddString("layout", "neural");
	BMessage* circular = new BMessage(kLayout);
	circular->AddString("layout", "circular");
	layout->AddItem(fNeural = new BMenuItem("Neural", neural));
	layout->AddItem(fCircular = new BMenuItem("Circular", circular));
	BMenuField* layoutField = new BMenuField("layout", "Layout:", layout);
	fFrame = new sen::graph::TimeFrameSlider("frame", "Time frame", new BMessage(kTimeFrame));
	fFrame->SetToolTip("Review objects changed during this time frame, along with the objects related to them.");
	fFrame->SetExplicitMinSize(BSize(240, B_SIZE_UNSET));
	fSync = new BCheckBox("sync", "Sync with Akita", new BMessage(kSyncToggled));
	fDark = new BCheckBox("dark", "Dark", new BMessage(kDark));
	fPreview = new BCheckBox("preview", "Preview", new BMessage(kPreviewToggled));
	fPreview->SetValue(B_CONTROL_ON);
	// dark or light as it was chosen last time (a field of the settings), else as the colours of the system are
	bool dark = false;
	BMessage settings;
	if (fConfig != NULL && fConfig->GetConfig(&settings) == B_OK && settings.FindBool(sen::key::kDarkMode, &dark) == B_OK)
		fView->SetDark(dark);
	fDark->SetValue(fView->Dark() ? B_CONTROL_ON : B_CONTROL_OFF);
	(strcmp(settings.GetString(sen::key::kGraphLayout, "neural"), "circular") == 0 ? fCircular : fNeural)->SetMarked(true);
	bool sync = false;
	if (settings.FindBool(sen::key::kGraphSync, &sync) == B_OK && sync) {
		fSync->SetValue(B_CONTROL_ON);
		PostMessage(kSyncStart);
	}
	fRefresh = new BButton("refresh", "Refresh", new BMessage(kRefresh));
	// one popup for the ways to save: its title is what its field shows
	BPopUpMenu* saveMenu = new BPopUpMenu("Save" B_UTF8_ELLIPSIS, false, false);
	saveMenu->AddItem(new BMenuItem("Graph as SVG" B_UTF8_ELLIPSIS, new BMessage(kSave)));
	fSaveSelection = new BMenuItem("Selection as SVG" B_UTF8_ELLIPSIS, new BMessage(kSaveSelection));
	fSaveSelection->SetEnabled(false);
	saveMenu->AddItem(fSaveSelection);
	BMenuField* saveField = new BMenuField("save", NULL, saveMenu);
	fStatus = new BStringView("status", "");

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.AddGroup(B_HORIZONTAL)
			.Add(fShowField)
			.Add(layoutField)
			.Add(fPreview)
			.Add(fDark)
			.Add(fSync)
			.AddGlue()
			.Add(fFrame)
			.Add(saveField)
			.Add(fRefresh)
		.End()
		.Add(fView, 10.0f)
		.AddGroup(B_HORIZONTAL, 0)
			.Add(fStatus)
			.AddGlue()
			.AddStrut(B_V_SCROLL_BAR_WIDTH)	// (the resize handle of a document window is in the corner)
		.End()
	.End();

	fView->SetMessage("Loading objects" B_UTF8_ELLIPSIS);
	_Start(true);
}


GraphWindow::~GraphWindow()
{
	// (the worker quits when the work that it is doing is done: the window does not wait for it)
	fWorker->Finish();
	delete fSavePanel;
	delete fLiveRunner;
	delete fShowRunner;
}


bool
GraphWindow::QuitRequested()
{
	if (_Syncing())
		_Sync(false);
	_StopWatching();
	return true;
}


void
GraphWindow::_StopWatching()
{
	stop_watching(BMessenger(this));
	for (BQuery* query : fQueries)
		delete query;
	fQueries.clear();
}


// The nodes of the graph are watched for what changes in them (an attribute of SEN: the relations, the id; their name), and the objects of SEN by a live query for each volume
// (a new object, one that is gone). What changes is read again after a moment of quiet, see _Changed().
void
GraphWindow::_Watch()
{
	stop_watching(BMessenger(this));
	size_t watched = 0;
	for (const auto& object : fRefs) {
		if (watched >= kMaxWatched)
			break;	// (what is not watched is found by a click on Refresh)
		BNode node(&object.second);
		node_ref ref;
		if (node.InitCheck() == B_OK && node.GetNodeRef(&ref) == B_OK && watch_node(&ref, B_WATCH_ATTR | B_WATCH_NAME, BMessenger(this)) == B_OK)
			watched++;
	}

	if (fQueries.empty()) {
		BVolumeRoster roster;
		BVolume volume;
		while (roster.GetNextVolume(&volume) == B_OK) {
			if (!volume.KnowsQuery())
				continue;
			BQuery* query = new BQuery();
			BString predicate(sen::attr::kId);
			predicate << "==*";
			if (query->SetVolume(&volume) == B_OK && query->SetPredicate(predicate.String()) == B_OK && query->SetTarget(BMessenger(this)) == B_OK && query->Fetch() == B_OK)
				fQueries.push_back(query);
			else
				delete query;
		}
	}
}


void
GraphWindow::_ScheduleLive(bigtime_t delay)
{
	delete fLiveRunner;
	fLiveRunner = new BMessageRunner(BMessenger(this), new BMessage(kLiveRefresh), delay, 1);
}


void
GraphWindow::_Changed(const BMessage* message)
{
	if (message->what == B_NODE_MONITOR) {
		// of the attributes only those of SEN and the access level count (the relations, the ids, what is private): a thumbnail or the position of an icon does not change the graph
		if (message->GetInt32("opcode", 0) == B_ATTR_CHANGED && strncmp(message->GetString("attr", ""), "SEN:", 4) != 0
			&& strcmp(message->GetString("attr", ""), sen::access::kAttribute) != 0)
			return;
	}
	_ScheduleLive(kLiveQuietTime);
}


/** The card of what is under the mouse (an object: what Shoji would show of it, a line each, read-only; a relation: its icon and label) is drawn by the view over the
 *  graph; the window knows the file of a node, the checkbox switches the cards off. */
void
GraphWindow::_UpdatePreview()
{
	fView->SetOverlays(fPreview->Value() == B_CONTROL_ON);
}


/** The card of the file of a node, NULL if the node is no file that is known or its card cannot be made. */
sen::EntityCard*
GraphWindow::_LoadCard(const std::string& id) const
{
	auto found = fRefs.find(id);
	if (found == fRefs.end())
		return NULL;

	sen::EntityCard* card = new sen::EntityCard();
	if (card->Load(found->second) != B_OK) {
		delete card;
		return NULL;
	}
	return card;
}


/** The thumbnail of the file of a node as the disc that the node shows, NULL if it has none. */
BBitmap*
GraphWindow::_LoadPicture(const std::string& id) const
{
	auto found = fRefs.find(id);
	if (found == fRefs.end())
		return NULL;

	BNode node(&found->second);
	attr_info info;
	if (node.InitCheck() != B_OK || node.GetAttrInfo("Media:Thumbnail", &info) != B_OK || info.size <= 0 || info.size > 4 * 1024 * 1024)
		return NULL;
	BMallocIO data;
	data.SetSize(info.size);
	if (node.ReadAttr("Media:Thumbnail", info.type, 0, (void*)data.Buffer(), info.size) != info.size)
		return NULL;
	BBitmap* picture = BTranslationUtils::GetBitmap(&data);
	if (picture == NULL)
		return NULL;
	// (a translator may give grey or indexed pixels)
	if (picture->ColorSpace() != B_RGB32 && picture->ColorSpace() != B_RGBA32) {
		BBitmap* converted = new BBitmap(picture->Bounds(), B_RGB32);
		if (!converted->IsValid() || converted->ImportBits(picture) != B_OK) {
			delete converted;
			converted = NULL;
		}
		delete picture;
		picture = converted;
		if (picture == NULL)
			return NULL;
	}

	// what is kept: a square of the picture, opaque; the discs of the zoom are made from it (GraphView::_Disc)
	const std::vector<uint8_t> pixels = sen::graph::DiscPixels((const uint8_t*)picture->Bits(), picture->Bounds().IntegerWidth() + 1,
		picture->Bounds().IntegerHeight() + 1, picture->BytesPerRow(), picture->ColorSpace() == B_RGBA32, sen::graph::kPictureSize, false);
	delete picture;
	if (pixels.empty())
		return NULL;
	BBitmap* square = new BBitmap(BRect(0, 0, sen::graph::kPictureSize - 1, sen::graph::kPictureSize - 1), B_RGBA32);
	if (!square->IsValid() || square->BitsLength() < static_cast<int32>(pixels.size())) {
		delete square;
		return NULL;
	}
	memcpy(square->Bits(), pixels.data(), pixels.size());
	return square;
}


void
GraphWindow::DispatchMessage(BMessage* message, BHandler* handler)
{
	// the wheel goes to the view that has the focus (a checkbox at first), not to the one under the mouse: it zooms the graph when the mouse is over it
	if (message->what == B_MOUSE_WHEEL_CHANGED && fView != NULL) {
		BPoint where;
		uint32 buttons;
		fView->GetMouse(&where, &buttons, false);
		if (fView->Bounds().Contains(where) && fView->Wheel(message))
			return;
	}
	BWindow::DispatchMessage(message, handler);
}


void
GraphWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kRefresh:
			_Start(true);
			break;
		case kTimeFrame:
			_Start(false);
			break;
		case kContextChanged:
			if (_FollowContext())
				_Start(false);
			break;
		case kShowMeta:
		case kShowUnconnected:
		case kShowPrivate:
		{
			BMenuItem* item = message->what == kShowMeta ? fMeta : message->what == kShowUnconnected ? fUnconnected : fShowPrivate;
			item->SetMarked(!item->IsMarked());
			_UpdateShowLabel();
			_Start(false);
			break;
		}
		case kShowSelection:
			fScopeItem->SetMarked(!fScopeItem->IsMarked());
			fNeighborsItem->SetEnabled(fScopeItem->IsMarked());
			_UpdateShowLabel();
			_Start(false);
			break;
		case kShowNeighbors:
			fNeighborsItem->SetMarked(!fNeighborsItem->IsMarked());
			_UpdateShowLabel();
			_Start(false);
			break;
		case kLayout:
		{
			const bool circular = strcmp(message->GetString("layout", "neural"), "circular") == 0;
			(circular ? fCircular : fNeural)->SetMarked(true);
			if (fConfig != NULL) {
				BMessage change;
				change.AddString(sen::key::kGraphLayout, circular ? "circular" : "neural");
				fConfig->UpdateSettings(&change);
			}
			fKeepView = true;
			_Start(false);
			break;
		}
		case kSyncToggled:
		{
			const bool on = _Syncing();
			_Sync(on);
			if (on)
				BMessenger(kTrackerSignature).SendMessage(sen::cmd::kReportSelection);
			else
				fShowing.clear();
			if (fConfig != NULL) {
				BMessage change;
				change.AddBool(sen::key::kGraphSync, on);
				fConfig->UpdateSettings(&change);
			}
			break;
		}
		case kSyncStart:
			_Sync(true);
			BMessenger(kTrackerSignature).SendMessage(sen::cmd::kReportSelection);
			break;
		case B_OBSERVER_NOTICE_CHANGE:
			if (message->GetInt32(B_OBSERVE_WHAT_CHANGE, 0) == static_cast<int32>(sen::cmd::kSelectionNotice)) {
				fNotice = *message;
				_Align();
			}
			break;
		case kNodeClicked:
			delete fShowRunner;
			fShowRunner = NULL;
			if (_Syncing()) {
				bigtime_t twice = 0;
				get_click_speed(&twice);
				BMessage show(kShowNode);
				show.AddString("id", message->GetString("id", ""));
				fShowRunner = new BMessageRunner(BMessenger(this), &show, twice, 1);
			}
			break;
		case kShowNode:
			_ShowInAkita(message->GetString("id", ""));
			break;
		case kDark:
		{
			const bool dark = fDark->Value() == B_CONTROL_ON;
			fView->SetDark(dark);
			if (fConfig != NULL) {
				BMessage change;
				change.AddBool(sen::key::kDarkMode, dark);
				fConfig->UpdateSettings(&change);	// (remembered: the next window is as this one)
			}
			break;
		}
		case kSelectionChanged:
			fSaveSelection->SetEnabled(fView->HasSelection());
			break;
#ifdef SEN_TESTING
		case kTestMouse:
		{
			BPoint screen;
			if (message->FindPoint("screen_where", &screen) == B_OK)
				fView->TestMouse(fView->ConvertFromScreen(screen), message->GetBool("down", false));
			break;
		}
#endif
		case kPreviewToggled:
			_UpdatePreview();
			break;
		case kWorkDone:
			_Done(message);
			break;
		case B_NODE_MONITOR:
		case B_QUERY_UPDATE:
			_Changed(message);
			break;
		case kLiveRefresh:
			delete fLiveRunner;
			fLiveRunner = NULL;
			if (fWorking)
				fLiveAgain = true;
			else
				_Start(true, true);
			break;
		case kOpenNode:
			delete fShowRunner;	// (a double click opens, it is not shown first)
			fShowRunner = NULL;
			_Open(message);
			break;
		case kOpenRelations:
			_OpenRelations(message);
			break;
		case kSelectNode:
			fView->SelectId(message->GetString("id", ""));
			break;
		case kGraphFocus:
		{
			entry_ref ref;
			fFocusRefs.clear();
			for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; i++)
				fFocusRefs.push_back(ref);
			if (!fFocusRefs.empty()) {
				fHasFocus = true;
				_ApplyFocus();	// (at once if the graph is there, else when it is)
			}
			break;
		}
		case kSave:
		case kSaveSelection:
		case B_SAVE_REQUESTED:
			_Save(message);
			break;
		case kActivate:
			Activate();
			break;
		default:
			BWindow::MessageReceived(message);
	}
}


bool
GraphWindow::_Syncing() const
{
	return fSync->Value() == B_CONTROL_ON;
}


/** Observe what is open and selected in Akita, or stop. */
void
GraphWindow::_Sync(bool on)
{
	BMessenger akita(kTrackerSignature);
	if (on)
		StartWatching(akita, sen::cmd::kSelectionNotice);
	else
		StopWatching(akita, sen::cmd::kSelectionNotice);
}


void
GraphWindow::WindowActivated(bool active)
{
	BWindow::WindowActivated(active);
	// (again, for an Akita that was restarted meanwhile: an observer is not added twice)
	if (active && _Syncing())
		_Sync(true);
	// (the level of the current context may have been set while the window was in the back)
	if (active && _FollowContext())
		_Start(false);
}


/**
 * "Private objects" is marked by itself while the current context is private, and not while it is not: set anew when that changes, and left to the user in between.
 * @return true if the mark changed
 */
bool
GraphWindow::_FollowContext()
{
	BMessage settings;
	if (fConfig == NULL || fConfig->GetConfig(&settings) != B_OK)
		return false;
	const bool isPrivate = sen::contexts::IsPrivateContext(settings.GetString(sen::key::kCurrentContext, sen::config::kContextDefault));
	if (isPrivate == fContextPrivate)
		return false;
	fContextPrivate = isPrivate;
	if (fShowPrivate->IsMarked() == isPrivate)
		return false;
	fShowPrivate->SetMarked(isPrivate);
	_UpdateShowLabel();
	return true;
}


/** the SEN:ID of a file (of the target of a link), empty if it has none */
static std::string
IdOf(const entry_ref& ref)
{
	BEntry entry(&ref, true);
	BNode node(&entry);
	char text[B_ATTR_NAME_LENGTH];
	ssize_t length = node.InitCheck() == B_OK ? node.ReadAttr(sen::attr::kId, B_STRING_TYPE, 0, text, sizeof(text) - 1) : -1;
	if (length <= 0)
		return std::string();
	text[length] = '\0';
	return std::string(text);
}


/** A notice of Akita: the graph shows what is selected there, or else what is in the folder. */
void
GraphWindow::_Align()
{
	if (!_Syncing() || fWorking || fNotice.IsEmpty())
		return;	// (while the objects are read: when they are there)

	const BMessage notice(fNotice);
	const bool selection = notice.HasRef("refs");
	std::vector<std::string> ids;
	std::set<std::string> seen;
	entry_ref ref, only;
	int32 files = 0;
	for (; notice.FindRef(selection ? "refs" : "shown", files, &ref) == B_OK; files++) {
		only = ref;
		const std::string id = IdOf(ref);
		if (!id.empty() && fView->Graph().IndexOf(id) >= 0 && seen.insert(id).second)
			ids.push_back(id);
	}

	// what is selected in Akita is what the graph is limited to (the SEN key and a double click): there is nothing to mark
	if (selection && fScopeItem->IsMarked() && files == static_cast<int32>(fScopeRefs.size())) {
		bool same = true;
		for (int32 i = 0; same && notice.FindRef("refs", i, &ref) == B_OK; i++)
			same = std::find(fScopeRefs.begin(), fScopeRefs.end(), ref) != fScopeRefs.end();
		if (same) {
			fNotice.MakeEmpty();
			return;
		}
	}

	// While Akita shows a file that was clicked here, what it says on the way (the folder, another selection) is not followed; then the window takes the keys back
	if (!fShowing.empty() && system_time() - fShowingSince < 6000000) {
		if (selection && files == 1 && IdOf(only) == fShowing) {
			fShowing.clear();
			Activate();
		}
		fNotice.MakeEmpty();
		return;
	}
	fShowing.clear();
	fNotice.MakeEmpty();

	entry_ref folder;
	const bool hasFolder = notice.FindRef("folder", &folder) == B_OK;
	BString status;
	if (selection && files == 1 && ids.size() == 1) {
		if (fView->SelectedId() != ids[0])
			fView->Focus(ids[0].c_str());
		status << only.name;
	} else {
		fView->Mark(ids);
		if (selection && files == 1)
			status << only.name << " isn't in the graph.";
		else if (selection)
			status << static_cast<int32>(ids.size()) << " of " << files << " selected files are in the graph.";
		else if (hasFolder)
			status << folder.name << ": " << static_cast<int32>(ids.size()) << " of " << files << " files are in the graph.";
	}
	// (a folder that Akita shows and that has nothing of a limited graph says nothing: the line that says what the graph is limited to stays)
	if (selection || !ids.empty() || !fScopeItem->IsMarked())
		fStatus->SetText(status.String());
}


void
GraphWindow::_ShowInAkita(const char* id)
{
	auto found = fRefs.find(id);
	if (found == fRefs.end())
		return;
	BMessage show(sen::cmd::kShowFile);
	show.AddRef("refs", &found->second);
	if (BMessenger(kTrackerSignature).SendMessage(&show) == B_OK) {
		fShowing = id;
		fShowingSince = system_time();
	}
}


/** what the worker does: read the objects (if asked), filter and lay out the graph; the result goes to the window as a pointer. Takes over the request. */
static BMessage*
RunWork(WorkRequest* request)
{
	WorkResult* result = new WorkResult;
	result->error = B_OK;
	result->truncated = request->truncated;
	result->objects = request->objects;

	if (request->collect) {
		sen::graph::Collected collected;
		result->error = sen::graph::Collect(&collected, kMaxObjects);
		result->all = collected.graph;
		result->refs = collected.refs;
		result->modified = collected.modified;
		result->truncated = collected.truncated;
		result->objects = collected.objects;
	} else {
		result->all = request->all;
		result->refs = request->refs;
		result->modified = request->modified;
	}

	// (what is marked private, with its relations, is left out unless "Private objects" is marked; restricted things stay: their level only matters for exports)
	result->shown = result->all.Filtered(request->withMeta, request->withUnconnected, request->withOntologies, request->showPrivate);
	// (a review: what was changed in the time frame, with what it is related to)
	if (request->since > 0)
		result->shown = sen::graph::InTimeFrame(result->shown, result->modified, request->since);
	// (a selection: its objects, what they are related to, and the relations among all of these)
	if (request->scoped)
		result->shown = result->shown.InducedNeighborhood(request->seeds, request->neighbors);
	result->shown.Layout(request->layout);

	BMessage* done = new BMessage(kWorkDone);
	done->AddPointer("result", result);
	delete request;
	return done;
}


void
GraphWindow::_Start(bool collect, bool live)
{
	if (fWorking) {
		fAgain = fAgain || !live;	// (the choices changed: when the work is done)
		return;
	}
	fWorking = true;
	fLiveRun = live;
	fCollecting = collect;
	fRefresh->SetEnabled(false);
	if (!live)
		fStatus->SetText(collect ? "Loading objects" B_UTF8_ELLIPSIS : "Laying out" B_UTF8_ELLIPSIS);

	WorkRequest* request = new WorkRequest;
	request->collect = collect;
	request->withMeta = fMeta->IsMarked();
	request->withUnconnected = fUnconnected->IsMarked();
	request->showPrivate = fShowPrivate->IsMarked();
	request->since = fFrame->Since();
	request->layout = fCircular->IsMarked() ? sen::graph::LayoutKind::kCircular : sen::graph::LayoutKind::kNeural;
	request->scoped = fScopeItem->IsMarked();
	request->neighbors = fNeighborsItem->IsMarked();
	if (request->scoped) {
		// (looked for again each time: a file of a folder may have become an object meanwhile)
		fSeeds = _SeedsOf(fScopeRefs, &fScopeFiles);
		request->seeds = fSeeds;
	}
	request->withOntologies = false;	// (what defines the types is the meta level of SEN: not part of the graph of the objects)
	request->truncated = fTruncated;
	request->objects = fObjects;
	if (!collect) {
		request->all = fAll;
		request->refs = fRefs;
		request->modified = fModified;
	}

	// (the result of a window that is gone is freed here)
	status_t result = fWorker->Post([request]() { return RunWork(request); }, BMessenger(this), [](BMessage* message) {
		WorkResult* done = NULL;
		if (message->FindPointer("result", (void**)&done) == B_OK)
			delete done;
	});
	if (result != B_OK) {
		delete request;
		fWorking = false;
		fRefresh->SetEnabled(true);
		fStatus->SetText("Couldn't start loading");
	}
}


void
GraphWindow::_Done(BMessage* message)
{
	WorkResult* result = NULL;
	if (message->FindPointer("result", (void**)&result) != B_OK || result == NULL)
		return;
	fWorking = false;
	fRefresh->SetEnabled(true);

	if (result->error != B_OK && result->all.Nodes().empty()) {
		fView->SetGraph(sen::graph::Graph());
		fView->SetMessage("Couldn't load objects");
		BString status("Couldn't load objects: ");
		status << strerror(result->error);
		fStatus->SetText(status.String());
		delete result;
		return;
	}

	fAll = result->all;
	fRefs = result->refs;
	fModified = result->modified;
	fTruncated = result->truncated;
	fObjects = result->objects;
	const bool live = fLiveRun;
	if (fCollecting)
		_Watch();

	// the choices changed while this was worked on: what was read is kept, and it is laid out with the choices of now
	if (fAgain) {
		fAgain = false;
		delete result;
		_Start(false);
		return;
	}

	const bool scoped = fScopeItem->IsMarked();
	if (result->shown.Nodes().empty()) {
		fView->SetMessage(result->all.Nodes().empty() ? "No objects yet"
			: scoped ? "None of these objects have relations yet (try Show › Objects without relations)."
			: "No objects have relations yet (check the Show options above).");
	}
	if (live || fKeepView)
		fView->ReplaceGraph(result->shown);
	else
		fView->SetGraph(result->shown);
	if (fKeepView)
		fView->Refit();
	fKeepView = false;

	BString status;
	status << static_cast<int32>(result->shown.Nodes().size()) << " of " << static_cast<int32>(fAll.Nodes().size()) << " objects, "
		<< static_cast<int32>(result->shown.Edges().size()) << " relations";
	if (fTruncated)
		status << " (showing first " << static_cast<int32>(kMaxObjects) << " of " << fObjects << " objects)";
	if (scoped) {
		int32 found = 0;
		for (const std::string& id : fSeeds)
			found += fAll.IndexOf(id) >= 0 ? 1 : 0;
		status = _ScopeName();
		status << ": " << static_cast<int32>(result->shown.Nodes().size()) << " objects, " << static_cast<int32>(result->shown.Edges().size())
			<< " relations";
		if (found < fScopeFiles)
			status << " (" << found << " of " << fScopeFiles << " files are in the graph)";
		status << ".  Uncheck Show › Selection only to see the full graph.";
	} else {
		status << ".  Click: select · Double-click: open (line: relations) · Scroll: zoom · F: fit.";
		if (fCircular->IsMarked() && result->shown.Nodes().size() > 300)
			status << "  Tip: hold the SEN key and double-click a folder in Akita for a smaller view.";
	}
	fStatus->SetText(status.String());
	delete result;
	_ApplyFocus();
	_Align();
	if (fLiveAgain) {
		// (something changed while the objects were read)
		fLiveAgain = false;
		_ScheduleLive(kLiveQuietTime / 2);
	}
}


std::vector<std::string>
GraphWindow::_SeedsOf(const std::vector<entry_ref>& refs, int32* files) const
{
	std::vector<std::string> seeds;
	std::set<std::string> seen;
	int32 count = 0;
	auto add = [&](const std::string& id) {
		if (!id.empty() && seen.insert(id).second)
			seeds.push_back(id);
	};
	for (const entry_ref& ref : refs) {
		BEntry entry(&ref, true);
		if (!entry.IsDirectory()) {
			count++;
			add(IdOf(ref));
			continue;
		}
		// a folder: its files (not what is in folders below); one with no object in it stands for itself if it is one (a context)
		BDirectory folder(&entry);
		entry_ref child;
		int32 inFolder = 0;
		bool any = false;
		for (size_t n = 0; n < kMaxObjects && folder.GetNextRef(&child) == B_OK; n++) {
			const std::string id = IdOf(child);
			if (id.empty() && BEntry(&child, true).IsDirectory())
				continue;
			inFolder++;
			any = any || !id.empty();
			add(id);
		}
		const std::string own = any ? std::string() : IdOf(ref);
		if (!own.empty()) {
			add(own);
			inFolder = 1;
		}
		count += inFolder;
	}
	if (files != NULL)
		*files = count;
	return seeds;
}


BString
GraphWindow::_ScopeName() const
{
	BString name;
	if (fScopeRefs.size() == 1)
		name = fScopeRefs[0].name;
	else
		name << static_cast<int32>(fScopeRefs.size()) << " files";
	return name;
}


void
GraphWindow::_SetScope(const std::vector<entry_ref>& refs)
{
	fScopeRefs = refs;
	fScopeItem->SetEnabled(!refs.empty());
	fScopeItem->SetMarked(!refs.empty());
	fNeighborsItem->SetEnabled(!refs.empty());
	_UpdateShowLabel();
	_Start(false);
}


/** The field of the menu "Show" says what is shown, as the one of "Layout" does: the objects, and what is shown besides them. */
void
GraphWindow::_UpdateShowLabel()
{
	BString label;
	if (fScopeItem->IsMarked())
		label = fNeighborsItem->IsMarked() ? "Selection and neighbors" : "Selection";
	else
		label = fUnconnected->IsMarked() ? "All objects" : "Related objects";
	if (fScopeItem->IsMarked() && fUnconnected->IsMarked())
		label << " + unrelated";
	if (fMeta->IsMarked())
		label << " + classifications";
	if (fShowPrivate->IsMarked())
		label << " + private";
	fShowField->MenuItem()->SetLabel(label.String());
}


void
GraphWindow::_ApplyFocus()
{
	if (!fHasFocus || fFocusRefs.empty())
		return;

	// A folder, or several files of which two or more are objects: only what they are related to is shown. Else one file is centred on.
	bool folder = false;
	for (const entry_ref& ref : fFocusRefs)
		folder = folder || BEntry(&ref, true).IsDirectory();
	entry_ref file = fFocusRefs[0];
	if (folder || fFocusRefs.size() > 1) {
		int32 files = 0;
		const std::vector<std::string> seeds = _SeedsOf(fFocusRefs, &files);
		if (folder || seeds.size() >= 2) {
			fHasFocus = false;
			if (seeds.empty()) {
				BString status("None of the files in ");
				status << fFocusRefs[0].name << " are in the graph.";
				fStatus->SetText(status.String());
				return;
			}
			_SetScope(fFocusRefs);
			return;
		}
		for (const entry_ref& ref : fFocusRefs) {
			if (!IdOf(ref).empty()) {
				file = ref;
				break;
			}
		}
	}
	// (one file: in the whole graph)
	if (fScopeItem->IsMarked()) {
		_SetScope(std::vector<entry_ref>());
		return;	// (centred on when the graph is there)
	}
	if (fWorking)
		return;

	// The file is known by its id. It may be given as a link (the folders of the relations in Akita, "Open related", hold links to the files) or as another entry of the same
	// file than the one that was read: the id is read from the file itself, and the entry only decides when the file has none.
	std::string id = IdOf(file);
	if (id.empty()) {
		for (const auto& object : fRefs) {
			if (object.second == file) {
				id = object.first;
				break;
			}
		}
	}
	if (id.empty()) {
		// not an object of SEN (it has no SEN:ID), or not read; the file is looked for again when the graph changes (a file gets its id and relations when it is enriched)
		BString status(file.name);
		status << " has no relations.";
		fStatus->SetText(status.String());
		return;
	}
	if (fView->Graph().IndexOf(id) < 0) {
		// it is in the graph but not shown (no relations, only the classifications and contexts, or it is an ontology): show everything, then centre on it
		if (fAll.IndexOf(id) >= 0 && (!fMeta->IsMarked() || !fUnconnected->IsMarked())) {
			fMeta->SetMarked(true);
			fUnconnected->SetMarked(true);
			_Start(false);
			return;
		}
		if (fAll.IndexOf(id) >= 0) {
			// (what is left out then is an ontology)
			fHasFocus = false;
			BString status(file.name);
			status << " is an ontology and isn't shown in the graph.";
			fStatus->SetText(status.String());
			return;
		}
		if (fAll.IndexOf(id) < 0 && !fTruncated) {
			// (everything is shown and the file is not in it: nothing is related to it)
			BString status(file.name);
			status << " has no relations.";
			fStatus->SetText(status.String());
		}
		return;
	}
	fHasFocus = false;
	fView->Focus(id.c_str());
	const int32 node = fView->Graph().IndexOf(id);
	if (node >= 0 && fView->Graph().Nodes()[node].degree == 0) {
		BString status(file.name);
		status << " has no relations.";
		fStatus->SetText(status.String());
	}
}


void
GraphWindow::_Open(const BMessage* message)
{
	auto found = fRefs.find(message->GetString("id", ""));
	if (found == fRefs.end())
		return;
	// as a double click in Tracker does (what Akita shows for an ontology or an entity is what it does then)
	BMessage open(B_REFS_RECEIVED);
	open.AddRef("refs", &found->second);
	BMessenger(kTrackerSignature).SendMessage(&open);
}


void
GraphWindow::_OpenRelations(const BMessage* message)
{
	auto found = fRefs.find(message->GetString("id", ""));
	if (found == fRefs.end())
		return;
	// Akita shows the folder of the relations of that type of the file (as the menu Open related... does), or all of them if the type is not known
	const char* type = message->GetString("type", "");
	BMessage open(type[0] != '\0' ? sen::cmd::kOpenRelationsOfType : sen::cmd::kOpenAllRelationsView);
	open.AddRef(sen::key::kSourceRef, &found->second);
	if (type[0] != '\0')
		open.AddString(sen::key::kRelationType, type);
	BMessenger(kTrackerSignature).SendMessage(&open);
}


void
GraphWindow::_Save(const BMessage* message)
{
	if (message->what == kSave || message->what == kSaveSelection) {
		fSelectionOnly = message->what == kSaveSelection;
		if (fSavePanel == NULL) {
			BMessenger target(this);
			fSavePanel = new BFilePanel(B_SAVE_PANEL, &target, NULL, B_FILE_NODE, false);
		}
		BString name("sen-graph");
		if (fSelectionOnly)
			name << "-" << fView->SelectionName();
		name << ".svg";
		fSavePanel->SetSaveText(name.String());
		fSavePanel->Show();
		return;
	}

	entry_ref directory;
	const char* name;
	if (message->FindRef("directory", &directory) != B_OK || message->FindString("name", &name) != B_OK)
		return;

	// the picture of the view as it is seen, or of the selection (a node with its direct connections)
	const std::string svg = fView->Svg(fSelectionOnly);
	if (svg.empty()) {
		BAlert* alert = new BAlert("SEN Graph", "There's nothing to save.", "OK", NULL, NULL, B_WIDTH_AS_USUAL, B_STOP_ALERT);
		alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
		alert->Go(NULL);
		return;
	}
	BDirectory folder(&directory);
	BFile file(&folder, name, B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	status_t result = file.InitCheck();
	if (result == B_OK) {
		ssize_t written = file.Write(svg.data(), svg.size());
		result = written == static_cast<ssize_t>(svg.size()) ? B_OK : (written < 0 ? written : B_ERROR);
	}
	if (result == B_OK) {
		BNodeInfo(&file).SetType("image/svg+xml");
		BString status("Saved as ");
		status << name;
		fStatus->SetText(status.String());
	} else {
		BString text("Couldn't save the graph: ");
		text << strerror(result);
		BAlert* alert = new BAlert("SEN Graph", text.String(), "OK", NULL, NULL, B_WIDTH_AS_USUAL, B_STOP_ALERT);
		alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
		alert->Go(NULL);
	}
}

}	// namespace ui
}	// namespace sen
