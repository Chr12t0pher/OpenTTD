/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_type.h Types related to dispatch pools. */

#ifndef DISPATCH_TYPE_H
#define DISPATCH_TYPE_H

#include "timer/timer_game_tick.h"

/** How strongly the player prefers a pickup over the others in its pool. */
enum class DispatchPriority : uint8_t {
	Low, ///< Serve other pickups first.
	Normal, ///< No preference.
	High, ///< Serve this pickup before others.
};

/** Player-tunable rules by which a dispatch pool assigns its trains. */
struct DispatchPolicy {
	uint8_t min_load = 50; ///< Unclaimed cargo a pickup normally needs, as percentage of the capacity of the train.
	uint8_t cargo_weight = 100; ///< Preference for pickups that would fill the train, 0-100.
	uint8_t waiting_weight = 50; ///< Preference for pickups that have waited longer, 0-100.
	uint8_t distance_weight = 50; ///< Preference for nearby pickups, 0-100.
	uint8_t priority_weight = 50; ///< Strength of the priority of the pickups, 0-100.
	TimerGameTick::TickCounter max_wait = 60 * Ticks::DAY_TICKS; ///< Ticks without service after which a pickup is overdue.
};

#endif /* DISPATCH_TYPE_H */
