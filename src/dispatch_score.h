/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_score.h Choice of the next pickup for a train in a dispatch pool. */

#ifndef DISPATCH_SCORE_H
#define DISPATCH_SCORE_H

#include "dispatch_type.h"
#include "station_type.h"

/** Everything the dispatcher needs to know about a pickup to consider it for one train. */
struct DispatchCandidate {
	StationID station = StationID::Invalid(); ///< Station of the pickup.
	DispatchPriority priority = DispatchPriority::Normal; ///< Priority set by the player.
	uint16_t max_trains = 0; ///< Maximum number of trains assigned at once, 0 for no limit.
	uint assigned = 0; ///< Number of members travelling to or loading at the pickup.
	uint unclaimed = 0; ///< Cargo at the station that is not claimed by any member.
	TimerGameTick::TickCounter age = 0; ///< Ticks since the pickup was last served.
	uint distance = 0; ///< Distance from the train to the station.
	bool usable = true; ///< The pickup is valid, reachable and not excluded for this train.
	bool ever_loaded = true; ///< Some vehicle has tried to load the cargo at this station.
	bool free_platform = true; ///< At least one platform has no reserved tiles. Only relevant for standby.
};

/** Why the dispatcher made a decision. */
enum class DispatchReasonType : uint8_t {
	NoPickup, ///< No pickup was suitable.
	CannotCarry, ///< The train has no capacity for the cargo.
	Normal, ///< The pickup had the best score.
	Overdue, ///< The pickup had not been served for too long.
	Bootstrap, ///< The pickup needs a first visit before it gets any cargo.
	Standby, ///< No pickup was eligible, the train waits at this one.
};

/** Outcome of a decision, including the figures it was based on. */
struct DispatchChoice {
	std::optional<size_t> index; ///< Index of the chosen candidate, or \c std::nullopt when there is no job.
	DispatchReasonType reason = DispatchReasonType::NoPickup; ///< Why this choice was made.
	int64_t score = 0; ///< Score of the chosen candidate.
	uint unclaimed = 0; ///< Unclaimed cargo at the chosen candidate.
	TimerGameTick::TickCounter age = 0; ///< Ticks since the chosen candidate was last served.
	uint distance = 0; ///< Distance to the chosen candidate.
};

DispatchChoice ChooseDispatchPickup(std::span<const DispatchCandidate> candidates, const DispatchPolicy &policy, uint capacity);
DispatchChoice ChooseDispatchStandby(std::span<const DispatchCandidate> candidates, const DispatchPolicy &policy, uint capacity);

#endif /* DISPATCH_SCORE_H */
