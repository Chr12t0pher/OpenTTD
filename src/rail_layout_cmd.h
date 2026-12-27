/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file rail_layout_cmd.h Command definitions for building rail station layouts. */

#ifndef RAIL_LAYOUT_CMD_H
#define RAIL_LAYOUT_CMD_H

#include "command_type.h"
#include "rail_layout.h"
#include "rail_type.h"
#include "signal_type.h"
#include "station_type.h"

std::tuple<CommandCost, Money, TileIndex> CmdBuildRailLayout(DoCommandFlags flags, TileIndex tile, RailType railtype, RailLayoutType type, DiagDirection entry_side, bool left_hand, uint8_t platforms, uint8_t length, uint8_t approach, bool fast, SignalVariant sigvar, StationID station_to_join, bool adjacent);

DEF_CMD_TRAIT(Commands::BuildRailLayout, CmdBuildRailLayout, CommandFlags({CommandFlag::Auto, CommandFlag::NoWater, CommandFlag::NoTest}), CommandType::LandscapeConstruction) // clearing costs and town ratings change once the land has been terraformed

void CcBuildRailLayout(Commands cmd, const CommandCost &result, Money, TileIndex err_tile);

#endif /* RAIL_LAYOUT_CMD_H */
