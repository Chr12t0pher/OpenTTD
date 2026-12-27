/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file speed_heatmap.h Functions related to the heatmap of the speed of trains on each tile. */

#ifndef SPEED_HEATMAP_H
#define SPEED_HEATMAP_H

#include "gfx_type.h"
#include "tile_type.h"

struct Train;

static constexpr uint SPEED_HEATMAP_BANDS = 10; ///< Number of colour bands, each covering an equal range of percentages.
static constexpr uint16_t SPEED_HEATMAP_SCALE = UINT16_MAX - 1; ///< Recorded value of a train going at its maximum speed.

/** Speed readings of a train that have not been added to the heatmap yet. */
struct SpeedHeatmapSample {
	TileIndex tile = INVALID_TILE; ///< Tile the readings are for.
	uint32_t total = 0; ///< Sum of the readings, each from 0 to #SPEED_HEATMAP_SCALE.
	uint8_t ticks = 0; ///< Number of readings.
};

void AllocateSpeedHeatmap(uint size);
void ClearSpeedHeatmapTile(TileIndex tile);
void ResetVisibleSpeedHeatmap();

uint16_t GetSpeedHeatmapRawValue(TileIndex tile);
void SetSpeedHeatmapRawValue(TileIndex tile, uint16_t value);

void AddSpeedHeatmapReading(TileIndex tile, uint16_t reading);
void RecordTrainSpeed(Train *consist);

std::optional<uint> GetSpeedHeatmapPercentage(TileIndex tile);
uint GetSpeedHeatmapBand(uint percentage);
PixelColour GetSpeedHeatmapBandColour(uint band);
std::optional<PixelColour> GetVisibleSpeedHeatmapColour(TileIndex tile);
std::optional<PixelColour> GetVisibleBridgeSpeedHeatmapColour(TileIndex head);

bool IsSpeedHeatmapShown();
void ShowSpeedHeatmapWindow();

#endif /* SPEED_HEATMAP_H */
