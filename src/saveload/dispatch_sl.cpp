/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_sl.cpp Code handling saving and loading of dispatch pools. */

#include "../stdafx.h"

#include "saveload.h"

#include "../dispatch_base.h"

#include "../safeguards.h"

/** Saveload handler for the pickups of a dispatch pool. */
class SlDispatchPickups : public VectorSaveLoadHandler<SlDispatchPickups, DispatchPool, DispatchPickup, MAX_DISPATCH_PICKUPS> {
public:
	/** Saveload description for handler. */
	static inline const SaveLoad description[] = {
		SaveLoad::Variable<VarFileType::U16>("station", SLE_OBJECT_ADDRESS(DispatchPickup, station)),
		SaveLoad::Variable<VarFileType::U8>("priority", SLE_OBJECT_ADDRESS(DispatchPickup, priority)),
		SaveLoad::Variable<VarFileType::U16>("max_trains", SLE_OBJECT_ADDRESS(DispatchPickup, max_trains)),
		SaveLoad::Variable<VarFileType::U64>("last_service_tick", SLE_OBJECT_ADDRESS(DispatchPickup, last_service_tick)),
	};
	/** Compatibility saveload description for handler. */
	static inline const SaveLoadCompatTable compat_description = {};

	std::vector<DispatchPickup> &GetVector(DispatchPool *pool) const override { return pool->pickups; }
};

static const SaveLoad _dispatch_pool_desc[] = {
	SaveLoad::Variable<VarFileType::U8>("owner", SLE_OBJECT_ADDRESS(DispatchPool, owner)),
	SaveLoad::Variable<VarFileType::U16>("group", SLE_OBJECT_ADDRESS(DispatchPool, group)),
	SaveLoad::Variable<VarFileType::U8>("cargo", SLE_OBJECT_ADDRESS(DispatchPool, cargo)),
	SaveLoad::Variable<VarFileType::U16>("dropoff", SLE_OBJECT_ADDRESS(DispatchPool, dropoff)),
	SaveLoad::Variable<VarFileType::U16>("idle_depot", SLE_OBJECT_ADDRESS(DispatchPool, idle_depot)),
	SaveLoad::Variable<VarFileType::Bool>("enabled", SLE_OBJECT_ADDRESS(DispatchPool, enabled)),
	SaveLoad::Variable<VarFileType::U8>("policy.min_load", SLE_OBJECT_ADDRESS(DispatchPool, policy.min_load)),
	SaveLoad::Variable<VarFileType::U8>("policy.cargo_weight", SLE_OBJECT_ADDRESS(DispatchPool, policy.cargo_weight)),
	SaveLoad::Variable<VarFileType::U8>("policy.waiting_weight", SLE_OBJECT_ADDRESS(DispatchPool, policy.waiting_weight)),
	SaveLoad::Variable<VarFileType::U8>("policy.distance_weight", SLE_OBJECT_ADDRESS(DispatchPool, policy.distance_weight)),
	SaveLoad::Variable<VarFileType::U8>("policy.priority_weight", SLE_OBJECT_ADDRESS(DispatchPool, policy.priority_weight)),
	SaveLoad::Variable<VarFileType::U64>("policy.max_wait", SLE_OBJECT_ADDRESS(DispatchPool, policy.max_wait)),
	SaveLoad::Variable<VarFileType::U64>("policy.max_load_time", SLE_OBJECT_ADDRESS(DispatchPool, policy.max_load_time)),
	SaveLoad::Variable<VarFileType::U8>("policy.dropoff_action", SLE_OBJECT_ADDRESS(DispatchPool, policy.dropoff_action)),
	SaveLoad::Variable<VarFileType::U8>("policy.spare_action", SLE_OBJECT_ADDRESS(DispatchPool, policy.spare_action)),
	SaveLoad::StructList<SlDispatchPickups>("pickups"),
};

struct DSPLChunkHandler : ChunkHandler {
	DSPLChunkHandler() : ChunkHandler("DSPL", ChunkType::Table) {}

	void Save() const override
	{
		SlTableHeader(_dispatch_pool_desc);

		for (DispatchPool *pool : DispatchPool::Iterate()) {
			SlSetArrayIndex(pool->index);
			SlObject(pool, _dispatch_pool_desc);
		}
	}

	void Load() const override
	{
		const std::vector<SaveLoad> slt = SlTableHeader(_dispatch_pool_desc);

		int index;
		while ((index = SlIterateArray()) != -1) {
			DispatchPool *pool = DispatchPool::CreateAtIndex(DispatchPoolID(index));
			SlObject(pool, slt);
		}
	}
};

static const DSPLChunkHandler DSPL;
static const ChunkHandlerRef dispatch_chunk_handlers[] = {
	DSPL,
};

extern const ChunkHandlerTable _dispatch_chunk_handlers(dispatch_chunk_handlers);
