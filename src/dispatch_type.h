/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_type.h Types related to dispatch pools. */

#ifndef DISPATCH_TYPE_H
#define DISPATCH_TYPE_H

#include "core/pool_type.hpp"
#include "station_type.h"
#include "timer/timer_game_tick.h"

using DispatchPoolID = PoolID<uint16_t, struct DispatchPoolIDTag, 64000, 0xFFFF>;
struct DispatchPool;

static constexpr size_t MAX_DISPATCH_PICKUPS = 64; ///< Maximum number of pickups in a single dispatch pool.

/** How strongly the player prefers a pickup over the others in its pool. */
enum class DispatchPriority : uint8_t {
	Low, ///< Serve other pickups first.
	Normal, ///< No preference.
	High, ///< Serve this pickup before others.
	End, ///< End marker.
};

/** How cargo is left at the drop-off. */
enum class DispatchDropoffAction : uint8_t {
	Transfer, ///< Transfer the cargo, for another vehicle to pick up.
	Unload, ///< Deliver the cargo when the station accepts it, leave it at the station otherwise.
	End, ///< End marker.
};

/** What trains do when no pickup is eligible. */
enum class DispatchSpareAction : uint8_t {
	Pickup, ///< Wait at a pickup.
	Depot, ///< Wait in a depot.
	End, ///< End marker.
};

/** Player-tunable rules by which a dispatch pool assigns its trains. */
struct DispatchPolicy {
	uint8_t min_load = 50; ///< Unclaimed cargo a pickup normally needs, as percentage of the capacity of the train, 1-100.
	uint8_t cargo_weight = 100; ///< Preference for pickups that would fill the train, 0-100.
	uint8_t waiting_weight = 50; ///< Preference for pickups that have waited longer, 0-100.
	uint8_t distance_weight = 50; ///< Preference for nearby pickups, 0-100.
	uint8_t priority_weight = 50; ///< Strength of the priority of the pickups, 0-100.
	TimerGameTick::TickCounter max_wait = 60 * Ticks::DAY_TICKS; ///< Ticks without service after which a pickup is overdue.
	TimerGameTick::TickCounter max_load_time = 20 * Ticks::DAY_TICKS; ///< Ticks after which a train leaves a pickup, whatever its load.
	DispatchDropoffAction dropoff_action = DispatchDropoffAction::Transfer; ///< How cargo is left at the drop-off.
	DispatchSpareAction spare_action = DispatchSpareAction::Pickup; ///< What trains do when no pickup is eligible.
};

/** The numeric settings of a pool that can be changed by the player. */
enum class DispatchSetting : uint8_t {
	MinLoad, ///< Minimum load in percent.
	MaxWait, ///< Maximum wait in days.
	MaxLoadTime, ///< Maximum loading time in days.
	CargoWeight, ///< Weight of the cargo.
	WaitingWeight, ///< Weight of the waiting time.
	DistanceWeight, ///< Weight of the distance.
	PriorityWeight, ///< Weight of the priority.
	DropoffAction, ///< A #DispatchDropoffAction.
	SpareAction, ///< A #DispatchSpareAction.
	End, ///< End marker.
};

/** Why the dispatcher made a decision. */
enum class DispatchReasonType : uint8_t {
	None, ///< No decision has been made yet.
	NoPickup, ///< No pickup was suitable.
	CannotCarry, ///< The train has no capacity for the cargo.
	MixedCargo, ///< The train can carry other cargoes as well.
	NoDepot, ///< No pickup was suitable, and no depot could be found to wait in.
	Normal, ///< The pickup had the best score.
	Overdue, ///< The pickup had not been served for too long.
	Bootstrap, ///< The pickup needs a first visit before it gets any cargo.
	Standby, ///< No pickup was eligible, the train waits at this one.
};

/** What a member of a dispatch pool is doing. */
enum class DispatchPhase : uint8_t {
	None, ///< Not in a dispatch pool.
	Idle, ///< No job.
	ToPickup, ///< Travelling to a pickup.
	Loading, ///< Loading at a pickup.
	ToDropoff, ///< Travelling to, or unloading at the drop-off.
};

/** A pickup that a train could not reach. */
struct DispatchUnreachable {
	StationID station = StationID::Invalid(); ///< The pickup.
	TimerGameTick::TickCounter until = 0; ///< Do not send the train there before this tick.
};

/** State of a member of a dispatch pool, stored on its front vehicle. */
struct DispatchJob {
	DispatchPoolID pool = DispatchPoolID::Invalid(); ///< Enabled pool that controls this train.
	DispatchPhase phase = DispatchPhase::None; ///< What the train is doing.
	StationID pickup = StationID::Invalid(); ///< Pickup of the current job.
	bool standby = false; ///< Sent to wait, not because the pickup was eligible.
	bool halted = false; ///< Stopped in a depot by the dispatcher, not by the player.
	bool hold = false; ///< Kept at its station, as there is nowhere to go.
	TimerGameTick::TickCounter load_start_tick = 0; ///< When loading at the pickup started.
	TimerGameTick::TickCounter lost_since_tick = 0; ///< Since when the train is known to be lost, or 0 when it is not.
	DispatchReasonType reason = DispatchReasonType::None; ///< Why the last decision was made.
	uint32_t reason_unclaimed = 0; ///< Unclaimed cargo at the time of the decision.
	uint32_t reason_distance = 0; ///< Distance to the pickup at the time of the decision.
	TimerGameTick::TickCounter reason_age = 0; ///< Ticks since the last service of the pickup at the time of the decision.
	std::vector<DispatchUnreachable> unreachable{}; ///< Pickups that this train should avoid.

	/**
	 * Is the train controlled by a dispatch pool?
	 * @return \c true iff it is.
	 */
	bool IsMember() const { return this->pool != DispatchPoolID::Invalid(); }
};

#endif /* DISPATCH_TYPE_H */
