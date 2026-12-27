/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file track_planner.cpp Automatic planning and building of parallel railway tracks between two tiles.
 *
 * The planner is an A* search for the leftmost of the parallel tracks. The other tracks lie at a distance
 * of 1 .. n - 1 tiles to its right, so every step of the search checks and pays for all tracks at once.
 * All tracks have the same height at the same position.
 *
 * On a stretch along the X or Y axis, the offset between the tracks is the tile to the right of the
 * direction of travel. On a diagonal stretch, parallel tracks use the same offset as on the stretch before it.
 * When the diagonal stretch continues along the same axis, the offset does not change. When the stretch is part
 * of a 90 degree curve the offset does change, which makes track k 2k pieces shorter in a curve to the right,
 * and 2k pieces longer in a curve to the left.
 *
 * During the search the effects of terraforming on the surroundings are only approximated. When a route is
 * found #TrackPlanner::Finalise calculates the exact changes to the landscape. If these are not possible the
 * tiles causing problems are remembered, and the search starts again.
 *
 * In the comments of this file 'diagonal' refers to the grid, so it means Track::Upper, Lower, Left and Right. Beware
 * that #IsDiagonalTrack uses the opposite meaning, there it means Track::X and Track::Y.
 *
 * The planner only looks at the map. Building is done with the normal commands, see #TrackPlanBuilder.
 */

#include "stdafx.h"
#include "track_planner.h"

#include "bridge.h"
#include "bridge_map.h"
#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "core/backup_type.hpp"
#include "direction_func.h"
#include "error.h"
#include "gfx_func.h"
#include "landscape.h"
#include "landscape_cmd.h"
#include "map_func.h"
#include "openttd.h"
#include "rail.h"
#include "rail_cmd.h"
#include "rail_map.h"
#include "road_map.h"
#include "settings_type.h"
#include "slope_func.h"
#include "station_map.h"
#include "strings_func.h"
#include "terraform_cmd.h"
#include "tile_cmd.h"
#include "track_func.h"
#include "tunnel_map.h"
#include "tunnelbridge_cmd.h"
#include "tunnelbridge_map.h"
#include "viewport_func.h"
#include "water_map.h"

#include "table/strings.h"

#include "safeguards.h"

static constexpr int64_t COST_UNIT = 64; ///< Cost of the length of a single tile.
static constexpr int64_t COST_UNIT_DIAGONAL = 45; ///< Cost of the length of half a diagonal tile, COST_UNIT * sqrt(0.5).
static constexpr int64_t UNREACHABLE = INT64_MAX / 4; ///< Marker for lower bounds of tiles that can not be used.
static constexpr int64_t CROSSING_COST = 8 * COST_UNIT; ///< Penalty for each level crossing.
static constexpr int MAX_TERRAFORM = 5; ///< Maximum number of levels to change a tile corner.

/** Limits for the amount of work. When there are too many nodes, the search starts again with a higher weight for the estimated remaining cost. */
static constexpr std::pair<size_t, int> SEARCH_LIMITS[] = {
	{120000, 0}, {150000, 16}, {200000, 64}, {500000, 240},
};

static constexpr uint MAX_ATTEMPTS = 25; ///< Maximum number of times to look for another route when terraforming turns out to be impossible.

/** Flags used for checking tiles. QueryCost makes the result independent of the available money. */
static constexpr DoCommandFlags PLANNER_FLAGS{DoCommandFlag::Auto, DoCommandFlag::NoWater, DoCommandFlag::QueryCost};

/** The tile corners of each edge, by DiagDirection. */
static constexpr Corner _edge_corners[4][2] = {
	{Corner::N, Corner::E}, {Corner::S, Corner::E}, {Corner::S, Corner::W}, {Corner::N, Corner::W},
};

/** The tile corners that have to be level for each of the diagonal tracks, starting at Track::Upper. */
static constexpr Corner _track_corners[4][3] = {
	{Corner::W, Corner::N, Corner::E}, {Corner::W, Corner::S, Corner::E}, {Corner::N, Corner::W, Corner::S}, {Corner::N, Corner::E, Corner::S},
};

/**
 * Get the direction of travel of a trackdir.
 * @param trackdir The trackdir.
 * @return The direction.
 */
static Direction TrackdirDirection(Trackdir trackdir)
{
	switch (trackdir) {
		case Trackdir::X_NE: return Direction::NE;
		case Trackdir::Y_SE: return Direction::SE;
		case Trackdir::X_SW: return Direction::SW;
		case Trackdir::Y_NW: return Direction::NW;
		case Trackdir::Upper_E: case Trackdir::Lower_E: return Direction::E;
		case Trackdir::Left_S: case Trackdir::Right_S: return Direction::S;
		case Trackdir::Upper_W: case Trackdir::Lower_W: return Direction::W;
		case Trackdir::Left_N: case Trackdir::Right_N: return Direction::N;
		default: NOT_REACHED();
	}
}

/**
 * Get the axial direction from which a diagonal stretch was entered.
 * @param dir Diagonal direction.
 * @param turned_right Whether the curve into the stretch was to the right.
 * @return The direction before the curve.
 */
static DiagDirection AxialDirectionBefore(Direction dir, bool turned_right)
{
	return DirToDiagDir(ChangeDir(dir, turned_right ? DirDiff::Left45 : DirDiff::Right45));
}

/**
 * Get the offset from a track to the parallel track on its right.
 * @param dir Axial direction of travel.
 * @return Tile offset.
 */
static TileIndexDiff OffsetToRight(DiagDirection dir)
{
	return TileOffsByDiagDir(ChangeDiagDir(dir, DiagDirDiff::Right90));
}

/**
 * Get the tile that has the given corner as its northern corner.
 * @param tile The tile.
 * @param corner Corner of the tile.
 * @return Tile to use for getting and changing the height of the corner.
 */
static TileIndex CornerTile(TileIndex tile, Corner corner)
{
	switch (corner) {
		case Corner::N: return tile;
		case Corner::W: return tile + TileDiffXY(1, 0);
		case Corner::S: return tile + TileDiffXY(1, 1);
		case Corner::E: return tile + TileDiffXY(0, 1);
		default: NOT_REACHED();
	}
}

/**
 * Convert a preference to a cost multiplier. The scale is quadratic, so both ends of the scale have a clear effect.
 * @param weight The preference, 0 .. TRACK_PLANNER_MAX_WEIGHT.
 * @return Multiplier in 1/25, i.e. 25 for the default preference.
 */
static int64_t WeightFactor(uint8_t weight)
{
	return static_cast<int64_t>(weight) * weight;
}

/**
 * Is a tile far enough from the map edges to build track and terraform?
 * @param tile The tile.
 * @return Whether it can be used.
 */
static bool IsUsableTile(TileIndex tile)
{
	return IsInsideMM(TileX(tile), 2, Map::MaxX() - 1) && IsInsideMM(TileY(tile), 2, Map::MaxY() - 1);
}

/** Prepare the tables that only depend on the options. */
void TrackPlanner::InitTables()
{
	/* Track heights by slope. */
	for (uint pair = 0; pair < 2; pair++) {
		for (uint s = 0; s < 32; s++) {
			for (uint t = 0; t < 6; t++) {
				NaturalTrack &nt = this->natural[pair][s][t];
				nt = {};

				Slope slope = static_cast<Slope>(s);
				if (IsSteepSlope(slope) ? (slope != SLOPE_STEEP_W && slope != SLOPE_STEEP_S && slope != SLOPE_STEEP_E && slope != SLOPE_STEEP_N) : slope == SLOPE_ELEVATED) continue;

				Track track = static_cast<Track>(t);
				TrackBits bits = track;
				if (pair != 0 && !IsDiagonalTrack(track)) bits = TRACK_BIT_HORZ.Test(track) ? TRACK_BIT_HORZ : TRACK_BIT_VERT;

				Foundation f = GetRailFoundation(slope, bits);
				if (f != Foundation::None && !IsLeveledFoundation(f) && !IsInclinedFoundation(f)) continue;
				if (f != Foundation::None && !_settings_game.construction.build_on_slopes) continue;
				int z = ApplyFoundationToSlope(f, slope);
				nt.foundation = f != Foundation::None;

				if (IsDiagonalTrack(track)) {
					nt.valid = true;
					for (uint d = 0; d < 4; d++) {
						if (DiagDirToDiagTrack(static_cast<DiagDirection>(d)) != track) continue;
						int z0 = GetSlopeZInCorner(slope, _edge_corners[d][0]);
						if (z0 != GetSlopeZInCorner(slope, _edge_corners[d][1])) nt.valid = false;
						nt.z_edge[d] = z + z0;
					}
				} else {
					const auto &corners = _track_corners[t - 2];
					int z0 = GetSlopeZInCorner(slope, corners[0]);
					nt.valid = z0 == GetSlopeZInCorner(slope, corners[1]) && z0 == GetSlopeZInCorner(slope, corners[2]);
					std::fill(std::begin(nt.z_edge), std::end(nt.z_edge), z + z0);
				}
			}
		}
	}

	/* Costs. */
	this->rail_price = std::max<Money>(1, RailBuildCost(this->options.railtype));
	this->axial_cost = COST_UNIT + this->ScaleMoney(this->rail_price * this->options.tracks);
	this->diagonal_cost = COST_UNIT_DIAGONAL + this->ScaleMoney(this->rail_price * this->options.tracks);

	/* Best bridge for each length. */
	uint best_speed = GetRailTypeInfo(this->options.railtype)->max_speed;
	if (best_speed == 0) {
		for (BridgeType type = 0; type < MAX_BRIDGES; type++) {
			if (GetBridgeSpec(type)->avail_year <= TimerGameCalendar::year) best_speed = std::max<uint>(best_speed, GetBridgeSpec(type)->speed);
		}
	}
	this->bridges.clear();
	for (uint middle = 0; middle <= std::min<uint>(_settings_game.construction.max_bridge_length, UINT8_MAX); middle++) {
		std::pair<BridgeType, int64_t> best{MAX_BRIDGES, INT64_MAX};
		for (BridgeType type = 0; type < MAX_BRIDGES; type++) {
			if (CheckBridgeAvailability(type, middle).Failed()) continue;

			int64_t cost = COST_UNIT * (middle + 2) + this->ScaleMoney(this->BridgeCost(type, middle) * this->options.tracks);
			uint speed = std::min<uint>(best_speed, GetBridgeSpec(type)->speed);
			if (best_speed > 0) cost += 2 * COST_UNIT * (middle + 2) * (best_speed - speed) / best_speed * WeightFactor(this->options.speed) / 25;
			if (cost < best.second) best = {type, cost};
		}
		this->bridges.push_back(best);
	}
}

/**
 * Convert money to search cost, taking the user's preference into account.
 * @param money Total amount of money for all tracks.
 * @return The search cost.
 */
int64_t TrackPlanner::ScaleMoney(Money money) const
{
	return (money * COST_UNIT * WeightFactor(this->options.cost) / (25 * this->rail_price * this->options.tracks)).base();
}

/**
 * Get the cost of a single bridge, without the cost of clearing tiles.
 * @param type Type of the bridge.
 * @param middle Number of tiles between the ramps.
 * @return The cost.
 */
Money TrackPlanner::BridgeCost(BridgeType type, uint middle) const
{
	int64_t length = CalcBridgeLenCostFactor(middle + 2);
	return (middle + 2) * this->rail_price + (length * _price[Price::BuildBridge] * GetBridgeSpec(type)->price >> 8);
}

/**
 * Get the cost of a single tunnel, without the cost of clearing tiles.
 * @param middle Number of tiles between the portals.
 * @return The cost.
 * @see CmdBuildTunnel
 */
Money TrackPlanner::TunnelCost(uint middle) const
{
	Money cost = 0;
	int tiles_coef = 3;
	uint tiles_bump = 25;
	for (uint tiles = 1; tiles <= middle; tiles++) {
		if (tiles == tiles_bump) {
			tiles_coef++;
			tiles_bump *= 2;
		}
		cost += _price[Price::BuildTunnel];
		cost += cost >> tiles_coef;
	}
	return cost + 2 * _price[Price::BuildTunnel] + (middle + 2) * this->rail_price;
}

/**
 * Find out what can be done with a tile.
 * @param tile The tile, must be a valid index.
 * @return Information about the tile. The reference remains valid during the search.
 */
const TrackPlanner::TileData &TrackPlanner::GetTileData(TileIndex tile)
{
	auto [it, inserted] = this->tile_data.try_emplace(tile);
	TileData &td = it->second;
	if (!inserted || !IsUsableTile(tile)) return td;

	auto [slope, z] = GetTileSlopeZ(tile);
	td.slope = slope;
	td.z = z;

	uint8_t trouble = 0;
	if (auto found = this->trouble.find(tile); found != this->trouble.end()) trouble = found->second;

	bool bridge_above = IsBridgeAbove(tile);
	if (bridge_above) td.max_track_z = GetBridgeHeight(GetSouthernBridgeEnd(tile)) - 1;

	switch (GetTileType(tile)) {
		case TileType::Clear:
		case TileType::Trees:
			td.use = TileUse::Free;
			td.terraformable = true;
			break;

		case TileType::Water:
			if (IsCoast(tile)) {
				td.use = TileUse::Free;
				td.terraformable = true;
				td.needs_terraform = true;
			} else if (IsWaterTile(tile) && IsSea(tile)) {
				td.use = TileUse::Free;
				td.terraformable = true;
				td.needs_terraform = true;
			}
			break;

		case TileType::Road:
			if (!this->options.allow_crossings || !IsNormalRoad(tile)) break;
			for (Track track : {Track::X, Track::Y}) {
				CommandCost cost = CmdBuildSingleRail(PLANNER_FLAGS, tile, this->options.railtype, track, false);
				if (cost.Failed()) continue;
				td.use = TileUse::Crossing;
				td.tracks.Set(track);
				td.clear_cost = std::max<Money>(0, cost.GetCost() - this->rail_price);
			}
			break;

		case TileType::Railway:
			if (IsPlainRail(tile) && IsTileOwner(tile, _local_company) && IsCompatibleRail(GetRailType(tile), this->options.railtype)) {
				td.use = TileUse::OwnRail;
				td.tracks = GetTrackBits(tile);
			}
			break;

		default: {
			/* Anything that can be cleared without explicitly demolishing it, for example some objects. */
			CommandCost cost = Command<Commands::LandscapeClear>::Do(PLANNER_FLAGS, tile);
			if (cost.Succeeded()) td.use = TileUse::Free;
			break;
		}
	}

	if (td.use == TileUse::Free) {
		/* Clearing sea is not allowed for building, but it is while terraforming. */
		CommandCost cost = Command<Commands::LandscapeClear>::Do(DoCommandFlags{PLANNER_FLAGS}.Reset(DoCommandFlag::NoWater), tile);
		if (cost.Failed()) {
			td.use = TileUse::Blocked;
			td.terraformable = false;
		} else {
			td.clear_cost = cost.GetCost();
		}
	}

	if (bridge_above || !this->options.allow_terraform || trouble >= 1) td.terraformable = false;
	if (trouble >= 2) td.use = TileUse::Blocked;
	return td;
}

/**
 * Check whether there is track of the company that continues beyond the edge of a tile.
 * @param tile Tile on this side of the edge.
 * @param dir Direction of the edge.
 * @param[out] z Height of the track at the edge.
 * @return Whether there is track.
 */
bool TrackPlanner::HasConnection(TileIndex tile, DiagDirection dir, int &z) const
{
	TileIndex next = tile + TileOffsByDiagDir(dir);
	if (!IsValidTile(next)) return false;
	/* Only these can have track. Some of the other tiles do not even have an owner. */
	if (!IsTileType(next, TileType::Railway) && !IsTileType(next, TileType::Station) && !IsTileType(next, TileType::TunnelBridge) && !IsLevelCrossingTile(next)) return false;
	if (!IsTileOwner(next, _local_company)) return false;

	TrackBits tracks = TrackdirBitsToTrackBits(GetTileTrackStatus(next, TransportType::Rail, RoadTramType::Invalid).trackdirs);
	if (!tracks.Any(DiagdirReachesTracks(dir))) return false;
	/* Bridges and tunnels are only connected at one side. */
	if (IsTileType(next, TileType::TunnelBridge) && GetTunnelBridgeDirection(next) != dir) return false;

	auto [slope, height] = GetFoundationSlope(next);
	const auto &corners = _edge_corners[to_underlying(ReverseDiagDir(dir))];
	z = height + std::min(GetSlopeZInCorner(RemoveHalftileSlope(slope), corners[0]), GetSlopeZInCorner(RemoveHalftileSlope(slope), corners[1]));
	return true;
}

/**
 * Add all ways to start or end the route at a tile. All parallel tracks are tried for the given tile.
 * If it is possible to connect to existing track, only the ways with the most connections are used.
 * @param tile Tile selected by the user.
 * @param start Whether this is the start of the route, or the end.
 * @return Whether at least one possible way was found.
 */
bool TrackPlanner::AddEnds(TileIndex tile, bool start)
{
	struct Candidate {
		TileIndex tile; ///< Tile of the first track.
		DiagDirection dir; ///< Direction of travel.
		int z; ///< Height of the connecting track, or -1.
	};
	std::vector<Candidate> candidates;
	uint best = 0;

	for (DiagDirection dir : EnumRange(DiagDirection::End)) {
		/* If the user selected a station, begin at the end of the platform. */
		TileIndex end = tile;
		DiagDirection out = start ? dir : ReverseDiagDir(dir);
		if (IsRailStationTile(end) && IsTileOwner(end, _local_company)) {
			if (GetRailStationAxis(end) != DiagDirToAxis(dir)) continue;
			while (IsValidTile(end) && IsRailStationTile(end)) end += TileOffsByDiagDir(out);
			if (!IsValidTile(end)) continue;
		}

		for (uint anchor = 0; anchor < this->options.tracks; anchor++) {
			uint connections = 0;
			int connection_z = -1;
			bool possible = true;
			TileIndex first = TileAddWrap(end, 0, 0);
			for (uint i = 0; i < anchor && possible; i++) {
				first = first - OffsetToRight(dir);
				possible = first < Map::Size() && IsUsableTile(first);
			}
			for (uint i = 0; i < this->options.tracks && possible; i++) {
				TileIndex t = first + static_cast<int>(i) * OffsetToRight(dir);
				if (t >= Map::Size() || !IsUsableTile(t)) {
					possible = false;
					break;
				}
				int z;
				if (this->HasConnection(t, ReverseDiagDir(out), z)) {
					connections++;
					connection_z = connection_z == -1 ? z : std::max(connection_z, z);
				}
			}
			if (!possible || connections < best) continue;
			if (connections > best) candidates.clear();
			best = connections;
			candidates.push_back({first, dir, connection_z});
		}
	}

	for (const Candidate &c : candidates) {
		for (uint i = 0; i < this->options.tracks; i++) this->reusable.insert(c.tile + static_cast<int>(i) * OffsetToRight(c.dir));
		if (!start) {
			this->goals.push_back({c.tile, DiagDirToDiagTrackdir(c.dir), c.z});
			continue;
		}

		int z_min = c.z, z_max = c.z;
		if (c.z == -1) {
			z_min = GetTileZ(c.tile);
			z_max = GetTileMaxZ(c.tile);
		}
		for (int z = z_min; z <= z_max; z++) {
			Node node{};
			node.tile = c.tile - TileOffsByDiagDir(c.dir);
			node.trackdir = DiagDirToDiagTrackdir(c.dir);
			node.z = z;
			node.run = MAX_RUN;
			node.move = Move::Start;
			node.parent = UINT32_MAX;
			this->AddNode(node);
		}
	}
	return !candidates.empty();
}

/**
 * Begin planning.
 * @param from First tile.
 * @param to Last tile.
 * @param options What the user wants.
 */
void TrackPlanner::Start(TileIndex from, TileIndex to, const TrackPlanOptions &options)
{
	this->Reset();
	this->options = options;
	this->from = from;
	this->to = to;

	uint distance = DistanceManhattan(from, to);
	/* For long routes, trade a bit of quality for a lot of speed. */
	this->estimate_factor = distance < 128 ? 17 : distance < 384 ? 19 : 22;

	if (!Company::IsValidID(_local_company) || !ValParamRailType(options.railtype) || !IsInsideMM(options.tracks, 1, TRACK_PLANNER_MAX_TRACKS + 1) || distance == 0) {
		this->status = Status::NoRoute;
		return;
	}

	AutoRestoreBackup cur_company(_current_company, _local_company);
	this->InitTables();
	this->StartSearch();
}

/** Start the search, or start it again after finding out more about the tiles that can not be used. */
void TrackPlanner::StartSearch()
{
	this->nodes.clear();
	this->node_index.clear();
	this->best_run.clear();
	this->open = {};
	this->goals.clear();
	this->tile_data.clear();
	this->reusable.clear();
	this->path.clear();

	if (!this->AddEnds(this->to, false)) {
		this->status = Status::NoRoute;
		return;
	}
	this->status = Status::Searching;

	/* Avoiding additional tiles never makes the route cheaper, so the lower bounds remain valid for later attempts. */
	if (this->bounds.empty()) {
		this->StartBounds();
	} else if (!this->AddEnds(this->from, true)) {
		this->status = Status::NoRoute;
	}
}

/** Forget everything. */
void TrackPlanner::Reset()
{
	*this = TrackPlanner{};
}

/** Start calculating the lower bounds of the costs. */
void TrackPlanner::StartBounds()
{
	/* Passing an obstacle is only possible with a bridge or tunnel, so that costs at least as much as the cheapest one, per tile. */
	this->bridge_tile_cost = UNREACHABLE;
	this->tunnel_tile_cost = UNREACHABLE;
	if (this->options.allow_bridges) {
		for (uint middle = 1; middle < this->bridges.size(); middle++) {
			if (this->bridges[middle].first != MAX_BRIDGES) this->bridge_tile_cost = std::min(this->bridge_tile_cost, this->bridges[middle].second / (middle + 2));
		}
	}
	if (this->options.allow_tunnels) {
		for (uint middle = 1; middle <= _settings_game.construction.max_tunnel_length; middle++) {
			this->tunnel_tile_cost = std::min(this->tunnel_tile_cost, COST_UNIT + this->ScaleMoney(this->TunnelCost(middle) * this->options.tracks) / (middle + 2));
		}
	}

	this->bounds.assign(Map::Size(), UNREACHABLE);
	for (const Goal &goal : this->goals) {
		this->bounds[goal.tile.base()] = 0;
		this->bounds_queue.push({0, goal.tile});
	}
	this->bounds_limit = UNREACHABLE;
	this->bounds_ready = false;
}

/**
 * Get a lower bound of the additional costs of going through a tile, compared to building on a level empty tile.
 * @param tile The tile.
 * @return The additional costs, or UNREACHABLE.
 */
int64_t TrackPlanner::GetExtraCost(TileIndex tile)
{
	if (!IsUsableTile(tile)) return UNREACHABLE;
	const TileData &td = this->GetTileData(tile);
	/* Tunnels are never at sea level, so they need a bit of height. */
	const int64_t obstacle_cost = td.z >= 2 ? std::min(this->bridge_tile_cost, this->tunnel_tile_cost) : this->bridge_tile_cost;
	const int64_t obstacle = obstacle_cost == UNREACHABLE ? UNREACHABLE : std::max<int64_t>(0, obstacle_cost - this->axial_cost);
	switch (td.use) {
		case TileUse::Free:
			if (!td.needs_terraform) return 0;
			return td.terraformable ? std::min(obstacle, this->ScaleMoney(td.clear_cost)) : obstacle;

		case TileUse::Crossing: return std::min(obstacle, CROSSING_COST / this->options.tracks);
		case TileUse::OwnRail: return this->reusable.contains(tile) ? 0 : obstacle;
		default: return obstacle;
	}
}

/**
 * Calculate the lower bound for one more tile. This is a search from the end to the start of the route, that only looks at obstacles.
 * It ignores heights, curves, and everything but the first track.
 */
void TrackPlanner::StepBounds()
{
	if (this->bounds_queue.empty()) {
		/* Everything has been visited. The start can not be reached if it has not been found. */
		this->bounds_ready = true;
		this->bounds_frontier = UNREACHABLE;
		if (this->bounds_limit == UNREACHABLE) this->status = Status::NoRoute;
		return;
	}

	auto [cost, tile] = this->bounds_queue.top();
	this->bounds_frontier = cost;
	if (cost > this->bounds_limit) {
		this->bounds_ready = true;
		return;
	}
	this->bounds_queue.pop();
	if (cost != this->bounds[tile.base()]) return;

	/* Continue a bit beyond the start, so detours are covered as well. */
	if (this->bounds_limit == UNREACHABLE && DistanceManhattan(tile, this->from) <= 1) this->bounds_limit = cost + cost / 4 + 20 * this->axial_cost;

	auto update = [this](TileIndex t, int64_t new_cost) {
		if (new_cost >= this->bounds[t.base()]) return;
		this->bounds[t.base()] = new_cost;
		this->bounds_queue.push({new_cost, t});
	};
	const int64_t extra = this->GetExtraCost(tile);
	if (extra == UNREACHABLE) return;
	for (DiagDirection dir : EnumRange(DiagDirection::End)) {
		TileIndex next = tile + TileOffsByDiagDir(dir);
		if (next >= Map::Size() || !IsUsableTile(next)) continue;
		update(next, cost + extra + this->axial_cost);

		const int64_t next_extra = this->GetExtraCost(next);
		TileIndex diagonal = next + TileOffsByDiagDir(ChangeDiagDir(dir, DiagDirDiff::Right90));
		if (next_extra == UNREACHABLE || diagonal >= Map::Size() || !IsUsableTile(diagonal)) continue;
		update(diagonal, cost + extra + next_extra + 2 * this->diagonal_cost);
		diagonal = next + TileOffsByDiagDir(ChangeDiagDir(dir, DiagDirDiff::Left90));
		if (diagonal >= Map::Size() || !IsUsableTile(diagonal)) continue;
		update(diagonal, cost + extra + next_extra + 2 * this->diagonal_cost);
	}
}

/**
 * Estimate the remaining costs to the end of the route.
 * @param tile Current tile.
 * @return Lower bound of the remaining costs.
 */
int64_t TrackPlanner::Estimate(TileIndex tile) const
{
	return std::min(this->bounds[tile.base()], this->bounds_frontier);
}

/**
 * Do a part of the search.
 * @param expansions Number of nodes to process.
 * @return New status.
 */
TrackPlanner::Status TrackPlanner::Step(uint expansions)
{
	if (this->status != Status::Searching) return this->status;

	AutoRestoreBackup cur_company(_current_company, _local_company);
	for (; expansions > 0 && this->status == Status::Searching; expansions--) {
		if (!this->bounds_ready) {
			this->StepBounds();
			/* The estimates are needed for adding the first nodes. */
			if (this->bounds_ready && this->status == Status::Searching && !this->AddEnds(this->from, true)) this->status = Status::NoRoute;
			continue;
		}

		if (this->open.empty()) {
			this->status = Status::NoRoute;
			break;
		}
		if (this->nodes.size() > SEARCH_LIMITS[this->effort].first) {
			if (this->effort + 1 == std::size(SEARCH_LIMITS)) {
				this->status = Status::TooComplex;
				break;
			}
			this->effort++;
			this->StartSearch();
			continue;
		}

		OpenNode on = this->open.top();
		this->open.pop();
		Node &node = this->nodes[on.node];
		if (node.closed || on.cost != node.cost) continue;
		node.closed = true;

		/* A longer distance since the last curve never makes things worse. When such a node has been visited already, it was cheaper too. */
		uint64_t key = static_cast<uint64_t>(node.tile.base()) << 13 | to_underlying(node.trackdir) << 9 | node.z << 1 | (node.turned_right ? 1 : 0);
		if (auto [it, inserted] = this->best_run.try_emplace(key, node.run); !inserted) {
			if (it->second >= node.run) continue;
			it->second = node.run;
		}

		bool done = node.move == Move::Piece && std::ranges::any_of(this->goals, [&node](const Goal &goal) {
			return goal.tile == node.tile && goal.trackdir == node.trackdir && (goal.z == -1 || goal.z == node.z);
		});
		if (!done) {
			this->Expand(on.node);
			continue;
		}

		for (uint32_t i = on.node; i != UINT32_MAX; i = this->nodes[i].parent) this->path.push_back(i);
		std::ranges::reverse(this->path);

		if (this->Finalise()) {
			this->status = Status::Found;
			break;
		}
		if (++this->attempts >= MAX_ATTEMPTS) {
			this->status = Status::NoRoute;
			break;
		}
		this->StartSearch();
		if (this->status != Status::Searching) break;
	}

	if (this->status != Status::Searching) {
		/* The search itself is not needed anymore, and can use a lot of memory. */
		this->node_index = {};
		this->best_run = {};
		this->bounds = {};
		this->bounds_queue = {};
		this->open = {};
	}
	return this->status;
}

/**
 * Check whether the plan can still be built, for example because the game went on since the plan was made.
 * @return Whether the plan is valid. If not, planning has to be started again.
 */
bool TrackPlanner::Revalidate()
{
	if (this->status != Status::Found) return false;

	AutoRestoreBackup cur_company(_current_company, _local_company);
	this->tile_data.clear();
	if (this->Finalise()) return true;
	this->status = Status::Idle;
	return false;
}

/**
 * Add a node to the search, or update it when a better route has been found.
 * @param node The node.
 */
void TrackPlanner::AddNode(const Node &node)
{
	uint64_t key = node.tile.base();
	key = key << 4 | to_underlying(node.trackdir);
	key = key << 8 | node.z;
	key = key << 3 | node.run;
	key = key << 1 | (node.turned_right ? 1 : 0);

	auto [it, inserted] = this->node_index.try_emplace(key, static_cast<uint32_t>(this->nodes.size()));
	if (inserted) {
		this->nodes.push_back(node);
	} else {
		Node &old = this->nodes[it->second];
		if (old.closed || old.cost <= node.cost) return;
		old = node;
	}
	this->open.push({node.cost + this->Estimate(node.tile) * (this->estimate_factor + SEARCH_LIMITS[this->effort].second) / 16, node.cost, it->second});
}

/**
 * Add a tile corner that needs to have a specific height.
 * @param mc Costs of the current move.
 * @param corner The corner.
 * @param z Height it should have.
 * @return Whether that is possible.
 */
bool TrackPlanner::AddCorner(MoveCost &mc, TileIndex corner, uint8_t z)
{
	for (uint i = 0; i < mc.num_corners; i++) {
		if (mc.corners[i].corner == corner) return mc.corners[i].z == z;
	}

	int height = TileHeight(corner);
	if (height != z) {
		/* Never dig down to sea level, that will be flooded. */
		if (z < 1 || z > _settings_game.construction.map_height_limit || Delta<int>(height, z) > MAX_TERRAFORM) return false;
		for (TileIndexDiff diff : {TileDiffXY(0, 0), TileDiffXY(-1, 0), TileDiffXY(0, -1), TileDiffXY(-1, -1)}) {
			if (!this->GetTileData(corner + diff).terraformable) return false;
		}
	}

	assert(mc.num_corners < mc.corners.size());
	mc.corners[mc.num_corners++] = {corner, z};
	return true;
}

/**
 * Add a piece of plain track.
 * @param mc Costs of the current move.
 * @param tile Tile to build on.
 * @param trackdir Trackdir to build.
 * @param z_in Height at the start of the trackdir.
 * @param z_out Height at the end of the trackdir.
 * @return Whether that is possible.
 */
bool TrackPlanner::AddPiece(MoveCost &mc, TileIndex tile, Trackdir trackdir, int z_in, int z_out)
{
	if (tile >= Map::Size()) return false;
	const TileData &td = this->GetTileData(tile);
	Track track = TrackdirToTrack(trackdir);

	switch (td.use) {
		case TileUse::Blocked: return false;
		case TileUse::OwnRail: return td.tracks.Test(track) && this->reusable.contains(tile);
		case TileUse::Crossing: if (!td.tracks.Test(track)) return false; break;
		case TileUse::Free: break;
	}
	if (std::max(z_in, z_out) > td.max_track_z) return false;

	mc.money += this->rail_price;

	if (!td.needs_terraform) {
		const NaturalTrack &nt = this->natural[this->options.tracks > 1 ? 1 : 0][td.slope][to_underlying(track)];
		DiagDirection out = TrackdirToExitdir(trackdir);
		DiagDirection in = TrackdirToExitdir(ReverseTrackdir(trackdir));
		if (nt.valid && td.z + nt.z_edge[to_underlying(in)] == z_in && td.z + nt.z_edge[to_underlying(out)] == z_out) {
			if (nt.foundation) mc.money += _price[Price::BuildFoundation];
			if (td.use == TileUse::Crossing) mc.crossings++;
			mc.money += td.clear_cost;
			return true;
		}
	}
	if (!td.terraformable) return false;

	mc.money += td.clear_cost;
	uint changed = 0;
	auto add = [&](Corner corner, int z) {
		TileIndex c = CornerTile(tile, corner);
		if (TileHeight(c) != static_cast<uint>(z)) changed++;
		return this->AddCorner(mc, c, z);
	};
	if (IsDiagonalTrack(track)) {
		const auto &in = _edge_corners[to_underlying(TrackdirToExitdir(ReverseTrackdir(trackdir)))];
		const auto &out = _edge_corners[to_underlying(TrackdirToExitdir(trackdir))];
		if (!add(in[0], z_in) || !add(in[1], z_in) || !add(out[0], z_out) || !add(out[1], z_out)) return false;
	} else {
		for (Corner corner : _track_corners[to_underlying(track) - 2]) {
			if (!add(corner, z_in)) return false;
		}
	}
	return changed != 0;
}

/**
 * Add the ramp of a bridge, or the portal of a tunnel.
 * @param mc Costs of the current move.
 * @param tile Tile of the ramp.
 * @param dir Direction of travel.
 * @param z_in Height of the landscape at the start of the tile.
 * @param z_out Height of the landscape at the end of the tile.
 * @return Whether that is possible.
 */
bool TrackPlanner::AddRamp(MoveCost &mc, TileIndex tile, DiagDirection dir, int z_in, int z_out)
{
	if (tile >= Map::Size() || z_in < 0 || z_out < 0) return false;
	const TileData &td = this->GetTileData(tile);
	if (td.use != TileUse::Free || td.max_track_z != UINT8_MAX) return false;

	mc.money += td.clear_cost;
	uint changed = 0;
	for (auto [d, z] : {std::pair{ReverseDiagDir(dir), z_in}, std::pair{dir, z_out}}) {
		for (Corner corner : _edge_corners[to_underlying(d)]) {
			TileIndex c = CornerTile(tile, corner);
			if (TileHeight(c) != static_cast<uint>(z)) changed++;
			if (!this->AddCorner(mc, c, z)) return false;
		}
	}
	return changed != 0 || !td.needs_terraform;
}

/**
 * Get the search cost of a move, from everything that was collected about it.
 * @param mc Collected costs.
 * @return The cost.
 */
int64_t TrackPlanner::FinishMove(const MoveCost &mc) const
{
	/* Changing a corner also changes the landscape around it. The amount grows quadratically with the change. */
	int64_t levels = 0;
	for (uint i = 0; i < mc.num_corners; i++) {
		int64_t change = Delta<int>(TileHeight(mc.corners[i].corner), mc.corners[i].z);
		levels += change * (change + 1) / 2;
	}

	/* Each corner is shared with the next piece, so only count half of it. */
	int64_t cost = this->ScaleMoney(mc.money + levels * _price[Price::Terraform] / 2);
	cost += levels * COST_UNIT * WeightFactor(this->options.terraform) / (25 * 2 * this->options.tracks);
	cost += mc.crossings * CROSSING_COST / this->options.tracks;
	return cost;
}

/**
 * Add all nodes that can be reached from a node.
 * @param index Index of the node.
 */
void TrackPlanner::Expand(uint32_t index)
{
	/* Take a copy; adding nodes invalidates references. */
	const Node node = this->nodes[index];
	const Direction old_dir = TrackdirDirection(node.trackdir);
	const DiagDirection exit = TrackdirToExitdir(node.trackdir);
	const TileIndex tile = node.tile + TileOffsByDiagDir(exit);
	if (tile >= Map::Size() || !IsUsableTile(tile)) return;

	const uint tracks = this->options.tracks;
	TrackdirBits trackdirs = DiagdirReachesTrackdirs(exit);
	trackdirs.Reset(TrackdirCrossesTrackdirs(node.trackdir));

	for (Trackdir trackdir : trackdirs) {
		const Direction dir = TrackdirDirection(trackdir);
		const bool axial = IsDiagonalTrackdir(trackdir);
		const bool turn = dir != old_dir;
		if (turn && node.move == Move::Start) continue;

		const bool right = turn ? DirDifference(dir, old_dir) == DirDiff::Right45 : node.turned_right;

		MoveCost base;
		int64_t base_cost = axial ? COST_UNIT : COST_UNIT_DIAGONAL;

		if (turn) {
			/* Leaving a diagonal stretch in another direction than it was entered. The tracks are not equally long. */
			if (axial && AxialDirectionBefore(old_dir, node.turned_right) != DirToDiagDir(dir)) {
				if (right) {
					if (node.run < 2 * tracks - 1) continue;
				} else {
					TileIndexDiff offset = OffsetToRight(AxialDirectionBefore(old_dir, node.turned_right));
					bool possible = true;
					for (uint k = 1; k < tracks && possible; k++) {
						TileIndex t = node.tile + static_cast<int>(k) * offset;
						Trackdir td = node.trackdir;
						for (uint i = 0; i < 2 * k && possible; i++) {
							t += TileOffsByDiagDir(TrackdirToExitdir(td));
							td = NextTrackdir(td);
							possible = t < Map::Size() && this->AddPiece(base, t, td, node.z, node.z);
						}
					}
					if (!possible) continue;
				}
			}

			/* Trains slow down when curves are close to each other, but two curves in opposite directions are less of a problem.
			 * The calculation follows Train::GetCurveSpeedLimit, where the distance is measured in half tiles. */
			base_cost += 3 * COST_UNIT / 2 * WeightFactor(this->options.straightness) / 25;
			int distance = node.run == MAX_RUN ? 12 : Clamp<int>(IsDiagonalTrackdir(node.trackdir) ? node.run * 2 : node.run, 1, 12);
			int64_t slowdown = (13 - distance) * (13 - distance);
			if (right != node.turned_right) slowdown /= 2;
			base_cost += 3 * COST_UNIT * slowdown / 144 * WeightFactor(this->options.speed) / 25;
			base_cost += COST_UNIT / 4 * WeightFactor(this->options.speed) / 25;
		}

		const TileIndexDiff offset = OffsetToRight(axial ? DirToDiagDir(dir) : AxialDirectionBefore(dir, right));
		for (int z = axial ? std::max(node.z - 1, 0) : node.z; z <= node.z + (axial ? 1 : 0); z++) {
			MoveCost mc = base;
			bool possible = true;
			for (uint k = 0; k < tracks && possible; k++) {
				possible = this->AddPiece(mc, tile + static_cast<int>(k) * offset, trackdir, node.z, z);
			}
			if (!possible) continue;

			Node next{};
			next.tile = tile;
			next.trackdir = trackdir;
			next.z = z;
			next.run = turn ? 1 : std::min<uint8_t>(node.run + 1, MAX_RUN);
			next.turned_right = right;
			next.move = Move::Piece;
			next.parent = index;
			next.cost = node.cost + base_cost + this->FinishMove(mc);
			if (z != node.z) next.cost += 3 * COST_UNIT * WeightFactor(this->options.flatness) / 25;
			this->AddNode(next);
		}
	}

	if (node.move == Move::Start || !IsDiagonalTrackdir(node.trackdir)) return;
	if (this->options.allow_bridges) this->ExpandBridges(index, DirToDiagDir(old_dir));
	if (this->options.allow_tunnels) this->ExpandTunnels(index, DirToDiagDir(old_dir));
}

/**
 * Check whether all tracks can continue without any work on the landscape.
 * @param tile Next tile of the first track.
 * @param dir Direction of travel.
 * @param z Current height.
 * @return Whether there is no reason to build a bridge or tunnel.
 */
bool TrackPlanner::IsClearAhead(TileIndex tile, DiagDirection dir, int z)
{
	for (uint k = 0; k < this->options.tracks; k++) {
		TileIndex t = tile + static_cast<int>(k) * OffsetToRight(dir);
		if (t >= Map::Size()) return true;
		const TileData &td = this->GetTileData(t);
		if (td.use != TileUse::Free || td.needs_terraform || td.slope != SLOPE_FLAT || td.z != z) return false;
	}
	return true;
}

/**
 * Check whether a bridge can be built over a tile.
 * @param tile The tile.
 * @param axis Direction of the bridge.
 * @param z Height of the lowest side of the ramps, one level below the bridge.
 * @param z_min Height of the lowest corner of the tile.
 * @param z_max Height of the highest corner of the tile.
 * @param[in,out] money Cost, the cost of clearing the tile is added.
 * @return Whether the tile can be crossed.
 */
bool TrackPlanner::CheckBridgeMiddle(TileIndex tile, Axis axis, int z, int z_min, int z_max, Money &money) const
{
	if (tile >= Map::Size() || !IsUsableTile(tile)) return false;
	if (z_max > z || z >= z_min + _settings_game.construction.max_bridge_height || IsBridgeAbove(tile)) return false;

	CheckBuildAboveProc *proc = _tile_type_procs[GetTileType(tile)]->check_build_above_proc;
	CommandCost cost = proc != nullptr ? proc(tile, PLANNER_FLAGS, axis, z + 1) : Command<Commands::LandscapeClear>::Do(PLANNER_FLAGS, tile);
	if (cost.Failed()) return false;
	money += cost.GetCost();
	return true;
}

/**
 * Add all bridges that can start after a node.
 * @param index Index of the node.
 * @param dir Direction of travel.
 */
void TrackPlanner::ExpandBridges(uint32_t index, DiagDirection dir)
{
	const Node node = this->nodes[index];
	const TileIndexDiff delta = TileOffsByDiagDir(dir);
	const TileIndexDiff offset = OffsetToRight(dir);
	const TileIndex start = node.tile + delta;
	if (!IsUsableTile(start) || !IsUsableTile(start + delta)) return;
	if (this->IsClearAhead(start + delta, dir, node.z)) return;

	/* The bridge can start with a ramp on a level tile, or with a level deck on a tile that slopes down. */
	for (int z : {node.z + 0, node.z - 1}) {
		if (z < 0) continue;

		MoveCost ramp;
		bool possible = true;
		for (uint k = 0; k < this->options.tracks && possible; k++) {
			possible = this->AddRamp(ramp, start + static_cast<int>(k) * offset, dir, node.z, z);
		}
		if (!possible) continue;

		TileIndex tile = start;
		for (uint middle = 1; middle < this->bridges.size(); middle++) {
			tile += delta;
			for (uint k = 0; k < this->options.tracks && possible; k++) {
				TileIndex t = tile + static_cast<int>(k) * offset;
				possible = t < Map::Size() && IsUsableTile(t) && this->CheckBridgeMiddle(t, DiagDirToAxis(dir), z, GetTileZ(t), GetTileMaxZ(t), ramp.money);
			}
			if (!possible || !IsUsableTile(tile + delta)) break;
			if (this->bridges[middle].first == MAX_BRIDGES) continue;

			for (int z_end : {z, z + 1}) {
				MoveCost mc = ramp;
				bool end_possible = true;
				for (uint k = 0; k < this->options.tracks && end_possible; k++) {
					end_possible = this->AddRamp(mc, tile + delta + static_cast<int>(k) * offset, dir, z, z_end);
				}
				if (!end_possible) continue;

				Node next{};
				next.tile = tile + delta;
				next.trackdir = node.trackdir;
				next.z = z_end;
				next.run = MAX_RUN;
				next.turned_right = node.turned_right;
				next.move = Move::Bridge;
				next.length = middle;
				next.span_z = z;
				next.parent = index;
				next.cost = node.cost + this->bridges[middle].second + this->FinishMove(mc);
				/* The ramps on level tiles are slopes too. */
				uint slopes = (z == node.z ? 1 : 0) + (z == z_end ? 1 : 0);
				next.cost += slopes * 3 * COST_UNIT * WeightFactor(this->options.flatness) / 25;
				this->AddNode(next);
			}
		}
	}
}

/**
 * Add all tunnels that can start after a node.
 * @param index Index of the node.
 * @param dir Direction of travel.
 */
void TrackPlanner::ExpandTunnels(uint32_t index, DiagDirection dir)
{
	const Node node = this->nodes[index];
	const TileIndexDiff delta = TileOffsByDiagDir(dir);
	const TileIndexDiff offset = OffsetToRight(dir);
	const TileIndex start = node.tile + delta;
	const int z = node.z;
	if (z == 0 || !IsUsableTile(start)) return;

	/* Checking for other tunnels is slow, so that is left to Finalise. */
	auto is_below = [&](TileIndex tile) {
		for (uint k = 0; k < this->options.tracks; k++) {
			TileIndex t = tile + static_cast<int>(k) * offset;
			if (t >= Map::Size() || !IsUsableTile(t) || GetTileZ(t) <= z) return false;
		}
		return true;
	};
	if (!is_below(start + delta)) return;

	MoveCost portal;
	for (uint k = 0; k < this->options.tracks; k++) {
		if (!this->AddRamp(portal, start + static_cast<int>(k) * offset, dir, z, z + 1)) return;
	}

	TileIndex tile = start;
	for (uint middle = 1; middle <= std::min<uint>(_settings_game.construction.max_tunnel_length, UINT8_MAX); middle++) {
		tile += delta;
		if (!is_below(tile) || !IsUsableTile(tile + delta)) break;

		MoveCost mc = portal;
		bool possible = true;
		for (uint k = 0; k < this->options.tracks && possible; k++) {
			possible = this->AddRamp(mc, tile + delta + static_cast<int>(k) * offset, dir, z + 1, z);
		}
		if (!possible) continue;
		mc.money += this->TunnelCost(middle) * this->options.tracks;

		Node next{};
		next.tile = tile + delta;
		next.trackdir = node.trackdir;
		next.z = z;
		next.run = MAX_RUN;
		next.turned_right = node.turned_right;
		next.move = Move::Tunnel;
		next.length = middle;
		next.span_z = z;
		next.parent = index;
		next.cost = node.cost + COST_UNIT * (middle + 2) + this->FinishMove(mc);
		this->AddNode(next);
	}
}

/**
 * Remember that a tile caused a problem, so the next search will avoid it.
 * @param tile The tile.
 * @return Always false, for the convenience of the caller.
 */
bool TrackPlanner::Escalate(TileIndex tile)
{
	uint8_t &trouble = this->trouble[tile];
	/* Without terraforming there is only one thing left to do. */
	trouble = trouble == 0 && this->GetTileData(tile).terraformable ? 1 : 2;
	return false;
}

/**
 * Convert the path of the first track to a complete plan for all tracks, and calculate the exact changes to the landscape.
 * @return True if the plan can be built, false if another path has to be found.
 */
bool TrackPlanner::Finalise()
{
	/** Something that puts demands on the slope of a tile. */
	struct Demand {
		TileIndex tile; ///< The tile.
		Trackdir trackdir; ///< Trackdir that is used.
		int z_in; ///< Height of the landscape or track at the start.
		int z_out; ///< Height of the landscape or track at the end.
		bool exact; ///< For ramps and portals, the slope itself has to match.
	};

	const uint tracks = this->options.tracks;
	this->plan = {};
	TrackPlan &plan = this->plan;
	std::vector<Demand> demands;
	TileHashMap<TrackBits> track_bits;

	/* Lay out all tracks. The first node of the path is virtual. */
	for (uint k = 0; k < tracks; k++) {
		size_t run_start = SIZE_MAX;
		auto end_run = [&]() {
			if (run_start == SIZE_MAX) return;
			plan.runs.push_back({plan.pieces[run_start].tile, plan.pieces.back().tile, TrackdirToTrack(plan.pieces[run_start].trackdir)});
			run_start = SIZE_MAX;
		};
		auto add_piece = [&](TileIndex tile, Trackdir trackdir, int z_in, int z_out) {
			if (run_start != SIZE_MAX && TrackdirDirection(plan.pieces.back().trackdir) != TrackdirDirection(trackdir)) end_run();
			plan.pieces.push_back({tile, trackdir, static_cast<uint8_t>(z_in), static_cast<uint8_t>(z_out)});
			if (run_start == SIZE_MAX) run_start = plan.pieces.size() - 1;
			demands.push_back({tile, trackdir, z_in, z_out, false});
			track_bits[tile].Set(TrackdirToTrack(trackdir));
		};

		for (size_t i = 1; i < this->path.size(); i++) {
			const Node &node = this->nodes[this->path[i]];
			const int z_in = this->nodes[node.parent].z;
			const Direction dir = TrackdirDirection(node.trackdir);

			if (IsDiagonalTrackdir(node.trackdir)) {
				const DiagDirection diagdir = DirToDiagDir(dir);
				const TileIndex tile = node.tile + static_cast<int>(k) * OffsetToRight(diagdir);
				if (node.move == Move::Piece) {
					add_piece(tile, node.trackdir, z_in, node.z);
					continue;
				}

				end_run();
				const bool is_bridge = node.move == Move::Bridge;
				const TileIndex start = tile - (node.length + 1) * TileOffsByDiagDir(diagdir);
				const int z_deck = node.span_z + (is_bridge ? 0 : 1);
				demands.push_back({start, node.trackdir, z_in, z_deck, true});
				demands.push_back({tile, node.trackdir, z_deck, node.z, true});
				plan.spans.push_back({start, tile, is_bridge, node.span_z, is_bridge ? this->bridges[node.length].first : 0});
				for (TileIndex t : {start, tile}) {
					if (track_bits[t].Any()) return this->Escalate(t);
					track_bits[t].Set(TrackdirToTrack(node.trackdir));
				}
				continue;
			}

			/* Handle a diagonal stretch at once. */
			size_t last = i;
			while (TrackdirDirection(this->nodes[this->path[last + 1]].trackdir) == dir) last++;
			const DiagDirection before = AxialDirectionBefore(dir, node.turned_right);
			const Direction after = TrackdirDirection(this->nodes[this->path[last + 1]].trackdir);
			const TileIndexDiff offset = static_cast<int>(k) * OffsetToRight(before);

			size_t length = last - i + 1;
			if (DirToDiagDir(after) != before) {
				if (DirDifference(after, dir) == DirDiff::Right45) {
					length -= 2 * k;
				} else {
					length += 2 * k;
				}
			}
			TileIndex tile = node.tile + offset;
			Trackdir trackdir = node.trackdir;
			for (size_t j = 0; j < length; j++) {
				add_piece(tile, trackdir, node.z, node.z);
				tile += TileOffsByDiagDir(TrackdirToExitdir(trackdir));
				trackdir = NextTrackdir(trackdir);
			}
			i = last;
		}
		end_run();
	}

	/* The route may not cross itself. */
	for (const auto &[tile, bits] : track_bits) {
		if (bits.Count() > 1 && bits != TRACK_BIT_HORZ && bits != TRACK_BIT_VERT) return this->Escalate(tile);
	}
	{
		std::unordered_set<uint64_t> seen;
		for (const PlannedPiece &p : plan.pieces) {
			if (!seen.insert(static_cast<uint64_t>(p.tile.base()) << 3 | to_underlying(TrackdirToTrack(p.trackdir))).second) return this->Escalate(p.tile);
		}
	}

	/* Calculate the new landscape. Start without changes, and only add those that turn out to be necessary. Every
	 * change is spread to the surrounding corners, just like the terraform command does. */
	struct NewHeight {
		uint8_t z; ///< New height.
		TileIndex cause; ///< Tile for which the change is needed.
		bool fixed; ///< Whether this exact height is needed, or just a side effect.
	};
	TileHashMap<NewHeight> heights;
	auto get_height = [&heights](TileIndex corner) -> int {
		auto it = heights.find(corner);
		return it == heights.end() ? TileHeight(corner) : it->second.z;
	};
	auto get_slope = [&get_height](TileIndex tile) -> std::tuple<Slope, int, int> {
		int z_n = get_height(CornerTile(tile, Corner::N));
		int z_w = get_height(CornerTile(tile, Corner::W));
		int z_s = get_height(CornerTile(tile, Corner::S));
		int z_e = get_height(CornerTile(tile, Corner::E));
		int z_min = std::min({z_n, z_w, z_s, z_e});
		int z_max = std::max({z_n, z_w, z_s, z_e});
		Slope slope = z_max > z_min + 1 ? SLOPE_STEEP : SLOPE_FLAT;
		if (z_n > z_min) slope |= SLOPE_N;
		if (z_w > z_min) slope |= SLOPE_W;
		if (z_s > z_min) slope |= SLOPE_S;
		if (z_e > z_min) slope |= SLOPE_E;
		return {slope, z_min, z_max};
	};
	auto change_height = [&](TileIndex corner, int z, TileIndex cause) -> bool {
		if (auto it = heights.find(corner); it != heights.end() && it->second.fixed) {
			if (it->second.z == z) return true;
			this->Escalate(it->second.cause);
			return this->Escalate(cause);
		}

		std::queue<TileIndex> spread;
		auto set = [&](TileIndex c, int height, bool fixed) -> bool {
			if (static_cast<int>(TileHeight(c)) != height) {
				if (height < 0 || height > _settings_game.construction.map_height_limit) return false;
				for (TileIndexDiff diff : {TileDiffXY(0, 0), TileDiffXY(-1, 0), TileDiffXY(0, -1), TileDiffXY(-1, -1)}) {
					if (!this->GetTileData(c + diff).terraformable) return false;
				}
			}
			heights[c] = {static_cast<uint8_t>(height), cause, fixed};
			spread.push(c);
			return true;
		};
		if (!set(corner, z, true)) return this->Escalate(cause);
		while (!spread.empty()) {
			TileIndex c = spread.front();
			spread.pop();
			int height = get_height(c);
			for (DiagDirection dir : EnumRange(DiagDirection::End)) {
				TileIndex next = c + TileOffsByDiagDir(dir);
				if (next >= Map::Size()) return this->Escalate(cause);
				int old_height = get_height(next);
				int new_height = Clamp(old_height, height - 1, height + 1);
				if (new_height == old_height) continue;
				if (auto it = heights.find(next); it != heights.end() && it->second.fixed) {
					this->Escalate(it->second.cause);
					return this->Escalate(cause);
				}
				if (!set(next, new_height, false)) return this->Escalate(cause);
			}
		}
		return true;
	};

	/* Changing the landscape for one tile can influence another tile that was fine before, so repeat until nothing changes. */
	Money foundation_cost;
	for (bool changed = true; changed;) {
		changed = false;
		foundation_cost = 0;
		for (const Demand &d : demands) {
			const TileData &td = this->GetTileData(d.tile);
			const Track track = TrackdirToTrack(d.trackdir);
			const DiagDirection in = TrackdirToExitdir(ReverseTrackdir(d.trackdir));
			const DiagDirection out = TrackdirToExitdir(d.trackdir);
			auto [slope, z_min, z_max] = get_slope(d.tile);

			if (td.use == TileUse::OwnRail && !d.exact) {
				if (td.tracks.Test(track) && this->reusable.contains(d.tile)) continue;
				return this->Escalate(d.tile);
			}
			if (td.use == TileUse::Blocked || (td.use == TileUse::Crossing && !td.tracks.Test(track)) || (d.exact && td.use != TileUse::Free)) return this->Escalate(d.tile);

			const auto &corners_in = _edge_corners[to_underlying(in)];
			const auto &corners_out = _edge_corners[to_underlying(out)];

			bool good;
			if (d.exact) {
				good = get_height(CornerTile(d.tile, corners_in[0])) == d.z_in && get_height(CornerTile(d.tile, corners_in[1])) == d.z_in &&
						get_height(CornerTile(d.tile, corners_out[0])) == d.z_out && get_height(CornerTile(d.tile, corners_out[1])) == d.z_out;
			} else {
				const NaturalTrack &nt = this->natural[track_bits[d.tile].Count() > 1 ? 1 : 0][slope][to_underlying(track)];
				good = nt.valid && z_min + nt.z_edge[to_underlying(in)] == d.z_in && z_min + nt.z_edge[to_underlying(out)] == d.z_out;
				if (good && nt.foundation) foundation_cost += _price[Price::BuildFoundation];
			}
			if (good) {
				if (!td.needs_terraform || slope != td.slope || z_min != td.z) continue;
				return this->Escalate(d.tile);
			}

			if (!td.terraformable) return this->Escalate(d.tile);
			changed = true;
			if (IsDiagonalTrack(track)) {
				for (Corner c : corners_in) if (!change_height(CornerTile(d.tile, c), d.z_in, d.tile)) return false;
				for (Corner c : corners_out) if (!change_height(CornerTile(d.tile, c), d.z_out, d.tile)) return false;
			} else {
				for (Corner c : _track_corners[to_underlying(track) - 2]) if (!change_height(CornerTile(d.tile, c), d.z_in, d.tile)) return false;
			}
		}
	}

	/* Collect the changes, and check for flooding and tunnels. */
	TileHashSet cleared;
	for (const auto &[corner, height] : heights) {
		if (TileHeight(corner) == height.z) continue;
		if (height.z == 0) return this->Escalate(height.cause);
		/* Lowering land randomly creates rocks, and clearing those costs money again. Add the average. */
		if (height.z < TileHeight(corner)) {
			plan.cost += 3 * (TileHeight(corner) - height.z) * _price[Price::ClearRocks] * (height.z + 1) / _settings_game.construction.map_height_limit;
		}
		plan.heights.emplace_back(corner, height.z);
		plan.terraforming += Delta<int>(TileHeight(corner), height.z);
		for (TileIndexDiff diff : {TileDiffXY(0, 0), TileDiffXY(-1, 0), TileDiffXY(0, -1), TileDiffXY(-1, -1)}) {
			TileIndex tile = corner + diff;
			if (!cleared.insert(tile).second) continue;
			if (IsTunnelInWay(tile, std::get<1>(get_slope(tile)))) return this->Escalate(height.cause);
			plan.cost += this->GetTileData(tile).clear_cost;
		}
	}
	/* Use a fixed order, so the result does not depend on the hash function. */
	std::ranges::sort(plan.heights);
	plan.cost += plan.terraforming * _price[Price::Terraform] + foundation_cost;

	/* Check whether the bridges and tunnels still fit. */
	TileHashSet below_bridge; ///< Tiles below the bridges of this plan.
	TileHashSet above_tunnel; ///< Tiles above the tunnels of this plan.
	for (const PlannedSpan &span : plan.spans) {
		const Axis axis = TileX(span.start) == TileX(span.end) ? Axis::Y : Axis::X;
		const TileIndexDiff delta = span.start < span.end ? TileOffsByAxis(axis) : -TileOffsByAxis(axis);
		uint middle = 0;
		for (TileIndex t = span.start + delta; t != span.end; t += delta) {
			middle++;
			if (track_bits.contains(t)) return this->Escalate(t);
			/* Bridges can't cross each other, and neither can tunnels at the same height. The map doesn't have those of this plan yet. */
			if (!(span.is_bridge ? below_bridge : above_tunnel).insert(t).second) return this->Escalate(span.start);
			auto [slope, z_min, z_max] = get_slope(t);
			if (span.is_bridge ? !this->CheckBridgeMiddle(t, axis, span.z, z_min, z_max, plan.cost) : (z_min <= span.z || IsTunnelInWay(t, span.z))) return this->Escalate(span.start);
		}
		plan.cost += span.is_bridge ? this->BridgeCost(span.bridge_type, middle) : this->TunnelCost(middle);
		(span.is_bridge ? plan.bridges : plan.tunnels)++;
	}

	/* Rails, and clearing the land for them. */
	for (const Demand &d : demands) {
		const TileData &td = this->GetTileData(d.tile);
		if (td.use == TileUse::OwnRail) continue;
		if (!d.exact) plan.cost += this->rail_price;
		if (cleared.insert(d.tile).second) plan.cost += td.clear_cost;
	}

	/* Statistics of the first track. */
	uint half_tiles = 0;
	for (size_t i = 1; i < this->path.size(); i++) {
		const Node &node = this->nodes[this->path[i]];
		const Node &previous = this->nodes[node.parent];
		if (node.trackdir != previous.trackdir && TrackdirDirection(node.trackdir) != TrackdirDirection(previous.trackdir)) plan.curves++;
		if (node.move == Move::Piece) {
			half_tiles += IsDiagonalTrackdir(node.trackdir) ? 2 : 1;
			if (node.z != previous.z) plan.slopes++;
		} else {
			half_tiles += 2 * (node.length + 2);
			if (node.move == Move::Bridge) plan.slopes += (node.span_z == previous.z ? 1 : 0) + (node.span_z == node.z ? 1 : 0);
		}
	}
	plan.length = CeilDiv(half_tiles, 2);
	return true;
}


/* Showing the plan in the viewports. */

static TileHashMap<PlannedTileHighlight> _planned_tiles; ///< Tiles of the plan that is shown to the user.

/**
 * Change the plan that is shown in the viewports.
 * @param plan The plan, or \c nullptr to show nothing.
 * @param start Start of the route, or #INVALID_TILE.
 */
void SetPlannedTrackHighlight(const TrackPlan *plan, TileIndex start)
{
	for (const auto &[tile, highlight] : _planned_tiles) {
		if (tile < Map::Size()) MarkTileDirtyByTile(tile);
	}
	_planned_tiles.clear();

	if (start != INVALID_TILE) _planned_tiles[start].endpoint = true;
	if (plan != nullptr) {
		for (const auto &[corner, z] : plan->heights) {
			for (TileIndexDiff diff : {TileDiffXY(0, 0), TileDiffXY(-1, 0), TileDiffXY(0, -1), TileDiffXY(-1, -1)}) _planned_tiles[corner + diff].terraform = true;
		}
		for (const PlannedPiece &piece : plan->pieces) _planned_tiles[piece.tile].tracks.Set(TrackdirToTrack(piece.trackdir));
		for (const PlannedSpan &span : plan->spans) {
			for (TileIndex tile : TileArea(span.start, span.end)) _planned_tiles[tile].span = true;
		}
	}
	for (const auto &[tile, highlight] : _planned_tiles) MarkTileDirtyByTile(tile);
}

/**
 * Get what the current plan wants to do with a tile.
 * @param tile The tile.
 * @return The planned use, or \c nullptr if the tile is not a part of the plan.
 */
const PlannedTileHighlight *GetPlannedTileHighlight(TileIndex tile)
{
	if (_planned_tiles.empty()) return nullptr;
	auto it = _planned_tiles.find(tile);
	return it == _planned_tiles.end() ? nullptr : &it->second;
}


/* Building. */

TrackPlanBuilder _track_plan_builder; ///< Builder for the plan of the local company.

/**
 * Command callback for all commands of the track planner.
 * @param result The result of the command.
 */
void CcTrackPlanner(Commands, const CommandCost &result, const CommandDataBuffer &, CommandDataBuffer)
{
	_track_plan_builder.OnCommandResult(result);
}

/**
 * Handle the result of a command.
 * @param result The result.
 */
void TrackPlanBuilder::OnCommandResult(const CommandCost &result)
{
	this->waiting = false;
	if (result.Failed() && result.GetErrorMessage() != STR_ERROR_ALREADY_BUILT) this->failed = true;
}

/**
 * Begin building.
 * @param plan The plan to build.
 * @param railtype Rail type to use.
 */
void TrackPlanBuilder::Start(const TrackPlan &plan, RailType railtype)
{
	*this = TrackPlanBuilder{};
	this->plan = plan;
	this->railtype = railtype;
	this->active = true;
}

/** Stop building. Everything that has been built already remains. */
void TrackPlanBuilder::Stop()
{
	*this = TrackPlanBuilder{};
}

/**
 * Get how much of the work has been done.
 * @return Percentage.
 */
uint TrackPlanBuilder::GetProgress() const
{
	size_t total = this->plan.heights.size() + this->plan.spans.size() + this->plan.runs.size();
	return total == 0 ? 0 : static_cast<uint>(this->position * 100 / total);
}

/**
 * Test a command, and send it if it will succeed.
 * @tparam Tcmd The command.
 * @param tile Location to show errors.
 * @param args Arguments of the command.
 * @return True if the next command can be sent, false if we have to wait or stop.
 */
template <Commands Tcmd, typename... Targs>
bool TrackPlanBuilder::Execute(TileIndex tile, Targs... args)
{
	CommandCost cost = ExtractCommandCost(Command<Tcmd>::Do(CommandFlagsToDCFlags(GetCommandFlags<Tcmd>()), args...));
	if (cost.Failed()) {
		if (cost.GetErrorMessage() == STR_ERROR_ALREADY_BUILT) return true;
		/* The limit is raised a bit every tick, so continue later. */
		if (cost.GetErrorMessage() == STR_ERROR_TERRAFORM_LIMIT_REACHED) return false;

		ShowErrorMessage(GetEncodedString(STR_ERROR_CAN_T_BUILD_PLANNED_TRACK), TileX(tile) * TILE_SIZE, TileY(tile) * TILE_SIZE, cost);
		this->Stop();
		return false;
	}

	this->waiting = true;
	if (!Command<Tcmd>::Post(STR_ERROR_CAN_T_BUILD_PLANNED_TRACK, CcTrackPlanner, args...)) this->failed = true;
	if (this->failed) {
		this->Stop();
		return false;
	}
	/* In a network game the result arrives later. The next command may depend on it. */
	return !this->waiting;
}

/**
 * Continue building.
 * @return Whether there is more to do.
 */
bool TrackPlanBuilder::Tick()
{
	if (!this->active) return false;
	if (this->failed || !Company::IsValidID(_local_company)) {
		this->Stop();
		return false;
	}
	if (this->waiting) return true;
	/* With shift pressed commands are only estimated, and while paused they might not be allowed. */
	if (IsShiftPressed() || (_pause_mode.Any() && !IsCommandAllowedWhilePaused(Commands::BuildRail))) return true;

	AutoRestoreBackup cur_company(_current_company, _local_company);
	for (uint budget = 64; budget > 0; budget--) {
		size_t index = this->position;

		if (index < this->plan.heights.size()) {
			auto [corner, z] = this->plan.heights[index];
			uint height = TileHeight(corner);
			if (height == z) {
				this->position++;
				continue;
			}
			if (!this->Execute<Commands::TerraformLand>(corner, corner, SLOPE_N, height < z)) return this->active;
			continue;
		}
		index -= this->plan.heights.size();

		if (index < this->plan.spans.size()) {
			const PlannedSpan span = this->plan.spans[index];
			this->position++;
			bool next = span.is_bridge ?
					this->Execute<Commands::BuildBridge>(span.start, span.end, span.start, TransportType::Rail, span.bridge_type, this->railtype, INVALID_ROADTYPE) :
					this->Execute<Commands::BuildTunnel>(span.start, span.start, TransportType::Rail, this->railtype, INVALID_ROADTYPE);
			if (!next) return this->active;
			continue;
		}
		index -= this->plan.spans.size();

		if (index < this->plan.runs.size()) {
			const PlannedRun run = this->plan.runs[index];
			this->position++;
			if (!this->Execute<Commands::BuildRailLong>(run.start, run.end, run.start, this->railtype, run.track, false, true)) return this->active;
			continue;
		}

		this->Stop();
		return false;
	}
	return true;
}
