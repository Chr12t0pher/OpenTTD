/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file dispatch_score.cpp Choice of the next pickup for a train in a dispatch pool.
 *
 * The result is part of the simulation, so it must be the same on all clients of a network game.
 * Everything here depends on nothing but the parameters, and uses integer arithmetic only.
 */

#include "stdafx.h"
#include "dispatch_score.h"

#include "safeguards.h"

/**
 * Check whether a pickup can be given to the train at all.
 * @param candidate The pickup.
 * @return \c true iff the pickup is usable and has room for another train.
 */
static bool CanAssign(const DispatchCandidate &candidate)
{
	return candidate.usable && (candidate.max_trains == 0 || candidate.assigned < candidate.max_trains);
}

/**
 * Determine the highest tier for which a pickup is eligible.
 * @param candidate The pickup.
 * @param policy The policy of the pool.
 * @param capacity Capacity of the train for the cargo of the pool.
 * @return Overdue, Bootstrap or Normal; or NoPickup when the pickup is not eligible.
 */
static DispatchReasonType GetTier(const DispatchCandidate &candidate, const DispatchPolicy &policy, uint capacity)
{
	if (!CanAssign(candidate)) return DispatchReasonType::NoPickup;

	if (candidate.assigned == 0) {
		if (candidate.age >= policy.max_wait && candidate.unclaimed > 0) return DispatchReasonType::Overdue;
		if (!candidate.ever_loaded) return DispatchReasonType::Bootstrap;
	}

	if (candidate.unclaimed > 0 && uint64_t{candidate.unclaimed} * 100 >= uint64_t{policy.min_load} * capacity) return DispatchReasonType::Normal;
	return DispatchReasonType::NoPickup;
}

/**
 * Calculate how desirable a pickup is.
 * @param candidate The pickup.
 * @param policy The policy of the pool.
 * @param capacity Capacity of the train for the cargo of the pool, not 0.
 * @param max_distance Greatest distance among the pickups being compared.
 * @return The score, higher is better.
 */
static int64_t GetScore(const DispatchCandidate &candidate, const DispatchPolicy &policy, uint capacity, uint max_distance)
{
	const uint64_t max_wait = std::max<uint64_t>(1, policy.max_wait);

	/* These are all percentages, so the weighted sum is far from overflowing. */
	const int64_t cargo = uint64_t{std::min(candidate.unclaimed, capacity)} * 100 / capacity;
	const int64_t waiting = std::min<uint64_t>(candidate.age, max_wait) * 100 / max_wait;
	const int64_t distance = uint64_t{candidate.distance} * 100 / std::max(1U, max_distance);
	const int64_t priority = (static_cast<int64_t>(candidate.priority) - static_cast<int64_t>(DispatchPriority::Normal)) * 100;

	return cargo * policy.cargo_weight + waiting * policy.waiting_weight + priority * policy.priority_weight - distance * policy.distance_weight;
}

/**
 * Choose the best pickup from those that pass a filter.
 * @param candidates The pickups of the pool.
 * @param policy The policy of the pool.
 * @param capacity Capacity of the train for the cargo of the pool, not 0.
 * @param reason The reason to report when a pickup is chosen.
 * @param filter Function returning whether a pickup takes part in the comparison.
 * @return The choice, without index when no pickup passes the filter.
 */
template <typename Tfilter>
static DispatchChoice ChooseBest(std::span<const DispatchCandidate> candidates, const DispatchPolicy &policy, uint capacity, DispatchReasonType reason, Tfilter filter)
{
	uint max_distance = 0;
	for (const DispatchCandidate &candidate : candidates) {
		if (filter(candidate)) max_distance = std::max(max_distance, candidate.distance);
	}

	DispatchChoice best{};
	for (size_t i = 0; i < candidates.size(); i++) {
		const DispatchCandidate &candidate = candidates[i];
		if (!filter(candidate)) continue;

		const int64_t score = GetScore(candidate, policy, capacity, max_distance);
		if (best.index.has_value()) {
			const DispatchCandidate &other = candidates[*best.index];
			/* Highest score first, then fewest assigned trains, then lowest station. */
			if (std::tuple(-score, candidate.assigned, candidate.station.base()) >= std::tuple(-best.score, other.assigned, other.station.base())) continue;
		}

		best = {
			.index = i,
			.reason = reason,
			.score = score,
			.unclaimed = candidate.unclaimed,
			.age = candidate.age,
			.distance = candidate.distance,
		};
	}
	return best;
}

/**
 * Choose the pickup a train should serve next.
 * @param candidates The pickups of the pool.
 * @param policy The policy of the pool.
 * @param capacity Capacity of the train for the cargo of the pool.
 * @return The choice, without index when no pickup is eligible.
 */
DispatchChoice ChooseDispatchPickup(std::span<const DispatchCandidate> candidates, const DispatchPolicy &policy, uint capacity)
{
	if (capacity == 0) return { .reason = DispatchReasonType::CannotCarry };

	/* The first tier with any eligible pickup wins, regardless of the scores in the tiers after it. */
	for (DispatchReasonType tier : { DispatchReasonType::Overdue, DispatchReasonType::Bootstrap, DispatchReasonType::Normal }) {
		DispatchChoice choice = ChooseBest(candidates, policy, capacity, tier, [&](const DispatchCandidate &candidate) {
			return GetTier(candidate, policy, capacity) == tier;
		});
		if (choice.index.has_value()) return choice;
	}
	return {};
}

/**
 * Choose the pickup at which a train should wait when no pickup is eligible.
 * @param candidates The pickups of the pool.
 * @param policy The policy of the pool.
 * @param capacity Capacity of the train for the cargo of the pool.
 * @return The choice, without index when there is no pickup to wait at.
 */
DispatchChoice ChooseDispatchStandby(std::span<const DispatchCandidate> candidates, const DispatchPolicy &policy, uint capacity)
{
	if (capacity == 0) return { .reason = DispatchReasonType::CannotCarry };

	return ChooseBest(candidates, policy, capacity, DispatchReasonType::Standby, [](const DispatchCandidate &candidate) {
		return CanAssign(candidate) && candidate.assigned == 0 && candidate.free_platform;
	});
}
