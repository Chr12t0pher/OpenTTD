/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file speed_heatmap.cpp Test the recording of the speed of trains on each tile. */

#include "../stdafx.h"

#include "../3rdparty/catch2/catch.hpp"

#include "../map_func.h"
#include "../speed_heatmap.h"

#include "../safeguards.h"

TEST_CASE("SpeedHeatmap - averaging")
{
	Map::Allocate(64, 64);
	const TileIndex tile = TileXY(10, 10);

	CHECK_FALSE(GetSpeedHeatmapPercentage(tile).has_value());

	/* The first reading is used as is, also when it is 0. */
	AddSpeedHeatmapReading(tile, 0);
	CHECK(GetSpeedHeatmapPercentage(tile) == 0u);

	/* Later readings count for one eighth. */
	AddSpeedHeatmapReading(tile, SPEED_HEATMAP_SCALE);
	CHECK(GetSpeedHeatmapPercentage(tile) == 12u);

	/* Old readings fade out completely, in both directions. */
	for (int i = 0; i < 200; ++i) AddSpeedHeatmapReading(tile, SPEED_HEATMAP_SCALE);
	CHECK(GetSpeedHeatmapPercentage(tile) == 100u);
	for (int i = 0; i < 200; ++i) AddSpeedHeatmapReading(tile, 0);
	CHECK(GetSpeedHeatmapPercentage(tile) == 0u);

	CHECK_FALSE(GetSpeedHeatmapPercentage(TileXY(11, 10)).has_value());
}

TEST_CASE("SpeedHeatmap - clearing")
{
	Map::Allocate(64, 64);
	const TileIndex tile = TileXY(10, 10);

	AddSpeedHeatmapReading(tile, SPEED_HEATMAP_SCALE / 2);
	CHECK(GetSpeedHeatmapPercentage(tile) == 50u);
	ClearSpeedHeatmapTile(tile);
	CHECK_FALSE(GetSpeedHeatmapPercentage(tile).has_value());

	AddSpeedHeatmapReading(tile, SPEED_HEATMAP_SCALE);
	CHECK(GetSpeedHeatmapPercentage(tile) == 100u);
	Map::Allocate(64, 64);
	CHECK_FALSE(GetSpeedHeatmapPercentage(tile).has_value());
}

TEST_CASE("SpeedHeatmap - bands")
{
	CHECK(GetSpeedHeatmapBand(0) == 0);
	CHECK(GetSpeedHeatmapBand(9) == 0);
	CHECK(GetSpeedHeatmapBand(10) == 1);
	CHECK(GetSpeedHeatmapBand(99) == SPEED_HEATMAP_BANDS - 1);
	CHECK(GetSpeedHeatmapBand(100) == SPEED_HEATMAP_BANDS - 1);
}
