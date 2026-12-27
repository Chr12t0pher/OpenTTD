/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_cmd.cpp Handling of the commands of dispatch pools. */

#include "stdafx.h"
#include "cargotype.h"
#include "command_func.h"
#include "company_func.h"
#include "depot_base.h"
#include "depot_map.h"
#include "dispatch_base.h"
#include "dispatch_cmd.h"
#include "dispatch_func.h"
#include "group.h"
#include "order_base.h"
#include "station_base.h"
#include "train.h"

#include "table/strings.h"

#include "safeguards.h"

/**
 * Get a pool, if the current company may change it.
 * @param pool_id The pool.
 * @return The pool, or \c nullptr.
 */
static DispatchPool *GetOwnPool(DispatchPoolID pool_id)
{
	DispatchPool *pool = DispatchPool::GetIfValid(pool_id);
	return pool == nullptr || pool->owner != _current_company ? nullptr : pool;
}

/**
 * Check whether a station can be used by a pool.
 * @param station The station.
 * @return Success, or why the station can not be used.
 */
static CommandCost CheckStation(StationID station)
{
	const Station *st = Station::GetIfValid(station);
	if (st == nullptr) return CMD_ERROR;

	CommandCost ret = CheckOwnership(st->owner);
	if (ret.Failed()) return ret;

	if (!st->facilities.Test(StationFacility::Train)) return CommandCost(STR_ERROR_DISPATCH_NO_RAIL_STATION);
	return CommandCost();
}

/**
 * Check that no other pool of the company collects the same cargo at a station.
 * @param pool The pool that wants to use the pickup.
 * @param station The station.
 * @param cargo The cargo.
 * @return Success or an error.
 */
static CommandCost CheckPickupUnique(const DispatchPool &pool, StationID station, CargoType cargo)
{
	if (!IsValidCargoType(cargo)) return CommandCost();
	for (const DispatchPool *other : DispatchPool::Iterate()) {
		if (other == &pool || other->owner != pool.owner || other->cargo != cargo) continue;
		if (other->GetPickup(station) != nullptr) return CommandCost(STR_ERROR_DISPATCH_PICKUP_IN_OTHER_POOL);
	}
	return CommandCost();
}

/**
 * Create a dispatch pool for a group of trains.
 * @param flags Type of operation.
 * @param group The group.
 * @return The cost of this operation or an error, and the new pool.
 */
std::tuple<CommandCost, DispatchPoolID> CmdCreateDispatchPool(DoCommandFlags flags, GroupID group)
{
	const Group *g = Group::GetIfValid(group);
	if (g == nullptr || g->owner != _current_company || g->vehicle_type != VehicleType::Train) return { CMD_ERROR, DispatchPoolID::Invalid() };
	if (DispatchPool::GetByGroup(group) != nullptr) return { CMD_ERROR, DispatchPoolID::Invalid() };
	if (!DispatchPool::CanAllocateItem()) return { CMD_ERROR, DispatchPoolID::Invalid() };

	if (!flags.Test(DoCommandFlag::Execute)) return { CommandCost(), DispatchPoolID::Invalid() };

	const DispatchPool *pool = DispatchPool::Create(_current_company, group);
	InvalidateDispatchPoolWindows(*pool);
	return { CommandCost(), pool->index };
}

/**
 * Delete a dispatch pool.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @return The cost of this operation or an error.
 */
CommandCost CmdDeleteDispatchPool(DoCommandFlags flags, DispatchPoolID pool_id)
{
	const DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr) return CMD_ERROR;

	if (flags.Test(DoCommandFlag::Execute)) DeleteDispatchPoolOfGroup(pool->group);
	return CommandCost();
}

/**
 * Switch a dispatch pool on or off.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @param enabled Whether to switch it on.
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetDispatchPoolEnabled(DoCommandFlags flags, DispatchPoolID pool_id, bool enabled)
{
	DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr) return CMD_ERROR;
	if (pool->enabled == enabled) return CommandCost();

	if (enabled) {
		if (!IsValidCargoType(pool->cargo) || !CargoSpec::Get(pool->cargo)->IsValid()) return CommandCost(STR_ERROR_DISPATCH_NO_CARGO);
		if (!Station::IsValidID(pool->dropoff)) return CommandCost(STR_ERROR_DISPATCH_NO_DROPOFF);
		if (pool->pickups.empty()) return CommandCost(STR_ERROR_DISPATCH_NO_PICKUPS);

		size_t count = 0;
		for (const Train *v : Train::Iterate()) {
			if (!v->IsFrontEngine() || v->group_id != pool->group || v->vehstatus.Test(VehState::Crashed)) continue;
			CommandCost ret = CheckTrainForDispatchPool(v, *pool);
			if (ret.Failed()) return ret;
			count++;
		}
		if (count > 0 && !OrderList::CanAllocateItem(count)) return CommandCost(STR_ERROR_NO_MORE_SPACE_FOR_ORDERS);
	}

	if (flags.Test(DoCommandFlag::Execute)) {
		if (enabled) {
			EnableDispatchPool(*pool);
		} else {
			DisableDispatchPool(*pool);
		}
	}
	return CommandCost();
}

/**
 * Get the values allowed for a setting of a dispatch pool.
 * @param setting The setting.
 * @return The lowest and highest value; times are in days.
 */
std::pair<uint16_t, uint16_t> GetDispatchSettingRange(DispatchSetting setting)
{
	switch (setting) {
		case DispatchSetting::MinLoad: return {1, 100};
		case DispatchSetting::MaxWait: return {1, 3650};
		case DispatchSetting::MaxLoadTime: return {1, 365};
		case DispatchSetting::DropoffAction: return {0, to_underlying(DispatchDropoffAction::End) - 1};
		case DispatchSetting::SpareAction: return {0, to_underlying(DispatchSpareAction::End) - 1};
		default: return {0, 100};
	}
}

/**
 * Change one of the settings of a dispatch pool.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @param setting The setting to change.
 * @param value The new value; times are in days.
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetDispatchPoolPolicy(DoCommandFlags flags, DispatchPoolID pool_id, DispatchSetting setting, uint16_t value)
{
	DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr) return CMD_ERROR;

	if (setting >= DispatchSetting::End) return CMD_ERROR;
	const auto [min, max] = GetDispatchSettingRange(setting);
	if (value < min || value > max) return CMD_ERROR;

	DispatchPolicy policy = pool->policy;
	switch (setting) {
		case DispatchSetting::MinLoad: policy.min_load = static_cast<uint8_t>(value); break;
		case DispatchSetting::MaxWait: policy.max_wait = uint64_t{value} * Ticks::DAY_TICKS; break;
		case DispatchSetting::MaxLoadTime: policy.max_load_time = uint64_t{value} * Ticks::DAY_TICKS; break;
		case DispatchSetting::CargoWeight: policy.cargo_weight = static_cast<uint8_t>(value); break;
		case DispatchSetting::WaitingWeight: policy.waiting_weight = static_cast<uint8_t>(value); break;
		case DispatchSetting::DistanceWeight: policy.distance_weight = static_cast<uint8_t>(value); break;
		case DispatchSetting::PriorityWeight: policy.priority_weight = static_cast<uint8_t>(value); break;
		case DispatchSetting::DropoffAction: policy.dropoff_action = static_cast<DispatchDropoffAction>(value); break;
		case DispatchSetting::SpareAction: policy.spare_action = static_cast<DispatchSpareAction>(value); break;
		default: return CMD_ERROR;
	}

	if (flags.Test(DoCommandFlag::Execute)) {
		pool->policy = policy;
		if (setting == DispatchSetting::DropoffAction) UpdateDispatchDropoff(*pool);
		InvalidateDispatchPoolWindows(*pool);
	}
	return CommandCost();
}

/**
 * Set the cargo of a dispatch pool.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @param cargo The cargo.
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetDispatchPoolCargo(DoCommandFlags flags, DispatchPoolID pool_id, CargoType cargo)
{
	DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr) return CMD_ERROR;
	if (cargo >= NUM_CARGO || !CargoSpec::Get(cargo)->IsValid()) return CMD_ERROR;
	if (pool->enabled) return CommandCost(STR_ERROR_DISPATCH_POOL_ENABLED);

	for (const DispatchPickup &pickup : pool->pickups) {
		CommandCost ret = CheckPickupUnique(*pool, pickup.station, cargo);
		if (ret.Failed()) return ret;
	}

	if (flags.Test(DoCommandFlag::Execute)) {
		pool->cargo = cargo;
		InvalidateDispatchPoolWindows(*pool);
	}
	return CommandCost();
}

/**
 * Set the drop-off of a dispatch pool.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @param station The station.
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetDispatchPoolDropoff(DoCommandFlags flags, DispatchPoolID pool_id, StationID station)
{
	DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr) return CMD_ERROR;

	CommandCost ret = CheckStation(station);
	if (ret.Failed()) return ret;
	if (pool->GetPickup(station) != nullptr) return CommandCost(STR_ERROR_DISPATCH_DROPOFF_IS_PICKUP);

	if (flags.Test(DoCommandFlag::Execute)) {
		pool->dropoff = station;
		UpdateDispatchDropoff(*pool);
		InvalidateDispatchPoolWindows(*pool);
	}
	return CommandCost();
}

/**
 * Set the depot in which idle trains of a dispatch pool wait.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @param depot The depot, or DepotID::Invalid() for the nearest one.
 * @return The cost of this operation or an error.
 */
CommandCost CmdSetDispatchPoolDepot(DoCommandFlags flags, DispatchPoolID pool_id, DepotID depot)
{
	DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr) return CMD_ERROR;

	if (depot != DepotID::Invalid()) {
		const Depot *d = Depot::GetIfValid(depot);
		if (d == nullptr || !IsRailDepotTile(d->xy)) return CMD_ERROR;
		CommandCost ret = CheckTileOwnership(d->xy);
		if (ret.Failed()) return ret;
	}

	if (flags.Test(DoCommandFlag::Execute)) {
		pool->idle_depot = depot;
		InvalidateDispatchPoolWindows(*pool);
	}
	return CommandCost();
}

/**
 * Add a pickup to a dispatch pool.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @param station The station.
 * @return The cost of this operation or an error.
 */
CommandCost CmdAddDispatchPickup(DoCommandFlags flags, DispatchPoolID pool_id, StationID station)
{
	DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr) return CMD_ERROR;

	CommandCost ret = CheckStation(station);
	if (ret.Failed()) return ret;
	if (station == pool->dropoff) return CommandCost(STR_ERROR_DISPATCH_DROPOFF_IS_PICKUP);
	if (pool->GetPickup(station) != nullptr) return CommandCost(STR_ERROR_DISPATCH_ALREADY_PICKUP);
	if (pool->pickups.size() >= MAX_DISPATCH_PICKUPS) return CommandCost(STR_ERROR_DISPATCH_TOO_MANY_PICKUPS);
	ret = CheckPickupUnique(*pool, station, pool->cargo);
	if (ret.Failed()) return ret;

	if (flags.Test(DoCommandFlag::Execute)) {
		pool->pickups.push_back({ .station = station, .last_service_tick = TimerGameTick::counter });
		InvalidateDispatchPoolWindows(*pool);
	}
	return CommandCost();
}

/**
 * Remove a pickup from a dispatch pool.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @param station The station.
 * @return The cost of this operation or an error.
 */
CommandCost CmdRemoveDispatchPickup(DoCommandFlags flags, DispatchPoolID pool_id, StationID station)
{
	DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr || pool->GetPickup(station) == nullptr) return CMD_ERROR;

	if (flags.Test(DoCommandFlag::Execute)) RemoveDispatchPickup(*pool, station);
	return CommandCost();
}

/**
 * Change the settings of a pickup.
 * @param flags Type of operation.
 * @param pool_id The pool.
 * @param station The station of the pickup.
 * @param priority The new priority.
 * @param max_trains The new maximum number of trains, 0 for no limit.
 * @return The cost of this operation or an error.
 */
CommandCost CmdModifyDispatchPickup(DoCommandFlags flags, DispatchPoolID pool_id, StationID station, DispatchPriority priority, uint16_t max_trains)
{
	DispatchPool *pool = GetOwnPool(pool_id);
	if (pool == nullptr || priority >= DispatchPriority::End) return CMD_ERROR;
	DispatchPickup *pickup = pool->GetPickup(station);
	if (pickup == nullptr) return CMD_ERROR;

	if (flags.Test(DoCommandFlag::Execute)) {
		pickup->priority = priority;
		pickup->max_trains = max_trains;
		InvalidateDispatchPoolWindows(*pool);
	}
	return CommandCost();
}
