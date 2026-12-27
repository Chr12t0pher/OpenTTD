/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_cmd.h Command definitions related to dispatch pools. */

#ifndef DISPATCH_CMD_H
#define DISPATCH_CMD_H

#include "cargo_type.h"
#include "command_type.h"
#include "depot_type.h"
#include "dispatch_type.h"
#include "group_type.h"

std::tuple<CommandCost, DispatchPoolID> CmdCreateDispatchPool(DoCommandFlags flags, GroupID group);
CommandCost CmdDeleteDispatchPool(DoCommandFlags flags, DispatchPoolID pool_id);
CommandCost CmdSetDispatchPoolEnabled(DoCommandFlags flags, DispatchPoolID pool_id, bool enabled);
CommandCost CmdSetDispatchPoolPolicy(DoCommandFlags flags, DispatchPoolID pool_id, DispatchSetting setting, uint16_t value);
CommandCost CmdSetDispatchPoolCargo(DoCommandFlags flags, DispatchPoolID pool_id, CargoType cargo);
CommandCost CmdSetDispatchPoolDropoff(DoCommandFlags flags, DispatchPoolID pool_id, StationID station);
CommandCost CmdSetDispatchPoolDepot(DoCommandFlags flags, DispatchPoolID pool_id, DepotID depot);
CommandCost CmdAddDispatchPickup(DoCommandFlags flags, DispatchPoolID pool_id, StationID station);
CommandCost CmdRemoveDispatchPickup(DoCommandFlags flags, DispatchPoolID pool_id, StationID station);
CommandCost CmdModifyDispatchPickup(DoCommandFlags flags, DispatchPoolID pool_id, StationID station, DispatchPriority priority, uint16_t max_trains);

DEF_CMD_TRAIT(Commands::CreateDispatchPool, CmdCreateDispatchPool, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::DeleteDispatchPool, CmdDeleteDispatchPool, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::SetDispatchPoolEnabled, CmdSetDispatchPoolEnabled, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::SetDispatchPoolPolicy, CmdSetDispatchPoolPolicy, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::SetDispatchPoolCargo, CmdSetDispatchPoolCargo, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::SetDispatchPoolDropoff, CmdSetDispatchPoolDropoff, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::SetDispatchPoolDepot, CmdSetDispatchPoolDepot, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::AddDispatchPickup, CmdAddDispatchPickup, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::RemoveDispatchPickup, CmdRemoveDispatchPickup, {}, CommandType::RouteManagement)
DEF_CMD_TRAIT(Commands::ModifyDispatchPickup, CmdModifyDispatchPickup, {}, CommandType::RouteManagement)

#endif /* DISPATCH_CMD_H */
