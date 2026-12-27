/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file rail_layout_cmd.cpp Command to build rail station layouts, including the terraforming for them. */

#include "stdafx.h"
#include "rail_layout_cmd.h"
#include "command_func.h"
#include "company_func.h"
#include "landscape_cmd.h"
#include "rail.h"
#include "rail_cmd.h"
#include "signal_func.h"
#include "station_cmd.h"
#include "terraform_cmd.h"
#include "tile_map.h"
#include "town.h"
#include "tunnelbridge_cmd.h"
#include "tunnelbridge_map.h"
#include "water_map.h"

#include "table/strings.h"

#include "safeguards.h"

/** Changes the heights of the map for as long as this object exists. */
class TemporaryTileHeights {
	std::vector<std::pair<TileIndex, uint>> old_heights; ///< The original heights.

public:
	/**
	 * Change the heights.
	 * @param new_heights The heights to set.
	 */
	TemporaryTileHeights(const std::map<TileIndex, int> &new_heights)
	{
		for (const auto &[tile, height] : new_heights) {
			this->old_heights.emplace_back(tile, TileHeight(tile));
			SetTileHeight(tile, height);
		}
	}

	~TemporaryTileHeights()
	{
		for (const auto &[tile, height] : this->old_heights) SetTileHeight(tile, height);
	}

	TemporaryTileHeights(const TemporaryTileHeights &) = delete;
	TemporaryTileHeights &operator=(const TemporaryTileHeights &) = delete;
};

/** A layout at a location on the map, with everything needed to build it. */
struct RailLayoutPlan {
	RailLayout layout; ///< The layout to build.
	TileIndex tile; ///< The northern tile of the layout.
	RailType railtype; ///< Type of rail to build.
	Axis axis; ///< Direction of the platforms.
	uint8_t platforms; ///< Number of platforms.
	uint8_t length; ///< Length of the platforms.
	SignalVariant sigvar; ///< Variant of the signals.
	StationID station_to_join; ///< Station to join.
	bool adjacent; ///< Whether to allow stations directly adjacent to other stations.

	std::map<TileIndex, int> corners; ///< All tiles of which the north corner must be at a certain height, relative to the height of the layout.
	int height = 0; ///< The height to build at.

	/**
	 * Get the location on the map.
	 * @param lt The tile in the layout.
	 * @return The location.
	 */
	TileIndex GetTile(const RailLayoutTile &lt) const { return this->tile + TileDiffXY(lt.x, lt.y); }

	/**
	 * Terraform the land for the layout, or test that.
	 * @param flags The command flags.
	 * @param[out] new_heights The heights of all corners that (would) have changed.
	 * @return The cost or an error, and the tile that caused the error.
	 */
	std::tuple<CommandCost, TileIndex> Terraform(DoCommandFlags flags, std::map<TileIndex, int> &new_heights) const
	{
		std::vector<std::pair<TileIndex, int>> heights;
		for (const auto &[corner, offset] : this->corners) heights.emplace_back(corner, this->height + offset);
		return TerraformCornersToHeights(flags, heights, new_heights);
	}

	/**
	 * Check whether to build a tunnel from this entrance; every tunnel only has to be built from one end.
	 * @param lt The tunnel entrance.
	 * @return \c true for exactly one of the two entrances.
	 */
	static bool IsTunnelStart(const RailLayoutTile &lt) { return lt.tunnel == DiagDirection::SE || lt.tunnel == DiagDirection::SW; }

	/**
	 * Build or test the station.
	 * @param flags The command flags.
	 * @return The cost or an error.
	 */
	CommandCost BuildStation(DoCommandFlags flags) const
	{
		return Command<Commands::BuildRailStation>::Do(flags, this->tile + TileDiffXY(this->layout.platform_x, this->layout.platform_y),
				this->railtype, this->axis, this->platforms, this->length, STAT_CLASS_DFLT, 0, this->station_to_join, this->adjacent);
	}
};

/**
 * Check whether a tile can be used for a layout, i.e. whether there are no structures on it.
 * Water is only checked roughly, as whether that is a problem depends on the terraforming.
 * @param flags The command flags.
 * @param tile The tile to check.
 * @return An error if the tile cannot be used.
 */
static CommandCost CheckRailLayoutTile(DoCommandFlags flags, TileIndex tile)
{
	switch (GetTileType(tile)) {
		case TileType::Clear:
		case TileType::Trees:
			return CommandCost();

		case TileType::Water:
			/* Shores can be raised. Rivers and canals would block the station when they are already at the right height. */
			if (IsCoastTile(tile) || (IsWaterTile(tile) && IsSea(tile))) return CommandCost();
			return CommandCost(STR_ERROR_CAN_T_BUILD_ON_WATER);

		default: {
			CommandCost ret = Command<Commands::LandscapeClear>::Do(flags, tile);
			if (ret.Failed()) return ret;
			/* Half road tiles are automatically cleared, but building rail on it can make a level crossing. */
			if (IsTileType(tile, TileType::Road)) return CommandCost(STR_ERROR_MUST_REMOVE_ROAD_FIRST);
			return CommandCost();
		}
	}
}

/**
 * Test building a layout at a certain height.
 * @param flags The command flags, without DoCommandFlag::Execute.
 * @param plan The layout to build, including the height.
 * @return The estimated cost or an error, and the tile that caused the error.
 */
static std::tuple<CommandCost, TileIndex> TestRailLayout(DoCommandFlags flags, const RailLayoutPlan &plan)
{
	/* Any water left will be removed by the terraforming. */
	flags.Reset(DoCommandFlag::NoWater);

	std::map<TileIndex, int> new_heights;
	auto [cost, err_tile] = plan.Terraform(flags, new_heights);
	if (cost.Failed()) return { cost, err_tile };

	/* Everything else has to be tested with the land as it is after terraforming. The type of the tiles isn't
	 * changed, so clearing the original contents is counted twice when terraforming. On the other hand excavating
	 * can randomly leave rocks, which are more expensive to clear. So this is only an estimate, like for levelling. */
	TemporaryTileHeights terraformed(new_heights);

	CommandCost ret = plan.BuildStation(flags);
	if (ret.Failed()) return { ret, INVALID_TILE };
	cost.AddCost(ret.GetCost());

	for (const RailLayoutTile &lt : plan.layout.tiles) {
		if (lt.platform) continue;

		/* The tile is only cleared for the first track. The generator ensures the others can be combined with it. */
		TileIndex t = plan.GetTile(lt);
		if (IsValidDiagDirection(lt.tunnel)) {
			if (!plan.IsTunnelStart(lt)) continue;
			ret = Command<Commands::BuildTunnel>::Do(flags, t, TransportType::Rail, plan.railtype, INVALID_ROADTYPE);
			if (ret.Failed()) return { ret, t };
			cost.AddCost(ret.GetCost());
			continue;
		}
		ret = Command<Commands::BuildRail>::Do(flags, t, plan.railtype, FindFirstTrack(lt.tracks), false);
		if (ret.Failed()) return { ret, t };
		cost.AddCost(ret.GetCost());
		cost.AddCost(RailBuildCost(plan.railtype) * (lt.tracks.Count() - 1));
		if (IsValidTrackdir(lt.signal)) cost.AddCost(_price[Price::BuildSignals]);
	}

	return { cost, INVALID_TILE };
}

/**
 * Find the best height to build the layout at, i.e. the one with the least terraforming that is possible.
 * @param flags The command flags, without DoCommandFlag::Execute.
 * @param[in,out] plan The layout to build, the height gets set.
 * @return The estimated cost or an error, and the tile that caused the error.
 */
static std::tuple<CommandCost, TileIndex> FindRailLayoutHeight(DoCommandFlags flags, RailLayoutPlan &plan)
{
	int lowest = INT_MAX;
	int highest = 0;
	for (const auto &[t, _] : plan.corners) {
		lowest = std::min<int>(lowest, TileHeight(t));
		highest = std::max<int>(highest, TileHeight(t));
	}
	if (highest == 0) {
		/* All at sea level. Building on dry land is fine, but don't fill in open sea. */
		for (const RailLayoutTile &lt : plan.layout.tiles) {
			TileIndex t = plan.GetTile(lt);
			if (HasTileWaterGround(t)) return { CommandCost(STR_ERROR_CAN_T_BUILD_ON_WATER), t };
		}
	}
	/* Don't dig down to sea level, as that might flood. */
	if (highest > 0) lowest = std::max(lowest, 1);
	if (!plan.layout.lowered.empty()) {
		/* Same for the ramps to the tunnels; raise the land when it is too low for those. */
		lowest = std::max(lowest, 2);
		highest = std::max(highest, 2);
	}

	std::vector<std::pair<int, int>> candidates; // Amount of terraforming and height.
	for (int height = lowest; height <= highest; height++) {
		int amount = 0;
		for (const auto &[t, offset] : plan.corners) amount += abs(static_cast<int>(TileHeight(t)) - height - offset);
		candidates.emplace_back(amount, height);
	}
	std::ranges::sort(candidates);

	/* When it is not possible at any height, the error for the preferred height is the most useful one. */
	std::optional<std::tuple<CommandCost, TileIndex>> first_error;
	for (const auto &[_, height] : candidates) {
		plan.height = height;
		auto result = TestRailLayout(flags, plan);
		if (std::get<0>(result).Succeeded()) return result;
		if (!first_error.has_value()) first_error = std::move(result);
	}
	return *first_error;
}

/**
 * Build a complete rail station with junctions and signals from the layout library. The land is levelled where needed.
 * @param flags Operation to perform.
 * @param tile Northern tile of the layout.
 * @param railtype Type of rail to build.
 * @param type Kind of layout.
 * @param entry_side Side of the layout where the entry line comes in.
 * @param left_hand Whether trains keep left on double track.
 * @param platforms Number of platforms.
 * @param length Length of the platforms.
 * @param approach Length of the track outside of the junctions.
 * @param fast Whether a terminus has separate entry and exit tracks for each pair of platforms.
 * @param sigvar Variant of the signals.
 * @param station_to_join Station to join, or NEW_STATION.
 * @param adjacent Whether to allow stations directly adjacent to other stations.
 * @return The cost of this operation or an error, the money needed when there is not enough, and the tile causing an error.
 */
std::tuple<CommandCost, Money, TileIndex> CmdBuildRailLayout(DoCommandFlags flags, TileIndex tile, RailType railtype, RailLayoutType type, DiagDirection entry_side, bool left_hand, uint8_t platforms, uint8_t length, uint8_t approach, bool fast, SignalVariant sigvar, StationID station_to_join, bool adjacent)
{
	const RailLayoutParams params{type, entry_side, left_hand, platforms, length, approach, fast};
	if (!params.IsValid() || !ValParamRailType(railtype) || sigvar >= SignalVariant::End) return { CMD_ERROR, 0, INVALID_TILE };
	if (platforms > _settings_game.station.station_spread || length > _settings_game.station.station_spread) {
		return { CommandCost(STR_ERROR_STATION_TOO_SPREAD_OUT), 0, INVALID_TILE };
	}

	RailLayoutPlan plan{GenerateRailLayout(params), tile, railtype, DiagDirToAxis(entry_side), platforms, length, sigvar, station_to_join, adjacent, {}};
	if (!IsValidTile(tile) || TileAddWrap(tile, plan.layout.width - 1, plan.layout.height - 1) == INVALID_TILE) {
		return { CommandCost(STR_ERROR_TOO_CLOSE_TO_EDGE_OF_MAP), 0, INVALID_TILE };
	}

	const DoCommandFlags test_flags = DoCommandFlags{flags}.Reset(DoCommandFlag::Execute);
	for (const RailLayoutTile &lt : plan.layout.tiles) {
		TileIndex t = plan.GetTile(lt);
		CommandCost ret = CheckRailLayoutTile(test_flags, t);
		if (ret.Failed()) return { ret, 0, t };
		for (auto [dx, dy] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}}) {
			plan.corners[t + TileDiffXY(dx, dy)] = plan.layout.lowered.contains({lt.x + dx, lt.y + dy}) ? -1 : 0;
		}
	}

	/* This is a test, even when we are executing. */
	SetTownRatingTestMode(true);
	auto [estimate, err_tile] = FindRailLayoutHeight(test_flags, plan);
	SetTownRatingTestMode(false);
	if (estimate.Failed() || !flags.Test(DoCommandFlag::Execute)) return { estimate, 0, err_tile };

	/* Do not start on something that can't be finished. */
	if (estimate.GetCost() > GetAvailableMoneyForCommand()) return { CommandCost(ExpensesType::Construction), estimate.GetCost(), INVALID_TILE };

	/* From here nothing is expected to fail. If it does anyway, stop but still charge for what has been built. */
	flags.Reset(DoCommandFlag::NoWater);
	std::map<TileIndex, int> new_heights;
	CommandCost cost;
	std::tie(cost, err_tile) = plan.Terraform(flags, new_heights);
	if (cost.Failed()) return { cost, 0, err_tile };

	/* The town allowed the station, don't let it change its mind because of the trees that were just removed. */
	CommandCost ret = plan.BuildStation(DoCommandFlags{flags}.Set(DoCommandFlag::NoTestTownRating));
	if (ret.Failed()) return { cost, 0, INVALID_TILE };
	cost.AddCost(ret.GetCost());

	for (const RailLayoutTile &lt : plan.layout.tiles) {
		if (lt.platform) continue;

		TileIndex t = plan.GetTile(lt);
		if (IsValidDiagDirection(lt.tunnel)) {
			if (!plan.IsTunnelStart(lt)) continue;
			ret = Command<Commands::BuildTunnel>::Do(flags, t, TransportType::Rail, railtype, INVALID_ROADTYPE);
			if (ret.Failed()) return { cost, 0, t };
			cost.AddCost(ret.GetCost());
			continue;
		}
		for (Track track : lt.tracks) {
			ret = Command<Commands::BuildRail>::Do(flags, t, railtype, track, false);
			if (ret.Failed()) return { cost, 0, t };
			cost.AddCost(ret.GetCost());
		}
		if (IsValidTrackdir(lt.signal)) {
			ret = Command<Commands::BuildSignal>::Do(flags, t, TrackdirToTrack(lt.signal), lt.signal_type, sigvar, false, false, false,
					SignalType::Block, SignalType::Block, 0, SignalAlongTrackdir(lt.signal));
			if (ret.Failed()) return { cost, 0, t };
			cost.AddCost(ret.GetCost());
		}
	}

	return { cost, 0, INVALID_TILE };
}
