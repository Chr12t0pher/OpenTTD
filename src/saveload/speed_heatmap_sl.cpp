/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file speed_heatmap_sl.cpp Code handling saving and loading of the heatmap of the speed of trains. */

#include "../stdafx.h"

#include "saveload.h"

#include "../map_func.h"
#include "../speed_heatmap.h"

#include "../safeguards.h"

static constexpr uint SPEED_HEATMAP_SL_BUF_SIZE = MIN_MAP_SIZE * MIN_MAP_SIZE; ///< Buffer size, sized to the smallest map.

struct SPHMChunkHandler : ChunkHandler {
	SPHMChunkHandler() : ChunkHandler("SPHM", ChunkType::Riff) {}

	void Load() const override
	{
		std::array<uint16_t, SPEED_HEATMAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		for (TileIndex i{}; i != size;) {
			SlCopy<VarFileType::U16>(buf);
			for (auto b : buf) SetSpeedHeatmapRawValue(i++, b);
		}
	}

	void Save() const override
	{
		std::array<uint16_t, SPEED_HEATMAP_SL_BUF_SIZE> buf;
		uint size = Map::Size();

		SlSetLength(static_cast<uint32_t>(size) * sizeof(uint16_t));
		for (TileIndex i{}; i != size;) {
			for (auto &b : buf) b = GetSpeedHeatmapRawValue(i++);
			SlCopy<VarFileType::U16>(buf);
		}
	}
};

static const SPHMChunkHandler SPHM;
static const ChunkHandlerRef speed_heatmap_chunk_handlers[] = {
	SPHM,
};

extern const ChunkHandlerTable _speed_heatmap_chunk_handlers(speed_heatmap_chunk_handlers);
