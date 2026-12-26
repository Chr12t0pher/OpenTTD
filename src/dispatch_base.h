/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_base.h Base class for dispatch pools. */

#ifndef DISPATCH_BASE_H
#define DISPATCH_BASE_H

#include "dispatch_type.h"
#include "cargo_type.h"
#include "company_type.h"
#include "core/flatset_type.hpp"
#include "depot_type.h"
#include "group_type.h"
#include "vehicle_type.h"

using DispatchPoolPool = Pool<DispatchPool, DispatchPoolID, 16>;
extern DispatchPoolPool _dispatch_pool_pool;

/** A station where the members of a pool collect cargo. */
struct DispatchPickup {
	StationID station = StationID::Invalid(); ///< The station.
	DispatchPriority priority = DispatchPriority::Normal; ///< Priority set by the player.
	uint16_t max_trains = 0; ///< Maximum number of trains assigned at once, 0 for no limit.
	TimerGameTick::TickCounter last_service_tick = 0; ///< When a member last finished loading, or the pickup was added.
};

/** Dispatcher configuration attached to one vehicle group. */
struct DispatchPool : DispatchPoolPool::PoolItem<&_dispatch_pool_pool> {
	Owner owner = INVALID_OWNER; ///< Owner of the pool.
	GroupID group = GroupID::Invalid(); ///< Group of which the trains are members.
	CargoType cargo = INVALID_CARGO; ///< Cargo that is collected.
	StationID dropoff = StationID::Invalid(); ///< Where the cargo is brought.
	DepotID idle_depot = DepotID::Invalid(); ///< Where idle trains wait, invalid for the nearest depot.
	bool enabled = false; ///< Whether the pool controls the trains in the group.
	DispatchPolicy policy{}; ///< Rules set by the player.
	std::vector<DispatchPickup> pickups{}; ///< The pickups.

	FlatSet<VehicleID> members; ///< NOSAVE: front vehicles controlled by this pool.

	/**
	 * Create a pool.
	 * @param index Index of the pool.
	 * @param owner Owner of the pool.
	 * @param group Group the pool belongs to.
	 */
	DispatchPool(DispatchPoolID index, Owner owner = INVALID_OWNER, GroupID group = GroupID::Invalid()) :
		DispatchPoolPool::PoolItem<&_dispatch_pool_pool>(index), owner(owner), group(group) {}

	/**
	 * Find a pickup by its station.
	 * @param station The station.
	 * @return The pickup, or \c nullptr when the station is not a pickup of this pool.
	 */
	DispatchPickup *GetPickup(StationID station)
	{
		auto it = std::ranges::find(this->pickups, station, &DispatchPickup::station);
		return it == std::end(this->pickups) ? nullptr : &*it;
	}

	/** @copydoc GetPickup */
	const DispatchPickup *GetPickup(StationID station) const { return const_cast<DispatchPool *>(this)->GetPickup(station); }

	static DispatchPool *GetByGroup(GroupID group);
};

#endif /* DISPATCH_BASE_H */
