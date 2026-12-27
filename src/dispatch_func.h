/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_func.h Functions through which the rest of the game talks to dispatch pools. */

#ifndef DISPATCH_FUNC_H
#define DISPATCH_FUNC_H

#include "command_type.h"
#include "company_type.h"
#include "depot_type.h"
#include "dispatch_type.h"
#include "group_type.h"
#include "station_type.h"
#include "vehicle_type.h"

struct DispatchPool;

/** Cargo and trains assigned to a single pickup. */
struct DispatchPickupStatus {
	uint waiting = 0; ///< Cargo available at the station.
	uint claimed = 0; ///< Cargo claimed by members.
	uint assigned = 0; ///< Members travelling to or loading at the pickup.
	bool unreachable = false; ///< Some member could not reach the pickup recently.
};

/**
 * While an instance of this class exists, trains are taken apart and put together without this
 * having an effect on their dispatch job. Needed for autoreplace, which moves the job itself.
 */
class DispatchSuspender {
	bool old; ///< Whether dispatching was suspended already.
public:
	DispatchSuspender();
	~DispatchSuspender();
};

/* The game telling the dispatcher that something happened. */
void RunDispatchPools();
void UpdateDispatchMembership(Train *v);
void RemoveDispatchMember(Train *v);
void MoveDispatchJob(Train *from, Train *to);
void DispatchTrainArrived(Vehicle *v);
void DispatchTrainStartStop(Vehicle *v);
void DispatchStationRemoved(StationID station);
void DispatchDepotRemoved(DepotID depot);
void DeleteDispatchPoolOfGroup(GroupID group);
void DeleteDispatchPoolsOfCompany(CompanyID company);
void RebuildDispatchPoolMembers();
void CheckDispatchPoolCaches();

/* The game asking the dispatcher for a decision. */
bool IsDispatchMember(const Vehicle *v);
bool MayDispatchTrainLeaveStation(Vehicle *v);
bool IsDispatchTrainLoading(const Vehicle *v);
bool IsDispatchLoadingTimeUp(const Vehicle *v);
bool IsDispatchLoadingFinished(const Vehicle *v, bool reservation_left);
bool IsHaltedByDispatcher(Vehicle *v);
CommandCost CheckDispatchOrderChange(const Vehicle *v);
CommandCost CheckDispatchGroupChange(const Vehicle *v, GroupID group);

/* For the commands and the user interface. */
std::pair<uint16_t, uint16_t> GetDispatchSettingRange(DispatchSetting setting);
std::vector<DispatchPickupStatus> GetDispatchPickupStatus(const DispatchPool &pool);
CommandCost CheckTrainForDispatchPool(const Train *v, const DispatchPool &pool);
void EnableDispatchPool(DispatchPool &pool);
void DisableDispatchPool(DispatchPool &pool);
void RemoveDispatchPickup(DispatchPool &pool, StationID station);
void UpdateDispatchDropoff(DispatchPool &pool);
void InvalidateDispatchPoolWindows(const DispatchPool &pool);

#endif /* DISPATCH_FUNC_H */
