/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file rail_layout.h Library of parameterised rail station layouts. */

#ifndef RAIL_LAYOUT_H
#define RAIL_LAYOUT_H

#include "direction_type.h"
#include "signal_type.h"
#include "tilearea_type.h"
#include "track_type.h"

/** The kinds of station layouts in the library. */
enum class RailLayoutType : uint8_t {
	Terminus, ///< Dead-end platforms; trains enter and leave on the same side.
	RoRo, ///< Roll-on/roll-off; trains enter on one side and leave on the other.
	Through, ///< Two-way main line, with separate platforms for each direction.
	End, ///< End marker.
};

/** All parameters that define a layout. */
struct RailLayoutParams {
	RailLayoutType type = RailLayoutType::Terminus; ///< Kind of station.
	DiagDirection entry_side = DiagDirection::NE; ///< Side of the layout where the entry line comes in.
	bool left_hand = false; ///< Whether trains keep left on double track, instead of right.
	uint8_t platforms = 2; ///< Number of platforms.
	uint8_t length = 5; ///< Length of the platforms in tiles.
	uint8_t approach = 5; ///< Length in tiles of the plain track between the junctions and the outside world.
	bool fast = false; ///< Only for a terminus: give each pair of platforms its own entry and exit track, crossing with tunnels.

	bool IsValid() const;
	bool IsFastTerminus() const;
};

/** What to build on a single tile of the layout. */
struct RailLayoutTile {
	uint16_t x; ///< X offset from the northern tile of the layout.
	uint16_t y; ///< Y offset from the northern tile of the layout.
	TrackBits tracks{}; ///< Tracks to build; for platforms the track along the platform.
	bool platform = false; ///< Whether this tile is part of a platform.
	Trackdir signal = Trackdir::Invalid; ///< Direction of travel the signal applies to, or \c Trackdir::Invalid without signal.
	SignalType signal_type = SignalType::Path; ///< Type of the signal, if there is one.
	DiagDirection tunnel = DiagDirection::Invalid; ///< For a tunnel entrance the direction into the tunnel, otherwise \c DiagDirection::Invalid.
};

/** A complete layout, relative to its northern tile. */
struct RailLayout {
	uint16_t width = 0; ///< Size along the X axis.
	uint16_t height = 0; ///< Size along the Y axis.
	uint16_t platform_x = 0; ///< X offset of the northern platform tile.
	uint16_t platform_y = 0; ///< Y offset of the northern platform tile.
	std::set<std::pair<uint16_t, uint16_t>> lowered; ///< Tile corners (X and Y offset) that are one level lower than the rest of the layout.
	std::vector<RailLayoutTile> tiles; ///< All tiles that are used; tiles that are not in here are left alone.
};

RailLayout GenerateRailLayout(const RailLayoutParams &params);

#endif /* RAIL_LAYOUT_H */
