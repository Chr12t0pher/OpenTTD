/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file speed_heatmap.cpp Recording of the speed of trains on each tile.
 *
 * The heatmap is purely informational. The game state must never depend on it,
 * as players can reset their own copy of it in a network game.
 */

#include "stdafx.h"
#include "speed_heatmap.h"
#include "bridge_map.h"
#include "company_func.h"
#include "linkgraph/linkgraph_gui.h"
#include "road_map.h"
#include "settings_type.h"
#include "station_map.h"
#include "train.h"
#include "tunnelbridge.h"
#include "tunnelbridge_map.h"
#include "viewport_func.h"

#include "safeguards.h"

/** Each new reading of a tile counts for one part in this many. */
static constexpr int SPEED_HEATMAP_SMOOTHING = 8;

/** Average speed on each tile, from 1 to #SPEED_HEATMAP_SCALE + 1. 0 means there is no data. */
static std::vector<uint16_t> _speed_heatmap;

/**
 * (Re)allocate the heatmap, without any data.
 * @param size Number of tiles of the map.
 */
void AllocateSpeedHeatmap(uint size)
{
	_speed_heatmap.assign(size, 0);
}

/**
 * Get the value of a tile as it is stored in savegames.
 * @param tile The tile.
 * @return The raw value.
 */
uint16_t GetSpeedHeatmapRawValue(TileIndex tile)
{
	return _speed_heatmap[tile.base()];
}

/**
 * Set the value of a tile as it is stored in savegames.
 * @param tile The tile.
 * @param value The raw value.
 */
void SetSpeedHeatmapRawValue(TileIndex tile, uint16_t value)
{
	_speed_heatmap[tile.base()] = value;
}

/**
 * Forget the speed on a tile, because its track is gone.
 * @param tile The tile.
 */
void ClearSpeedHeatmapTile(TileIndex tile)
{
	_speed_heatmap[tile.base()] = 0;
}

/**
 * Get the average speed of trains on a tile.
 * @param tile The tile.
 * @return Percentage of the maximum speed of the trains, or \c std::nullopt without data.
 */
std::optional<uint> GetSpeedHeatmapPercentage(TileIndex tile)
{
	uint value = _speed_heatmap[tile.base()];
	if (value == 0) return std::nullopt;
	return ((value - 1) * 100 + SPEED_HEATMAP_SCALE / 2) / SPEED_HEATMAP_SCALE;
}

/**
 * Get the colour band for a percentage.
 * @param percentage The percentage of the maximum speed.
 * @return The band, where 0 is the slowest.
 */
uint GetSpeedHeatmapBand(uint percentage)
{
	return std::min(percentage * SPEED_HEATMAP_BANDS / 100, SPEED_HEATMAP_BANDS - 1);
}

/**
 * Get the colour of a band, following the colour scheme chosen for the cargo flow.
 * @param band The band, where 0 is the slowest.
 * @return The colour.
 */
PixelColour GetSpeedHeatmapBandColour(uint band)
{
	const auto &colours = LinkGraphOverlay::LINK_COLOURS[_settings_client.gui.linkgraph_colours];
	return colours[std::size(colours) - 1 - band];
}

/**
 * Check whether a tile has track the local company may see the heatmap of.
 * @param tile The tile.
 * @return Whether the tile has track of the local company, or any track for spectators.
 */
static bool IsSpeedHeatmapTileVisible(TileIndex tile)
{
	switch (GetTileType(tile)) {
		case TileType::Railway: break;
		case TileType::Road: if (!IsLevelCrossing(tile)) return false; break;
		case TileType::Station: if (!HasStationRail(tile)) return false; break;
		case TileType::TunnelBridge: if (GetTunnelBridgeTransportType(tile) != TransportType::Rail) return false; break;
		default: return false;
	}
	return _local_company == COMPANY_SPECTATOR || IsTileOwner(tile, _local_company);
}

/**
 * Get the colour to show for a tile.
 * @param tile The tile.
 * @return The colour, or \c std::nullopt when there is nothing to show.
 */
std::optional<PixelColour> GetVisibleSpeedHeatmapColour(TileIndex tile)
{
	std::optional<uint> percentage = GetSpeedHeatmapPercentage(tile);
	if (!percentage.has_value() || !IsSpeedHeatmapTileVisible(tile)) return std::nullopt;
	return GetSpeedHeatmapBandColour(GetSpeedHeatmapBand(*percentage));
}

/**
 * Get the colour to show for the middle part of a bridge.
 * The speeds on it are recorded for the ends, so show the slowest of these.
 * @param head Either end of the bridge.
 * @return The colour, or \c std::nullopt when there is nothing to show.
 */
std::optional<PixelColour> GetVisibleBridgeSpeedHeatmapColour(TileIndex head)
{
	if (!IsSpeedHeatmapTileVisible(head)) return std::nullopt;

	std::optional<uint> percentage = GetSpeedHeatmapPercentage(head);
	std::optional<uint> other = GetSpeedHeatmapPercentage(GetOtherBridgeEnd(head));
	if (!percentage.has_value() || (other.has_value() && *other < *percentage)) percentage = other;
	if (!percentage.has_value()) return std::nullopt;
	return GetSpeedHeatmapBandColour(GetSpeedHeatmapBand(*percentage));
}

/** Forget the speeds on all tiles the local company can see the heatmap of. */
void ResetVisibleSpeedHeatmap()
{
	for (TileIndex tile{}; tile != Map::Size(); ++tile) {
		if (_speed_heatmap[tile.base()] != 0 && IsSpeedHeatmapTileVisible(tile)) ClearSpeedHeatmapTile(tile);
	}
}

/**
 * Add a reading to the moving average of a tile.
 * @param tile The tile.
 * @param reading The speed, from 0 to #SPEED_HEATMAP_SCALE.
 */
void AddSpeedHeatmapReading(TileIndex tile, uint16_t reading)
{
	std::optional<uint> old_percentage = GetSpeedHeatmapPercentage(tile);

	uint16_t &value = _speed_heatmap[tile.base()];
	int average = reading;
	if (value != 0) {
		int old_average = value - 1;
		average = old_average + (reading - old_average) / SPEED_HEATMAP_SMOOTHING;
	}
	value = static_cast<uint16_t>(average + 1);

	if (!IsSpeedHeatmapShown()) return;
	if (!old_percentage.has_value() || GetSpeedHeatmapBand(*old_percentage) != GetSpeedHeatmapBand(*GetSpeedHeatmapPercentage(tile))) {
		if (IsBridgeTile(tile)) {
			MarkBridgeDirty(tile);
		} else {
			MarkTileDirtyByTile(tile);
		}
	}
}

/**
 * Add the gathered readings of a train to the heatmap.
 * @param sample The readings, which are reset.
 */
static void CommitSample(SpeedHeatmapSample &sample)
{
	if (sample.ticks != 0) AddSpeedHeatmapReading(sample.tile, static_cast<uint16_t>(sample.total / sample.ticks));
	sample = {};
}

/**
 * Check whether the speed of a train says something about the track it is on.
 * @param consist The front engine of the train.
 * @param moving_front The vehicle leading the movement of the train.
 * @return \c false when the train is slow or stopped for another reason than the track or traffic.
 */
static bool IsTrainSpeedRelevant(const Train *consist, const Train *moving_front)
{
	if (consist->vehstatus.Any({VehState::Crashed, VehState::Stopped})) return false;
	if (consist->breakdown_ctr == 1) return false;
	if (moving_front->track == Track::Depot) return false;
	if (consist->current_order.IsType(OT_LOADING)) return false;
	if (IsRailStationTile(moving_front->tile) && consist->current_order.ShouldStopAtStation(consist, GetStationIndex(moving_front->tile))) return false;
	return consist->GetDisplayMaxSpeed() > 0;
}

/**
 * Record the current speed of a train for the tile it is on. To be called every tick.
 * @param consist The front engine of the train.
 */
void RecordTrainSpeed(Train *consist)
{
	SpeedHeatmapSample &sample = consist->speed_sample;
	const Train *moving_front = consist->GetMovingFront();

	if (!IsTrainSpeedRelevant(consist, moving_front)) {
		CommitSample(sample);
		return;
	}

	if (sample.tile != moving_front->tile) {
		CommitSample(sample);
		sample.tile = moving_front->tile;
	}

	uint max_speed = consist->GetDisplayMaxSpeed();
	sample.total += std::min<uint>(consist->cur_speed, max_speed) * SPEED_HEATMAP_SCALE / max_speed;
	sample.ticks++;

	/* Do not wait for the train to leave, so queues show up while they are there. */
	if (sample.ticks >= Ticks::DAY_TICKS) CommitSample(sample);
}
