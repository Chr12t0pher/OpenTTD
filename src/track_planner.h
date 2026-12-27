/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file track_planner.h Automatic planning and building of parallel railway tracks between two tiles. */

#ifndef TRACK_PLANNER_H
#define TRACK_PLANNER_H

#include <queue>
#include <unordered_map>
#include <unordered_set>

#include "bridge_type.h"
#include "command_type.h"
#include "direction_type.h"
#include "economy_type.h"
#include "rail_type.h"
#include "slope_type.h"
#include "tile_type.h"
#include "track_type.h"

/** Hash function for using tiles as key of unordered containers. */
struct TileIndexHash {
	/**
	 * Calculate the hash.
	 * @param tile The tile.
	 * @return The hash.
	 */
	std::size_t operator()(const TileIndex &tile) const noexcept { return std::hash<uint32_t>{}(tile.base()); }
};

template <typename T>
using TileHashMap = std::unordered_map<TileIndex, T, TileIndexHash>; ///< Map with tiles as key.
using TileHashSet = std::unordered_set<TileIndex, TileIndexHash>; ///< Set of tiles.

static constexpr uint8_t TRACK_PLANNER_MAX_TRACKS = 4; ///< Maximum number of parallel tracks that can be planned at once.
static constexpr uint8_t TRACK_PLANNER_MAX_WEIGHT = 10; ///< Maximum value for each of the planner's preferences.

/** What the user wants from a planned route. */
struct TrackPlanOptions {
	RailType railtype = INVALID_RAILTYPE; ///< Rail type to build.
	uint8_t tracks = 2; ///< Number of parallel tracks.

	uint8_t cost = 5; ///< Importance of a low construction cost.
	uint8_t terraform = 5; ///< Importance of leaving the landscape alone.
	uint8_t speed = 5; ///< Importance of wide curves and fast bridges.
	uint8_t flatness = 5; ///< Importance of avoiding slopes.
	uint8_t straightness = 5; ///< Importance of avoiding curves.

	bool allow_terraform = true; ///< Whether the landscape may be changed.
	bool allow_bridges = true; ///< Whether bridges may be built.
	bool allow_tunnels = true; ///< Whether tunnels may be built.
	bool allow_crossings = true; ///< Whether level crossings may be built.
};

/** A single piece of plain track. */
struct PlannedPiece {
	TileIndex tile; ///< Tile of the piece.
	Trackdir trackdir; ///< Track, and the direction in which it was planned.
	uint8_t z_in; ///< Height at which the track enters the tile.
	uint8_t z_out; ///< Height at which the track leaves the tile.
};

/** A bridge or a tunnel. */
struct PlannedSpan {
	TileIndex start; ///< First ramp or portal.
	TileIndex end; ///< Last ramp or portal.
	bool is_bridge; ///< Bridge, or tunnel?
	uint8_t z; ///< Lowest height of the ramps or portals.
	BridgeType bridge_type; ///< Type of the bridge.
};

/** A straight stretch of plain track, that can be built with a single command. */
struct PlannedRun {
	TileIndex start; ///< First tile.
	TileIndex end; ///< Last tile.
	Track track; ///< Track on the first tile.
};

/** The result of planning. */
struct TrackPlan {
	std::vector<PlannedPiece> pieces; ///< All plain track.
	std::vector<PlannedSpan> spans; ///< All bridges and tunnels.
	std::vector<PlannedRun> runs; ///< The plain track, grouped into runs.
	std::vector<std::pair<TileIndex, uint8_t>> heights; ///< New height for each tile corner to change.

	Money cost = 0; ///< Estimated construction cost.
	uint length = 0; ///< Length of the first track, in tiles.
	uint curves = 0; ///< Number of 45 degree curves in the first track.
	uint slopes = 0; ///< Number of height levels climbed and descended by the first track.
	uint terraforming = 0; ///< Number of height levels all corners are changed by.
	uint bridges = 0; ///< Number of bridges.
	uint tunnels = 0; ///< Number of tunnels.
};

/** Search for the best route. The work can be spread over several calls, so the user interface remains responsive. */
class TrackPlanner {
public:
	/** Progress of the planner. */
	enum class Status : uint8_t {
		Idle, ///< Nothing has been asked.
		Searching, ///< More calls to #Step are needed.
		Found, ///< The plan is ready.
		NoRoute, ///< There is no route.
		TooComplex, ///< Gave up after searching for too long.
	};

	void Start(TileIndex from, TileIndex to, const TrackPlanOptions &options);
	Status Step(uint expansions);
	bool Revalidate();
	void Reset();

	Status GetStatus() const { return this->status; }
	const TrackPlan &GetPlan() const { return this->plan; }
	const TrackPlanOptions &GetOptions() const { return this->options; }

private:
	/** How the planner may use a tile. */
	enum class TileUse : uint8_t {
		Blocked, ///< Not at all.
		Free, ///< Anything can be built, after clearing.
		Crossing, ///< Only a level crossing can be built.
		OwnRail, ///< There is track already, it can only be used at the ends of the route.
	};

	/** Cached information about a tile. */
	struct TileData {
		TileUse use = TileUse::Blocked; ///< What can be done with the tile.
		TrackBits tracks{}; ///< For OwnRail the existing track, for Crossing the possible tracks.
		Slope slope = SLOPE_FLAT; ///< Slope, without foundations.
		uint8_t z = 0; ///< Height of the lowest corner.
		uint8_t max_track_z = UINT8_MAX; ///< Highest possible track, because of a bridge above.
		bool terraformable = false; ///< Whether corners of this tile may be changed.
		bool needs_terraform = false; ///< Track can only be built after changing the slope, for example for coasts.
		Money clear_cost = 0; ///< Cost of clearing the tile.
	};

	/** Way to get from one search node to the next. */
	enum class Move : uint8_t {
		Start, ///< Virtual tile before the first piece.
		Piece, ///< Normal piece of track.
		Bridge, ///< Bridge.
		Tunnel, ///< Tunnel.
	};

	/** Node of the search graph; the state after building a piece of the first track. */
	struct Node {
		TileIndex tile; ///< Tile of the last piece.
		Trackdir trackdir; ///< Trackdir of the last piece.
		uint8_t z; ///< Height at the exit of the last piece.
		uint8_t run; ///< Pieces since the last curve, up to #MAX_RUN.
		bool turned_right; ///< Direction of the last curve.
		Move move; ///< How this node was reached.
		uint8_t length; ///< For bridges and tunnels, the number of tiles between the ends.
		uint8_t span_z; ///< For bridges and tunnels, the lowest height of the ends.
		bool closed; ///< Whether the best route to this node is known.
		uint32_t parent; ///< Previous node.
		int64_t cost; ///< Cost to get here.
	};

	/** Place where the route may end. */
	struct Goal {
		TileIndex tile; ///< Tile of the last piece.
		Trackdir trackdir; ///< Trackdir of the last piece.
		int z; ///< Required height, or -1.
	};

	/** Tile corner with a height, used while collecting the cost of a move. */
	struct CornerHeight {
		TileIndex corner; ///< Tile that has this corner as northern corner.
		uint8_t z; ///< Wanted height.
	};

	/** Costs of a move for all tracks together. */
	struct MoveCost {
		Money money = 0; ///< Money spent.
		uint crossings = 0; ///< Number of level crossings.
		std::array<CornerHeight, TRACK_PLANNER_MAX_TRACKS * 8> corners; ///< Corners to change.
		uint num_corners = 0; ///< Number of used elements of #corners.
	};

	/** Element of the queue of open nodes. */
	struct OpenNode {
		int64_t estimate; ///< Estimated cost of the complete route.
		int64_t cost; ///< Cost so far.
		uint32_t node; ///< The node.

		/**
		 * Order for a max-heap: lowest estimate first, and for equal estimates the furthest node.
		 * @param other Element to compare to.
		 * @return Whether this element has to be processed later.
		 */
		bool operator<(const OpenNode &other) const
		{
			return this->estimate != other.estimate ? this->estimate > other.estimate : this->cost < other.cost;
		}
	};

	/** Track heights on a tile without terraforming, relative to the lowest corner. */
	struct NaturalTrack {
		bool valid = false; ///< Whether the track can be built on the slope.
		bool foundation = false; ///< Whether that needs a foundation.
		int8_t z_edge[4] = {}; ///< Height at each edge of the tile, by DiagDirection.
	};

	static constexpr uint8_t MAX_RUN = 2 * TRACK_PLANNER_MAX_TRACKS - 1; ///< Longest distance between curves that is tracked; the outermost track needs this much for a 90 degree curve.

	Status status = Status::Idle; ///< Current status.
	TrackPlanOptions options; ///< Options of the current search.
	TileIndex from = INVALID_TILE; ///< Requested start.
	TileIndex to = INVALID_TILE; ///< Requested end.
	TrackPlan plan; ///< Resulting plan.

	std::vector<Node> nodes; ///< All nodes.
	std::unordered_map<uint64_t, uint32_t> node_index; ///< Lookup of nodes by state.
	std::unordered_map<uint64_t, uint8_t> best_run; ///< For all visited states without the run, the longest run.
	std::priority_queue<OpenNode> open; ///< Nodes to visit.
	std::vector<Goal> goals; ///< Possible ends of the route.
	TileHashMap<TileData> tile_data; ///< Cached tile information.
	TileHashSet reusable; ///< Tiles where existing track may be part of the route.
	TileHashMap<uint8_t> trouble; ///< Tiles that proved to be a problem: 1 = do not terraform, 2 = do not use.
	std::vector<uint32_t> path; ///< Nodes of the best route.
	size_t effort = 0; ///< How many times the search was restarted, because it became too complex.
	uint attempts = 0; ///< Number of finished searches for this plan.

	NaturalTrack natural[2][32][6]; ///< Track heights for [parallel tracks on the tile][slope][track].
	std::vector<std::pair<BridgeType, int64_t>> bridges; ///< Best bridge type and its cost, by number of middle tiles.
	/** Element of the queue for calculating the lower bounds. */
	struct OpenBound {
		int64_t cost; ///< Lower bound.
		TileIndex tile; ///< The tile.

		/**
		 * Order for a max-heap.
		 * @param other Element to compare to.
		 * @return Whether this element has to be processed later.
		 */
		bool operator<(const OpenBound &other) const { return this->cost > other.cost; }
	};
	std::vector<int64_t> bounds; ///< For each tile, a lower bound of the costs to get from there to the end of the route.
	std::priority_queue<OpenBound> bounds_queue; ///< Tiles to visit for calculating the lower bounds.
	int64_t bounds_frontier = 0; ///< Lower bound for all tiles that were not visited.
	int64_t bounds_limit = 0; ///< Calculate the lower bounds up to this cost.
	int64_t bridge_tile_cost = 0; ///< Lower bound of the cost of passing a tile with a bridge.
	int64_t tunnel_tile_cost = 0; ///< Lower bound of the cost of passing a tile with a tunnel.
	bool bounds_ready = false; ///< Whether the lower bounds have been calculated.

	Money rail_price = 0; ///< Cost of a piece of rail.
	int64_t axial_cost = 0; ///< Minimum cost of crossing a tile.
	int64_t diagonal_cost = 0; ///< Minimum cost of half a diagonal tile.
	int estimate_factor = 16; ///< Weight of the estimated remaining cost, in 1/16.

	void InitTables();
	void StartSearch();
	const TileData &GetTileData(TileIndex tile);
	bool HasConnection(TileIndex tile, DiagDirection dir, int &z) const;
	bool AddEnds(TileIndex tile, bool start);

	int64_t ScaleMoney(Money money) const;
	Money BridgeCost(BridgeType type, uint middle) const;
	Money TunnelCost(uint middle) const;

	void StartBounds();
	void StepBounds();
	int64_t GetExtraCost(TileIndex tile);
	int64_t Estimate(TileIndex tile) const;

	bool AddCorner(MoveCost &mc, TileIndex corner, uint8_t z);
	bool AddPiece(MoveCost &mc, TileIndex tile, Trackdir trackdir, int z_in, int z_out);
	bool AddRamp(MoveCost &mc, TileIndex tile, DiagDirection dir, int z_in, int z_out);
	bool IsClearAhead(TileIndex tile, DiagDirection dir, int z);
	bool CheckBridgeMiddle(TileIndex tile, Axis axis, int z, int z_min, int z_max, Money &money) const;
	int64_t FinishMove(const MoveCost &mc) const;

	void AddNode(const Node &node);
	void Expand(uint32_t index);
	void ExpandBridges(uint32_t index, DiagDirection dir);
	void ExpandTunnels(uint32_t index, DiagDirection dir);

	bool Finalise();
	bool Escalate(TileIndex tile);
};

/** Execute a plan, a command at a time. */
class TrackPlanBuilder {
public:
	void Start(const TrackPlan &plan, RailType railtype);
	void Stop();
	bool Tick();
	bool IsActive() const { return this->active; }
	uint GetProgress() const;
	void OnCommandResult(const CommandCost &result);

private:
	TrackPlan plan; ///< Plan being built.
	RailType railtype = INVALID_RAILTYPE; ///< Rail type to build.
	bool active = false; ///< Whether there is work left.
	bool waiting = false; ///< Whether a command has been sent, without having received the result.
	bool failed = false; ///< Whether the last command failed.
	size_t position = 0; ///< Next element, counted over heights, spans and runs.

	template <Commands Tcmd, typename... Targs> bool Execute(TileIndex tile, Targs... args);
};

extern TrackPlanBuilder _track_plan_builder;

void SetPlannedTrackHighlight(const TrackPlan *plan, TileIndex start);

/** How a tile is used by the plan that is shown to the user. */
struct PlannedTileHighlight {
	TrackBits tracks{}; ///< Planned plain track.
	bool span = false; ///< Part of a bridge or tunnel.
	bool terraform = false; ///< The slope will change.
	bool endpoint = false; ///< Chosen start of the route.
};

const PlannedTileHighlight *GetPlannedTileHighlight(TileIndex tile);

CommandCallbackData CcTrackPlanner;

#endif /* TRACK_PLANNER_H */
