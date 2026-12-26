/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_score.cpp Test functionality from dispatch_score. */

#include "../stdafx.h"

#include "../3rdparty/catch2/catch.hpp"

#include "../dispatch_score.h"

#include "../safeguards.h"

static constexpr TimerGameTick::TickCounter DAY = Ticks::DAY_TICKS;

/**
 * Make a pickup that has been served before.
 * @param station The station number.
 * @param unclaimed The unclaimed cargo.
 * @param days Days since the last service.
 * @param distance Distance to the train.
 * @return The pickup.
 */
static DispatchCandidate MakePickup(uint16_t station, uint unclaimed, uint days, uint distance)
{
	return { .station = StationID{station}, .unclaimed = unclaimed, .age = days * DAY, .distance = distance };
}

TEST_CASE("DispatchScore - Worked example")
{
	const std::vector<DispatchCandidate> pickups = { MakePickup(1, 180, 10, 80), MakePickup(2, 60, 30, 20), MakePickup(3, 40, 20, 10) };

	auto choice = ChooseDispatchPickup(pickups, {}, 100);
	CHECK(choice.index == 1);
	CHECK(choice.score == 7250);
	CHECK(choice.reason == DispatchReasonType::Normal);
	CHECK(choice.unclaimed == 60);
	CHECK(choice.age == 30 * DAY);
	CHECK(choice.distance == 20);

	/* Without B, A is the only eligible one left and C must not influence it. */
	choice = ChooseDispatchPickup(std::vector{pickups[0], pickups[2]}, {}, 100);
	CHECK(choice.index == 0);
	CHECK(choice.score == 5800);
}

TEST_CASE("DispatchScore - Minimum load")
{
	CHECK(ChooseDispatchPickup(std::vector{MakePickup(1, 50, 0, 0)}, {}, 100).index == 0);
	CHECK_FALSE(ChooseDispatchPickup(std::vector{MakePickup(1, 49, 0, 0)}, {}, 100).index.has_value());

	/* Even with the lowest minimum load there must be something to pick up. */
	CHECK(ChooseDispatchPickup(std::vector{MakePickup(1, 1, 0, 0)}, { .min_load = 1 }, 100).index == 0);
	CHECK_FALSE(ChooseDispatchPickup(std::vector{MakePickup(1, 0, 0, 0)}, { .min_load = 1 }, 100).index.has_value());
}

TEST_CASE("DispatchScore - Overdue")
{
	std::vector<DispatchCandidate> pickups = { MakePickup(1, 100, 59, 1), MakePickup(2, 5, 60, 200) };
	pickups[0].priority = DispatchPriority::High;

	auto choice = ChooseDispatchPickup(pickups, {}, 100);
	CHECK(choice.index == 1);
	CHECK(choice.reason == DispatchReasonType::Overdue);

	/* Overdue service sends only one train. */
	pickups[1].assigned = 1;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 0);

	/* There is no point in going to an overdue pickup without cargo. */
	pickups[1].assigned = 0;
	pickups[1].unclaimed = 0;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 0);
}

TEST_CASE("DispatchScore - Bootstrap")
{
	std::vector<DispatchCandidate> pickups = { MakePickup(1, 500, 10, 1), MakePickup(2, 0, 0, 200) };
	pickups[1].ever_loaded = false;

	auto choice = ChooseDispatchPickup(pickups, {}, 100);
	CHECK(choice.index == 1);
	CHECK(choice.reason == DispatchReasonType::Bootstrap);

	/* Not again while a train is on its way. */
	pickups[1].assigned = 1;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 0);
	CHECK_FALSE(ChooseDispatchPickup(std::span(pickups).subspan(1), {}, 100).index.has_value());

	/* Overdue pickups go first. */
	pickups[1].assigned = 0;
	pickups[0].age = 60 * DAY;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 0);
}

TEST_CASE("DispatchScore - Maximum trains and unusable pickups")
{
	std::vector<DispatchCandidate> pickups = { MakePickup(1, 500, 10, 1), MakePickup(2, 60, 10, 100) };
	pickups[0].max_trains = 2;
	pickups[0].assigned = 1;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 0);
	pickups[0].assigned = 2;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 1);
	pickups[0].max_trains = 0;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 0);
	pickups[0].usable = false;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 1);
}

TEST_CASE("DispatchScore - Priority")
{
	std::vector<DispatchCandidate> pickups = { MakePickup(1, 100, 10, 10), MakePickup(2, 100, 10, 10) };
	pickups[1].priority = DispatchPriority::High;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 1);
	pickups[1].priority = DispatchPriority::Low;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 0);
}

TEST_CASE("DispatchScore - Ties")
{
	std::vector<DispatchCandidate> pickups = { MakePickup(7, 100, 10, 10), MakePickup(5, 100, 10, 10), MakePickup(6, 100, 10, 10) };
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 1);
	pickups[1].assigned = 2;
	pickups[2].assigned = 1;
	CHECK(ChooseDispatchPickup(pickups, {}, 100).index == 0);
}

TEST_CASE("DispatchScore - Extreme values")
{
	const DispatchPolicy no_weights{ .cargo_weight = 0, .waiting_weight = 0, .distance_weight = 0, .priority_weight = 0 };
	auto choice = ChooseDispatchPickup(std::vector{MakePickup(1, 100, 10, 0)}, no_weights, 100);
	CHECK(choice.index == 0);
	CHECK(choice.score == 0);

	DispatchCandidate huge{ .station = StationID{1}, .unclaimed = UINT_MAX, .age = UINT64_MAX, .distance = UINT_MAX };
	const DispatchPolicy full{ .min_load = 100, .cargo_weight = 100, .waiting_weight = 100, .distance_weight = 100, .priority_weight = 100 };
	choice = ChooseDispatchPickup(std::vector{huge}, full, UINT_MAX);
	CHECK(choice.index == 0);
	CHECK(choice.score == 10000);

	/* Not reachable via the settings, but it must not divide by zero either. */
	CHECK(ChooseDispatchPickup(std::vector{huge}, { .max_wait = 0 }, 1).index == 0);
}

TEST_CASE("DispatchScore - No job")
{
	const std::vector<DispatchCandidate> pickups = { MakePickup(1, 100, 100, 10) };
	for (auto choose : { ChooseDispatchPickup, ChooseDispatchStandby }) {
		auto choice = choose(pickups, {}, 0);
		CHECK_FALSE(choice.index.has_value());
		CHECK(choice.reason == DispatchReasonType::CannotCarry);

		choice = choose({}, {}, 100);
		CHECK_FALSE(choice.index.has_value());
		CHECK(choice.reason == DispatchReasonType::NoPickup);
	}
}

TEST_CASE("DispatchScore - Standby")
{
	std::vector<DispatchCandidate> pickups = { MakePickup(1, 40, 10, 10), MakePickup(2, 30, 10, 10), MakePickup(3, 0, 10, 10) };
	REQUIRE_FALSE(ChooseDispatchPickup(pickups, {}, 100).index.has_value());

	auto choice = ChooseDispatchStandby(pickups, {}, 100);
	CHECK(choice.index == 0);
	CHECK(choice.reason == DispatchReasonType::Standby);

	pickups[0].assigned = 1;
	CHECK(ChooseDispatchStandby(pickups, {}, 100).index == 1);
	pickups[1].free_platform = false;
	CHECK(ChooseDispatchStandby(pickups, {}, 100).index == 2);
	pickups[2].usable = false;
	CHECK_FALSE(ChooseDispatchStandby(pickups, {}, 100).index.has_value());
}
