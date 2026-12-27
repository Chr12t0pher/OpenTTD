/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file dispatch.cpp Assignment of jobs to the trains in dispatch pools.
 *
 * Each member of an enabled pool has a private list of two orders: the pickup (or a depot to wait
 * in) followed by the drop-off. Dispatching a train means rewriting the first order.
 *
 * Everything in this file is part of the simulation, and has to give the same result on all
 * clients of a network game.
 */

#include "stdafx.h"
#include "command_func.h"
#include "company_func.h"
#include "core/backup_type.hpp"
#include "core/pool_func.hpp"
#include "debug.h"
#include "depot_base.h"
#include "dispatch_base.h"
#include "dispatch_func.h"
#include "dispatch_score.h"
#include "news_func.h"
#include "order_func.h"
#include "station_base.h"
#include "station_map.h"
#include "strings_func.h"
#include "train.h"
#include "vehicle_cmd.h"
#include "vehicle_gui.h"
#include "window_func.h"

#include "table/strings.h"

#include "safeguards.h"

DispatchPoolPool _dispatch_pool_pool("DispatchPool");
INSTANTIATE_POOL_METHODS(DispatchPool)

static constexpr VehicleOrderID ORDER_PICKUP = 0; ///< Index of the order to go to the pickup, or to the depot.
static constexpr VehicleOrderID ORDER_DROPOFF = 1; ///< Index of the order to go to the drop-off.

static constexpr TimerGameTick::TickCounter LOST_TIME = 30 * Ticks::DAY_TICKS; ///< How long a train has to be lost before giving up on a pickup.
static constexpr TimerGameTick::TickCounter UNREACHABLE_TIME = 90 * Ticks::DAY_TICKS; ///< How long to avoid a pickup that could not be reached.

static bool _dispatch_suspended = false; ///< Whether changes to trains are to be ignored. @see DispatchSuspender

DispatchSuspender::DispatchSuspender() : old(_dispatch_suspended)
{
	_dispatch_suspended = true;
}

DispatchSuspender::~DispatchSuspender()
{
	_dispatch_suspended = this->old;
}

/** What the members of a pool have claimed, by index of the pickup. */
using DispatchClaims = std::vector<DispatchPickupStatus>;

/** Relevant cargo on a train. */
struct DispatchLoad {
	uint capacity = 0; ///< Capacity for the cargo of the pool.
	uint stored = 0; ///< Cargo that is really on board.
	uint reserved = 0; ///< Cargo that is still at the station, but does not count as available there.
};

/**
 * Get the pool of a group.
 * @param group The group.
 * @return The pool, or \c nullptr when the group has none.
 */
/* static */ DispatchPool *DispatchPool::GetByGroup(GroupID group)
{
	for (DispatchPool *pool : DispatchPool::Iterate()) {
		if (pool->group == group) return pool;
	}
	return nullptr;
}

/**
 * Update the windows that show something about a pool.
 * @param pool The pool.
 */
void InvalidateDispatchPoolWindows(const DispatchPool &pool)
{
	InvalidateWindowData(WindowClass::DispatchPool, pool.group);
}

/**
 * Get the capacity and load of a train.
 * @param v The train.
 * @param cargo The cargo to look for.
 * @return The capacity and load for that cargo.
 */
static DispatchLoad GetLoad(const Train *v, CargoType cargo)
{
	DispatchLoad load{};
	for (const Vehicle *u = v; u != nullptr; u = u->Next()) {
		if (u->cargo_type != cargo) continue;
		load.capacity += u->cargo_cap;
		load.stored += u->cargo.StoredCount();
		load.reserved += u->cargo.ReservedCount();
	}
	return load;
}

/**
 * Check whether a train can be a member of a pool. A train that cannot carry anything is allowed,
 * as the player might still be adding wagons.
 * @param v The train.
 * @param pool The pool.
 * @return Success, or the reason why the train is not suitable.
 */
CommandCost CheckTrainForDispatchPool(const Train *v, const DispatchPool &pool)
{
	for (const Vehicle *u = v; u != nullptr; u = u->Next()) {
		if (u->cargo_type == pool.cargo) continue;
		if (u->cargo.StoredCount() > 0) return CommandCost(STR_ERROR_DISPATCH_OTHER_CARGO_ON_BOARD);
		if (u->cargo_cap > 0) return CommandCost(STR_ERROR_DISPATCH_MIXED_CARGO);
	}
	return CommandCost();
}

/**
 * Get the pool controlling a train.
 * @param v The train, which must be a member.
 * @return The pool.
 */
static DispatchPool *GetPool(const Train *v)
{
	return DispatchPool::Get(v->dispatch.pool);
}

/**
 * Check whether a vehicle is controlled by a dispatch pool.
 * @param v The vehicle.
 * @return \c true iff it is.
 */
bool IsDispatchMember(const Vehicle *v)
{
	return v->type == VehicleType::Train && Train::From(v)->dispatch.IsMember();
}

/**
 * Determine how much cargo is claimed at each pickup of a pool, and by how many trains.
 * @param pool The pool.
 * @return Status by index of the pickup.
 */
static DispatchClaims GetClaims(const DispatchPool &pool)
{
	DispatchClaims claims(pool.pickups.size());
	for (VehicleID id : pool.members) {
		const Train *v = Train::Get(id);
		const DispatchJob &job = v->dispatch;
		if (job.phase != DispatchPhase::ToPickup && job.phase != DispatchPhase::Loading) continue;

		const DispatchPickup *pickup = pool.GetPickup(job.pickup);
		if (pickup == nullptr) continue;

		/* Cargo reserved for this train is not available at the station anymore, so it counts as loaded. */
		const DispatchLoad load = GetLoad(v, pool.cargo);
		DispatchPickupStatus &status = claims[pickup - pool.pickups.data()];
		status.claimed += load.capacity - std::min(load.capacity, load.stored + load.reserved);
		status.assigned++;
	}
	return claims;
}

/**
 * Get the current state of all pickups of a pool.
 * @param pool The pool.
 * @return Status by index of the pickup.
 */
std::vector<DispatchPickupStatus> GetDispatchPickupStatus(const DispatchPool &pool)
{
	DispatchClaims claims = GetClaims(pool);
	for (size_t i = 0; i < claims.size(); i++) {
		const StationID station = pool.pickups[i].station;
		if (IsValidCargoType(pool.cargo)) claims[i].waiting = Station::Get(station)->goods[pool.cargo].AvailableCount();
		claims[i].unreachable = std::ranges::any_of(pool.members, [station](VehicleID id) {
			return std::ranges::any_of(Train::Get(id)->dispatch.unreachable, [station](const DispatchUnreachable &mark) {
				return mark.station == station && mark.until > TimerGameTick::counter;
			});
		});
	}
	return claims;
}

/**
 * Check whether a station has a platform without any reserved tile.
 * @param st The station.
 * @return \c true iff there is such a platform.
 */
static bool HasFreePlatform(const Station *st)
{
	for (TileIndex tile : st->train_station) {
		if (!st->TileBelongsToRailStation(tile) || IsStationTileBlocked(tile)) continue;

		/* Only look at the first tile of each platform. */
		const TileIndexDiff delta = TileOffsByAxis(GetRailStationAxis(tile));
		if (IsCompatibleTrainStationTile(tile - delta, tile)) continue;

		bool free = true;
		for (TileIndex t = tile; free && IsCompatibleTrainStationTile(t, tile); t += delta) free = !HasStationReservation(t);
		if (free) return true;
	}
	return false;
}

/**
 * Describe the pickups of a pool as seen by a single train.
 * @param pool The pool.
 * @param v The train.
 * @param claims The current claims.
 * @param exclude Pickup the train must not go to, or StationID::Invalid().
 * @return The candidates, in the order of the pickups.
 */
static std::vector<DispatchCandidate> GetCandidates(const DispatchPool &pool, const Train *v, const DispatchClaims &claims, StationID exclude)
{
	const TileIndex tile = v->GetMovingFront()->tile;

	std::vector<DispatchCandidate> candidates;
	candidates.reserve(pool.pickups.size());
	for (size_t i = 0; i < pool.pickups.size(); i++) {
		const DispatchPickup &pickup = pool.pickups[i];
		const Station *st = Station::Get(pickup.station);
		const GoodsEntry &ge = st->goods[pool.cargo];
		const uint available = ge.AvailableCount();

		candidates.push_back({
			.station = pickup.station,
			.priority = pickup.priority,
			.max_trains = pickup.max_trains,
			.assigned = claims[i].assigned,
			.unclaimed = available - std::min(available, claims[i].claimed),
			.age = TimerGameTick::counter - pickup.last_service_tick,
			.distance = DistanceManhattan(tile, st->xy),
			.usable = pickup.station != exclude && st->facilities.Test(StationFacility::Train) &&
					std::ranges::find(v->dispatch.unreachable, pickup.station, &DispatchUnreachable::station) == std::end(v->dispatch.unreachable),
			.ever_loaded = ge.HasVehicleEverTriedLoading(),
		});
	}
	return candidates;
}

/**
 * Make the order to load at a pickup.
 * @param station The pickup.
 * @return The order.
 */
static Order MakePickupOrder(StationID station)
{
	Order order;
	order.MakeGoToStation(station);
	order.SetNonStopType(OrderNonStopFlag::NonStop);
	order.SetStopLocation(OrderStopLocation::FarEnd);
	order.SetLoadType(OrderLoadType::FullLoad);
	order.SetUnloadType(OrderUnloadType::NoUnload);
	return order;
}

/**
 * Make the order to unload at the drop-off.
 * @param pool The pool.
 * @return The order.
 */
static Order MakeDropoffOrder(const DispatchPool &pool)
{
	Order order;
	order.MakeGoToStation(pool.dropoff);
	order.SetNonStopType(OrderNonStopFlag::NonStop);
	order.SetStopLocation(OrderStopLocation::FarEnd);
	order.SetLoadType(OrderLoadType::NoLoad);
	/* "Unload" delivers when the cargo is accepted, and never leaves any of it on board. */
	order.SetUnloadType(pool.policy.dropoff_action == DispatchDropoffAction::Transfer ? OrderUnloadType::Transfer : OrderUnloadType::Unload);
	return order;
}

/**
 * Make the order to wait in a depot.
 * @param depot The depot, or DepotID::Invalid() for the nearest one.
 * @return The order.
 */
static Order MakeDepotOrder(DepotID depot)
{
	OrderDepotActionFlags action = OrderDepotActionFlag::Halt;
	if (depot == DepotID::Invalid()) action.Set(OrderDepotActionFlag::NearestDepot);

	Order order;
	order.MakeGoToDepot(depot, OrderDepotTypeFlag::PartOfOrders, OrderNonStopFlag::NonStop, action);
	return order;
}

/**
 * Replace an order of a member by another one.
 * @param v The train.
 * @param index Index of the order to replace.
 * @param order The new order.
 */
static void ReplaceOrder(Train *v, VehicleOrderID index, const Order &order)
{
	Order &old = *v->GetOrder(index);
	/* The travel and waiting times that were measured for the old order are part of cached totals. */
	v->orders->UpdateTimetableDuration(order.GetTimetabledWait() + order.GetTimetabledTravel() - old.GetTimetabledWait() - old.GetTimetabledTravel());
	v->orders->UpdateTotalDuration(order.GetWaitTime() + order.GetTravelTime() - old.GetWaitTime() - old.GetTravelTime());
	old = order;
}

/**
 * Give a train the two orders of a member, and make one of them the current one.
 * @param pool The pool.
 * @param v The train.
 * @param first The order to put before the one for the drop-off.
 * @param current Index of the order to execute.
 */
static void SetOrders(const DispatchPool &pool, Train *v, const Order &first, VehicleOrderID current)
{
	if (v->orders == nullptr || v->IsOrderListShared() || v->GetNumOrders() != 2) {
		DeleteVehicleOrders(v);
		/* This only happens when joining a pool, where it has been checked already. */
		[[maybe_unused]] const bool can_allocate = OrderList::CanAllocateItem();
		assert(can_allocate);
		v->orders = OrderList::Create(std::vector<Order>{first, MakeDropoffOrder(pool)}, v);
		InvalidateVehicleOrder(v, VIWD_REMOVE_ALL_ORDERS);
	} else {
		ReplaceOrder(v, ORDER_PICKUP, first);
		ReplaceOrder(v, ORDER_DROPOFF, MakeDropoffOrder(pool));
		InvalidateVehicleOrder(v, VIWD_MODIFY_ORDERS);
	}
	v->cur_implicit_order_index = v->cur_real_order_index = current;
}

/**
 * Start a train that is stopped in a depot.
 * @param v The train.
 * @return Whether the train has been started.
 */
static bool StartTrain(Train *v)
{
	/* Use the command, as NewGRFs can refuse to start a train. */
	AutoRestoreBackup cur_company(_current_company, v->owner);
	DispatchSuspender suspender;
	if (Command<Commands::StartStopVehicle>::Do(DoCommandFlag::Execute, v->index, false).Failed()) return false;
	v->dispatch.halted = false;
	return true;
}

/**
 * Send a train to a depot, as there is no job for it.
 * @param pool The pool.
 * @param v The train.
 * @param reason Why there is no job.
 * @return \c false when the train is in a station and has to stay there, as there is no depot.
 */
static bool SetIdle(const DispatchPool &pool, Train *v, DispatchReasonType reason)
{
	DispatchJob &job = v->dispatch;
	const bool was_idle = job.phase == DispatchPhase::Idle;
	job.phase = DispatchPhase::Idle;
	job.pickup = StationID::Invalid();
	job.standby = false;
	job.reason = reason;
	job.reason_unclaimed = 0;
	job.reason_age = 0;
	job.reason_distance = 0;

	if (v->IsChainInDepot()) {
		if (!v->vehstatus.Test(VehState::Stopped)) {
			v->vehstatus.Set(VehState::Stopped);
			job.halted = true;
			SetWindowDirty(WindowClass::VehicleDepot, v->tile);
			InvalidateWindowData(WindowClass::VehicleView, v->index);
		}
		SetOrders(pool, v, MakeDepotOrder(DepotID::Invalid()), ORDER_PICKUP);
		return true;
	}

	/* Do not disturb a train that is on its way. */
	const Order *order = v->GetOrder(ORDER_PICKUP);
	if (was_idle && !job.hold && order != nullptr && order->IsType(OT_GOTO_DEPOT) && v->cur_real_order_index == ORDER_PICKUP) return true;

	DepotID depot = pool.idle_depot;
	if (depot == DepotID::Invalid() && !v->FindClosestDepot().found) {
		job.reason = DispatchReasonType::NoDepot;
		if (v->current_order.IsType(OT_LOADING)) return false;
		/* On open track all we can do is to keep moving. Without depot this leads to the drop-off. */
	}
	job.lost_since_tick = 0;
	SetOrders(pool, v, MakeDepotOrder(depot), ORDER_PICKUP);
	return true;
}

/**
 * Give a train something to do. Must not be called for trains stopped by the player.
 * @param pool The pool of the train.
 * @param v The train.
 * @param[in,out] claims The current claims, updated for the choice made.
 * @param exclude Pickup the train must not go to, or StationID::Invalid().
 * @param[in,out] hopeless_capacity Lowered to the capacity of the train when no train of at least that capacity can get a job with these claims.
 * @return \c false when the train is in a station and has to stay there.
 */
static bool AssignJob(const DispatchPool &pool, Train *v, DispatchClaims &claims, StationID exclude = StationID::Invalid(), uint *hopeless_capacity = nullptr)
{
	DispatchJob &job = v->dispatch;
	std::erase_if(job.unreachable, [](const DispatchUnreachable &mark) { return mark.until <= TimerGameTick::counter; });

	if (CheckTrainForDispatchPool(v, pool).Failed()) return SetIdle(pool, v, DispatchReasonType::MixedCargo);

	const DispatchLoad load = GetLoad(v, pool.cargo);
	if (load.stored > 0) {
		/* Get rid of the cargo first. */
		job.phase = DispatchPhase::ToDropoff;
		job.pickup = StationID::Invalid();
		job.standby = false;
		job.reason = DispatchReasonType::None;
		SetOrders(pool, v, MakeDepotOrder(DepotID::Invalid()), ORDER_DROPOFF);
		if (job.halted) StartTrain(v);
		return true;
	}

	std::vector<DispatchCandidate> candidates = GetCandidates(pool, v, claims, exclude);
	DispatchChoice choice = ChooseDispatchPickup(candidates, pool.policy, load.capacity);
	if (choice.reason == DispatchReasonType::NoPickup && pool.policy.spare_action == DispatchSpareAction::Pickup) {
		for (DispatchCandidate &candidate : candidates) {
			candidate.free_platform = candidate.usable && candidate.assigned == 0 && HasFreePlatform(Station::Get(candidate.station));
		}
		choice = ChooseDispatchStandby(candidates, pool.policy, load.capacity);
	}
	if (!choice.index.has_value()) {
		if (hopeless_capacity != nullptr && choice.reason == DispatchReasonType::NoPickup && exclude == StationID::Invalid() && job.unreachable.empty()) {
			*hopeless_capacity = std::min(*hopeless_capacity, load.capacity);
		}
		return SetIdle(pool, v, choice.reason);
	}

	/* When it can't be started it can't do the job either. */
	if (job.halted && !StartTrain(v)) return SetIdle(pool, v, job.reason);

	job.phase = DispatchPhase::ToPickup;
	job.pickup = candidates[*choice.index].station;
	job.standby = choice.reason == DispatchReasonType::Standby;
	job.lost_since_tick = 0;
	job.reason = choice.reason;
	job.reason_unclaimed = choice.unclaimed;
	job.reason_age = choice.age;
	job.reason_distance = choice.distance;
	SetOrders(pool, v, MakePickupOrder(job.pickup), ORDER_PICKUP);

	claims[*choice.index].assigned++;
	claims[*choice.index].claimed += load.capacity;

	SetWindowDirty(WindowClass::VehicleView, v->index);
	return true;
}

/**
 * Take the job of a train away, without giving it a new one.
 * @param pool The pool.
 * @param v The train.
 */
static void CancelJob(const DispatchPool &pool, Train *v)
{
	DispatchJob &job = v->dispatch;
	if (v->current_order.IsType(OT_LOADING)) v->LeaveStation();

	const bool loaded = GetLoad(v, pool.cargo).stored > 0;
	job.phase = loaded ? DispatchPhase::ToDropoff : DispatchPhase::Idle;
	job.pickup = StationID::Invalid();
	job.standby = false;
	job.hold = false;
	job.lost_since_tick = 0;
	job.reason = DispatchReasonType::None;
	SetOrders(pool, v, MakeDepotOrder(DepotID::Invalid()), loaded ? ORDER_DROPOFF : ORDER_PICKUP);
}

/**
 * Check whether a train is stopped by the player.
 * @param v The train.
 * @return \c true iff the train is stopped, but not by the dispatcher.
 */
static bool IsStoppedByPlayer(const Train *v)
{
	return v->vehstatus.Test(VehState::Stopped) && !v->dispatch.halted;
}

/**
 * Make a train a member of an enabled pool.
 * @param pool The pool.
 * @param v The train.
 */
static void JoinPool(DispatchPool &pool, Train *v)
{
	/* Without private orders it can't be controlled. This is as good as impossible. */
	if (!OrderList::CanAllocateItem()) return;

	/* The current orders are about to vanish, so stop acting on them. */
	if (v->current_order.IsType(OT_LOADING)) v->LeaveStation();
	DeleteVehicleOrders(v);

	v->dispatch = {};
	v->dispatch.pool = pool.index;
	pool.members.insert(v->index);
	CancelJob(pool, v);

	if (v->dispatch.phase == DispatchPhase::Idle && !IsStoppedByPlayer(v)) {
		DispatchClaims claims = GetClaims(pool);
		AssignJob(pool, v, claims);
	}
	InvalidateDispatchPoolWindows(pool);
}

/**
 * Forget that a train is a member of a pool. Its orders are kept, as normal orders.
 * @param v The train.
 */
void RemoveDispatchMember(Train *v)
{
	if (!v->dispatch.IsMember()) return;

	DispatchPool *pool = GetPool(v);
	pool->members.erase(v->index);
	v->dispatch = {};
	InvalidateDispatchPoolWindows(*pool);
	InvalidateWindowData(WindowClass::VehicleView, v->index);
	InvalidateWindowData(WindowClass::VehicleOrders, v->index);
}

/**
 * Release a train from its pool, such that it can continue on its own.
 * @param v The train.
 */
static void LeavePool(Train *v)
{
	if (v->dispatch.halted && v->IsFrontEngine()) StartTrain(v);
	RemoveDispatchMember(v);
}

/**
 * Make sure a train is a member of the pool of its group, and of no other. To be called whenever
 * the group of a train might have changed.
 * @param v First vehicle of the train.
 */
void UpdateDispatchMembership(Train *v)
{
	if (_dispatch_suspended) return;

	for (Train *u = v->Next(); u != nullptr; u = u->Next()) RemoveDispatchMember(u);

	DispatchPool *pool = nullptr;
	if (v->IsFrontEngine() && !v->vehstatus.Test(VehState::Crashed)) {
		pool = DispatchPool::GetByGroup(v->group_id);
		if (pool != nullptr && !pool->enabled) pool = nullptr;
	}

	if (v->dispatch.IsMember()) {
		if (pool != nullptr && v->dispatch.pool == pool->index) return;
		LeavePool(v);
	}
	if (pool != nullptr) JoinPool(*pool, v);
}

/**
 * Let another train continue with the job of a train.
 * @param from The train that currently has the job.
 * @param to The train that takes over, including the orders.
 */
void MoveDispatchJob(Train *from, Train *to)
{
	if (from == to || !from->dispatch.IsMember()) return;

	RemoveDispatchMember(to);
	DispatchPool *pool = GetPool(from);
	to->dispatch = std::move(from->dispatch);
	from->dispatch = {};
	pool->members.erase(from->index);
	pool->members.insert(to->index);
	InvalidateDispatchPoolWindows(*pool);
}

/**
 * Let a pool take control over the trains in its group.
 * @param pool The pool.
 */
void EnableDispatchPool(DispatchPool &pool)
{
	pool.enabled = true;
	for (Train *v : Train::Iterate()) {
		if (v->IsFrontEngine() && v->group_id == pool.group) UpdateDispatchMembership(v);
	}
	InvalidateDispatchPoolWindows(pool);
}

/**
 * Let go of all trains of a pool.
 * @param pool The pool.
 */
void DisableDispatchPool(DispatchPool &pool)
{
	pool.enabled = false;
	const FlatSet<VehicleID> members = pool.members;
	for (VehicleID id : members) LeavePool(Train::Get(id));
	InvalidateDispatchPoolWindows(pool);
}

/**
 * Remove a pickup from a pool, and take the jobs to go there away.
 * @param pool The pool.
 * @param station The station of the pickup.
 * @return The trains that need a new job.
 */
static std::vector<Train *> ErasePickup(DispatchPool &pool, StationID station)
{
	std::erase_if(pool.pickups, [station](const DispatchPickup &pickup) { return pickup.station == station; });

	std::vector<Train *> idle;
	for (VehicleID id : pool.members) {
		Train *v = Train::Get(id);
		std::erase_if(v->dispatch.unreachable, [station](const DispatchUnreachable &mark) { return mark.station == station; });
		if (v->dispatch.pickup != station) continue;
		CancelJob(pool, v);
		if (v->dispatch.phase == DispatchPhase::Idle) idle.push_back(v);
	}
	InvalidateDispatchPoolWindows(pool);
	return idle;
}

/**
 * Remove a pickup from a pool, and give the trains that were going there something else to do.
 * @param pool The pool.
 * @param station The station of the pickup.
 */
void RemoveDispatchPickup(DispatchPool &pool, StationID station)
{
	const std::vector<Train *> idle = ErasePickup(pool, station);
	DispatchClaims claims = GetClaims(pool);
	for (Train *v : idle) {
		if (!IsStoppedByPlayer(v)) AssignJob(pool, v, claims);
	}
}

/**
 * Update the orders of all members after a change to the drop-off.
 * @param pool The pool.
 */
void UpdateDispatchDropoff(DispatchPool &pool)
{
	for (VehicleID id : pool.members) {
		Train *v = Train::Get(id);
		ReplaceOrder(v, ORDER_DROPOFF, MakeDropoffOrder(pool));
		InvalidateVehicleOrder(v, VIWD_MODIFY_ORDERS);
	}
}

/**
 * Switch a pool off as it lost its drop-off, and tell the player.
 * @param pool The pool.
 */
static void DisableWithoutDropoff(DispatchPool &pool)
{
	pool.dropoff = StationID::Invalid();
	if (pool.enabled) {
		DisableDispatchPool(pool);
		if (pool.owner == _local_company) {
			AddNewsItem(GetEncodedString(STR_NEWS_DISPATCH_POOL_DISABLED, pool.group), NewsType::Advice, NewsStyle::Small, NewsFlag::InColour);
		}
	}
	InvalidateDispatchPoolWindows(pool);
}

/**
 * Forget about a station that is being removed. The trains get a new job during the next run of
 * their pool, as the map might be in an inconsistent state right now.
 * @param station The station.
 */
void DispatchStationRemoved(StationID station)
{
	for (DispatchPool *pool : DispatchPool::Iterate()) {
		if (pool->dropoff == station) DisableWithoutDropoff(*pool);
		if (pool->GetPickup(station) != nullptr) ErasePickup(*pool, station);
	}
}

/**
 * Forget about a depot that is being removed.
 * @param depot The depot.
 */
void DispatchDepotRemoved(DepotID depot)
{
	for (DispatchPool *pool : DispatchPool::Iterate()) {
		if (pool->idle_depot == depot) {
			pool->idle_depot = DepotID::Invalid();
			InvalidateDispatchPoolWindows(*pool);
		}
		/* The setting may have been changed since a train was sent to the depot. */
		for (VehicleID id : pool->members) {
			Train *v = Train::Get(id);
			const Order *order = v->GetOrder(ORDER_PICKUP);
			if (order->IsType(OT_GOTO_DEPOT) && order->GetDestination() == depot) ReplaceOrder(v, ORDER_PICKUP, MakeDepotOrder(DepotID::Invalid()));
		}
	}
}

/**
 * Delete the pool of a group, if there is one.
 * @param group The group.
 */
void DeleteDispatchPoolOfGroup(GroupID group)
{
	DispatchPool *pool = DispatchPool::GetByGroup(group);
	if (pool == nullptr) return;

	DisableDispatchPool(*pool);
	delete pool;
	InvalidateWindowData(WindowClass::DispatchPool, group);
}

/**
 * Delete all pools of a company.
 * @param company The company.
 */
void DeleteDispatchPoolsOfCompany(CompanyID company)
{
	for (DispatchPool *pool : DispatchPool::Iterate()) {
		if (pool->owner == company) DeleteDispatchPoolOfGroup(pool->group);
	}
}

/**
 * Handle a train that arrived at a station and is going to load or unload.
 * @param v The vehicle.
 */
void DispatchTrainArrived(Vehicle *v)
{
	if (!IsDispatchMember(v)) return;

	/* The player can send a loading train away, in which case it comes back to continue. */
	DispatchJob &job = Train::From(v)->dispatch;
	if (job.phase != DispatchPhase::ToPickup && job.phase != DispatchPhase::Loading) return;
	if (job.pickup != v->last_station_visited) return;

	job.phase = DispatchPhase::Loading;
	job.load_start_tick = TimerGameTick::counter;
	job.lost_since_tick = 0;
}

/**
 * Handle a train that has finished (un)loading. This must be called before Vehicle::LeaveStation(),
 * because the links to the next stations are determined there.
 * @param v The vehicle.
 * @return Whether the vehicle may leave.
 */
bool MayDispatchTrainLeaveStation(Vehicle *v)
{
	if (!IsDispatchMember(v)) return true;

	Train *t = Train::From(v);
	DispatchJob &job = t->dispatch;
	/* The periodic run of the pool releases the train. */
	if (job.hold) return false;

	DispatchPool &pool = *GetPool(t);
	StationID exclude = StationID::Invalid();
	switch (job.phase) {
		case DispatchPhase::Loading: {
			if (DispatchPickup *pickup = pool.GetPickup(job.pickup); pickup != nullptr) pickup->last_service_tick = TimerGameTick::counter;
			if (GetLoad(t, pool.cargo).stored > 0) {
				job.phase = DispatchPhase::ToDropoff;
				return true;
			}
			/* It leaves empty. Choose again, but do not return right away. */
			exclude = job.pickup;
			job.phase = DispatchPhase::Idle;
			t->current_order.SetLoadType(OrderLoadType::NoLoad);
			break;
		}

		case DispatchPhase::ToDropoff:
			/* The drop-off has been changed, so this is the wrong station. */
			if (t->last_station_visited != pool.dropoff) return true;
			break;

		default: return true;
	}

	DispatchClaims claims = GetClaims(pool);
	job.hold = !AssignJob(pool, t, claims, exclude);
	return !job.hold;
}

/**
 * Check whether a vehicle is loading according to the rules of a dispatch pool.
 * @param v The vehicle.
 * @return \c true iff it is.
 */
bool IsDispatchTrainLoading(const Vehicle *v)
{
	return IsDispatchMember(v) && Train::From(v)->dispatch.phase == DispatchPhase::Loading;
}

/**
 * Check whether a train has been loading for as long as it may.
 * @param v The vehicle, for which IsDispatchTrainLoading() holds.
 * @return \c true iff the train should leave.
 */
bool IsDispatchLoadingTimeUp(const Vehicle *v)
{
	const Train *t = Train::From(v);
	return TimerGameTick::counter - t->dispatch.load_start_tick >= GetPool(t)->policy.max_load_time;
}

/**
 * Check whether a train that could not load anything just now may leave.
 * @param v The vehicle, for which IsDispatchTrainLoading() holds.
 * @param reservation_left Whether there is still cargo reserved for the train.
 * @return \c true iff the train is finished.
 */
bool IsDispatchLoadingFinished(const Vehicle *v, bool reservation_left)
{
	if (IsDispatchLoadingTimeUp(v)) return true;

	const Train *t = Train::From(v);
	const DispatchPool &pool = *GetPool(t);
	const DispatchLoad load = GetLoad(t, pool.cargo);
	if (load.stored >= load.capacity) return true;
	return !reservation_left && uint64_t{load.stored} * 100 >= uint64_t{pool.policy.min_load} * load.capacity;
}

/**
 * Check whether a vehicle that enters a depot, to stop there, was told so by the dispatcher.
 * @param v The vehicle.
 * @return \c true iff the vehicle is halted by the dispatcher.
 */
bool IsHaltedByDispatcher(Vehicle *v)
{
	if (!IsDispatchMember(v)) return false;

	DispatchJob &job = Train::From(v)->dispatch;
	/* Orders by the player are not in the list. */
	if (job.phase != DispatchPhase::Idle || !v->current_order.GetDepotOrderType().Test(OrderDepotTypeFlag::PartOfOrders)) return false;

	job.halted = true;
	return true;
}

/**
 * Handle a vehicle that has been started or stopped by the player.
 * @param v The vehicle.
 */
void DispatchTrainStartStop(Vehicle *v)
{
	if (_dispatch_suspended || !IsDispatchMember(v)) return;

	Train *t = Train::From(v);
	t->dispatch.halted = false;
	if (t->dispatch.phase != DispatchPhase::Idle || t->dispatch.hold || t->vehstatus.Test(VehState::Stopped)) return;

	const DispatchPool &pool = *GetPool(t);
	DispatchClaims claims = GetClaims(pool);
	AssignJob(pool, t, claims);
}

/**
 * Check whether the player may change the orders of a vehicle.
 * @param v The vehicle.
 * @return Success, or an error when the vehicle is controlled by a dispatch pool.
 */
CommandCost CheckDispatchOrderChange(const Vehicle *v)
{
	if (_dispatch_suspended || !IsDispatchMember(v)) return CommandCost();
	return CommandCost(STR_ERROR_DISPATCH_CONTROLS_TRAIN);
}

/**
 * Check whether a vehicle may be added to a group.
 * @param v The vehicle.
 * @param group The group.
 * @return Success, or an error when the group has a dispatch pool that can not use the vehicle.
 */
CommandCost CheckDispatchGroupChange(const Vehicle *v, GroupID group)
{
	if (_dispatch_suspended || v->type != VehicleType::Train || v->group_id == group) return CommandCost();
	if (v->vehstatus.Test(VehState::Crashed)) return CommandCost();

	const DispatchPool *pool = DispatchPool::GetByGroup(group);
	if (pool == nullptr || !pool->enabled) return CommandCost();

	CommandCost ret = CheckTrainForDispatchPool(Train::From(v), *pool);
	if (ret.Failed()) return ret;
	if (!OrderList::CanAllocateItem()) return CommandCost(STR_ERROR_NO_MORE_SPACE_FOR_ORDERS);
	return CommandCost();
}

/**
 * Keep track of how long a member is lost, and stop trying to reach its destination after a while.
 * @param pool The pool.
 * @param v The train.
 */
static void CheckLostTrain(const DispatchPool &pool, Train *v)
{
	DispatchJob &job = v->dispatch;
	if (!v->vehicle_flags.Test(VehicleFlag::PathfinderLost) || (job.phase != DispatchPhase::ToPickup && job.phase != DispatchPhase::Idle)) {
		job.lost_since_tick = 0;
		return;
	}
	if (job.lost_since_tick == 0) {
		job.lost_since_tick = TimerGameTick::counter;
		return;
	}
	if (TimerGameTick::counter - job.lost_since_tick < LOST_TIME) return;

	if (job.phase == DispatchPhase::ToPickup) {
		job.unreachable.push_back({ .station = job.pickup, .until = TimerGameTick::counter + UNREACHABLE_TIME });
		CancelJob(pool, v);
	} else if (v->GetOrder(ORDER_PICKUP)->IsType(OT_GOTO_DEPOT)) {
		/* The depot chosen by the player can't be reached. */
		ReplaceOrder(v, ORDER_PICKUP, MakeDepotOrder(DepotID::Invalid()));
		job.lost_since_tick = 0;
	}
}

/**
 * Check whether looking for a job for a train would not change anything. With many trains waiting
 * in depots, looking at all pickups for each of them would take too long.
 * @param pool The pool.
 * @param v The train, without a job.
 * @param hopeless_capacity Capacity from which on trains can't get a job.
 * @return \c true iff the train is waiting in a depot, and has to continue doing so.
 */
static bool IsWaitingInVain(const DispatchPool &pool, const Train *v, uint hopeless_capacity)
{
	if (!v->dispatch.halted || v->dispatch.reason != DispatchReasonType::NoPickup) return false;

	const DispatchLoad load = GetLoad(v, pool.cargo);
	return load.stored == 0 && load.capacity >= hopeless_capacity && CheckTrainForDispatchPool(v, pool).Succeeded();
}

/**
 * Do the periodic work for a pool: verify its stations and look for jobs for idle trains.
 * @param pool The pool.
 */
static void RunDispatchPool(DispatchPool &pool)
{
	/* Stations can lose their platforms without being removed. */
	if (!Station::Get(pool.dropoff)->facilities.Test(StationFacility::Train)) {
		DisableWithoutDropoff(pool);
		return;
	}
	std::vector<StationID> unusable;
	for (const DispatchPickup &pickup : pool.pickups) {
		if (!Station::Get(pickup.station)->facilities.Test(StationFacility::Train)) unusable.push_back(pickup.station);
	}
	for (StationID station : unusable) ErasePickup(pool, station);

	for (VehicleID id : pool.members) {
		Train *v = Train::Get(id);
		const DispatchPhase phase = v->dispatch.phase;
		if (IsStoppedByPlayer(v) && v->IsChainInDepot()) {
			/* Someone else has to do the job. */
			if (phase == DispatchPhase::ToPickup || phase == DispatchPhase::Loading) CancelJob(pool, v);
			continue;
		}
		CheckLostTrain(pool, v);
	}

	/* Members are sorted by index, and each choice is taken into account for the ones after it. */
	DispatchClaims claims = GetClaims(pool);
	/* Claims only grow here, so what is not worth a trip for one train will not become so for a later one. */
	uint hopeless_capacity = UINT_MAX;
	for (VehicleID id : pool.members) {
		Train *v = Train::Get(id);
		DispatchJob &job = v->dispatch;
		if (job.phase != DispatchPhase::Idle || IsStoppedByPlayer(v)) continue;
		if (IsWaitingInVain(pool, v, hopeless_capacity)) continue;
		if (!AssignJob(pool, v, claims, StationID::Invalid(), &hopeless_capacity) || !job.hold) continue;

		job.hold = false;
		if (job.phase == DispatchPhase::ToPickup && job.pickup == v->last_station_visited && v->current_order.IsType(OT_LOADING)) {
			/* The train is already there. */
			job.phase = DispatchPhase::Loading;
			job.load_start_tick = TimerGameTick::counter;
			v->current_order.SetLoadType(OrderLoadType::FullLoad);
			v->vehicle_flags.Reset(VehicleFlag::LoadingFinished);
		}
	}
	SetWindowDirty(WindowClass::DispatchPool, pool.group);
}

/** Run all pools for which it is time. */
void RunDispatchPools()
{
	for (DispatchPool *pool : DispatchPool::Iterate()) {
		if (!pool->enabled || (TimerGameTick::counter + pool->index.base()) % Ticks::DAY_TICKS != 0) continue;
		RunDispatchPool(*pool);
	}
}

/** Determine the members of all pools from the state of the trains. */
void RebuildDispatchPoolMembers()
{
	for (DispatchPool *pool : DispatchPool::Iterate()) pool->members.clear();
	for (const Train *v : Train::Iterate()) {
		if (v->dispatch.IsMember()) GetPool(v)->members.insert(v->index);
	}
}

/** Check whether the cached members of all pools are right. */
void CheckDispatchPoolCaches()
{
	std::vector<FlatSet<VehicleID>> old_members;
	for (const DispatchPool *pool : DispatchPool::Iterate()) old_members.push_back(pool->members);

	RebuildDispatchPoolMembers();

	size_t i = 0;
	for (const DispatchPool *pool : DispatchPool::Iterate()) {
		if (old_members[i] != pool->members) {
			Debug(Facility::Desync, Severity::Warning, "warning: dispatch pool member cache mismatch: pool {}", pool->index);
		}
#ifdef WITH_ASSERT
		for (VehicleID id : pool->members) Train::Get(id)->orders->DebugCheckSanity();
#endif
		i++;
	}
}
