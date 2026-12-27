/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file rail_layout.cpp Generator for parameterised rail station layouts.
 *
 * Layouts are generated in a local coordinate system. 'Columns' run along the platforms, starting at the
 * side where the entry line comes in. 'Rows' run across the platforms, with row 0 being the rightmost
 * one as seen by a train that is entering. Only when a piece of track is stored it is rotated and
 * mirrored to its place on the map.
 */

#include "stdafx.h"
#include "rail_layout.h"
#include "direction_func.h"
#include "track_func.h"

#include "safeguards.h"

/** Sides of a tile in the local coordinate system of the layout. */
enum class LayoutSide : uint8_t {
	Back, ///< Towards the previous column.
	Left, ///< Towards the next row.
	Front, ///< Towards the next column.
	Right, ///< Towards the previous row.
};

/** Range of adjacent rows of the layout. */
struct RowRange {
	int first; ///< First row.
	int last; ///< Last row, inclusive.

	/**
	 * Get the number of columns needed to reach all rows from a single row.
	 * @param row The row to start from.
	 * @return The number of columns.
	 */
	int GetFanDepth(int row) const { return std::max(row - this->first, this->last - row); }
};

/** Helper to construct a layout from local coordinates. */
class RailLayoutBuilder {
	const RailLayoutParams &params; ///< Parameters of the layout.
	int columns; ///< Number of columns in the layout.
	int rows; ///< Number of rows in the layout.
	std::map<std::pair<int, int>, RailLayoutTile> tiles; ///< Tiles by their row and column.
	std::set<std::pair<uint16_t, uint16_t>> lowered; ///< Lowered corners, by their offsets on the map.

	/**
	 * Convert a local side to the side on the map.
	 * @param side The local side.
	 * @return The side on the map.
	 */
	DiagDirection ToMap(LayoutSide side) const
	{
		uint offset = to_underlying(side);
		/* Left-hand running is the mirror image, so the left and right swap. */
		if (this->params.left_hand && (side == LayoutSide::Left || side == LayoutSide::Right)) offset ^= 2;
		return static_cast<DiagDirection>((to_underlying(this->params.entry_side) + offset) % to_underlying(DiagDirection::End));
	}

	/**
	 * Convert a local location to the offsets on the map.
	 * @param column The column.
	 * @param row The row.
	 * @param last_column The highest possible column.
	 * @param last_row The highest possible row.
	 * @return The X and Y offset.
	 */
	std::pair<uint16_t, uint16_t> ToOffset(int column, int row, int last_column, int last_row) const
	{
		/* Going to the south-west increases X, going to the south-east increases Y. */
		DiagDirection front = this->ToMap(LayoutSide::Front);
		DiagDirection left = this->ToMap(LayoutSide::Left);
		int along = (front == DiagDirection::SW || front == DiagDirection::SE) ? column : last_column - column;
		int across = (left == DiagDirection::SW || left == DiagDirection::SE) ? row : last_row - row;
		if (DiagDirToAxis(front) == Axis::X) return {along, across};
		return {across, along};
	}

	/**
	 * Get the tile at the given location, creating it when needed.
	 * @param column The column of the tile.
	 * @param row The row of the tile.
	 * @return The tile.
	 */
	RailLayoutTile &GetTile(int column, int row)
	{
		assert(column >= 0 && column < this->columns);
		assert(row >= 0 && row < this->rows);

		auto [it, inserted] = this->tiles.try_emplace({row, column});
		if (inserted) {
			std::tie(it->second.x, it->second.y) = this->ToOffset(column, row, this->columns - 1, this->rows - 1);
		}
		return it->second;
	}

public:
	RailLayoutBuilder(const RailLayoutParams &params, int columns, int rows) : params(params), columns(columns), rows(rows) {}

	/**
	 * Add a piece of track.
	 * @param column The column of the tile.
	 * @param row The row of the tile.
	 * @param a One side of the tile that the track connects.
	 * @param b The other side of the tile that the track connects.
	 */
	void AddTrack(int column, int row, LayoutSide a, LayoutSide b)
	{
		/* DiagdirReachesTracks is about the direction of travel, i.e. from the given side into the tile. */
		this->GetTile(column, row).tracks |= DiagdirReachesTracks(ReverseDiagDir(this->ToMap(a))) & DiagdirReachesTracks(ReverseDiagDir(this->ToMap(b)));
	}

	/**
	 * Add straight track along a row.
	 * @param first The first column.
	 * @param last The last column, inclusive. Nothing is built when this is before the first column.
	 * @param row The row.
	 */
	void AddStraight(int first, int last, int row)
	{
		for (int column = first; column <= last; column++) this->AddTrack(column, row, LayoutSide::Back, LayoutSide::Front);
	}

	/**
	 * Add a signal to a straight piece of track.
	 * @param column The column of the tile.
	 * @param row The row of the tile.
	 * @param heading The direction of the trains that the signal is for.
	 * @param type The type of the signal.
	 */
	void AddSignal(int column, int row, LayoutSide heading, SignalType type)
	{
		RailLayoutTile &tile = this->GetTile(column, row);
		assert(tile.tracks.Count() == 1);
		tile.signal = DiagDirToDiagTrackdir(this->ToMap(heading));
		tile.signal_type = type;
	}

	/**
	 * Add platforms.
	 * @param first The first column.
	 * @param last The last column, inclusive.
	 * @param range The rows to place platforms on.
	 */
	void AddPlatforms(int first, int last, RowRange range)
	{
		for (int row = range.first; row <= range.last; row++) {
			this->AddStraight(first, last, row);
			for (int column = first; column <= last; column++) this->GetTile(column, row).platform = true;
		}
	}

	/**
	 * Fan out a single line to a range of rows, with a diagonal ladder to each side.
	 * @param start The column that has the single line.
	 * @param depth The number of columns to fill, at least the fan depth of the range.
	 * @param line The row of the single line.
	 * @param range The rows to connect.
	 * @param to The direction to fan out to, either \c LayoutSide::Front or \c LayoutSide::Back.
	 */
	void AddFan(int start, int depth, int line, RowRange range, LayoutSide to)
	{
		assert(depth >= range.GetFanDepth(line));
		const LayoutSide from = to == LayoutSide::Front ? LayoutSide::Back : LayoutSide::Front;
		const int step = to == LayoutSide::Front ? 1 : -1;

		for (int row = range.first; row <= range.last; row++) {
			int distance = abs(row - line);
			/* The rows only become straight after the diagonal has reached them. */
			for (int i = distance; i < depth; i++) this->AddTrack(start + i * step, row, LayoutSide::Back, LayoutSide::Front);

			if (row == line) continue;
			/* Diagonal from the previous row to this row, both parts are in the same column. */
			LayoutSide away = row > line ? LayoutSide::Left : LayoutSide::Right;
			LayoutSide towards = row > line ? LayoutSide::Right : LayoutSide::Left;
			int column = start + (distance - 1) * step;
			this->AddTrack(column, row > line ? row - 1 : row + 1, from, away);
			this->AddTrack(column, row, towards, to);
		}
	}

	/**
	 * Add a tunnel along a row, including the ramps down to it. The land above the tunnel stays level.
	 * @param first The first column above the tunnel.
	 * @param last The last column above the tunnel, inclusive.
	 * @param row The row.
	 */
	void AddTunnel(int first, int last, int row)
	{
		/* On both ends the entrance and the ramp slope down towards each other. */
		this->AddStraight(first - 2, first - 1, row);
		this->AddStraight(last + 1, last + 2, row);
		this->GetTile(first - 1, row).tunnel = this->ToMap(LayoutSide::Front);
		this->GetTile(last + 1, row).tunnel = this->ToMap(LayoutSide::Back);
		for (int column : {first - 1, last + 2}) {
			this->lowered.insert(this->ToOffset(column, row, this->columns, this->rows));
			this->lowered.insert(this->ToOffset(column, row + 1, this->columns, this->rows));
		}
	}

	/**
	 * Add a crossover between an entry and an exit track, just before a pair of platforms.
	 * @param column The column of the crossover.
	 * @param entry The row of the entry track.
	 * @param exit The row of the exit track, must be the next one.
	 * @param exit_has_platforms Whether the exit track continues to platforms, i.e. whether trains have to be able to reach those.
	 */
	void AddCrossover(int column, int entry, int exit, bool exit_has_platforms)
	{
		assert(exit == entry + 1);
		/* From the platforms at the entry track to the exit. */
		this->AddStraight(column, column, entry);
		this->AddTrack(column, entry, LayoutSide::Front, LayoutSide::Left);
		this->AddTrack(column, exit, LayoutSide::Right, LayoutSide::Back);
		if (!exit_has_platforms) return;
		/* From the entry to the platforms at the exit track. */
		this->AddStraight(column, column, exit);
		this->AddTrack(column, entry, LayoutSide::Back, LayoutSide::Left);
		this->AddTrack(column, exit, LayoutSide::Right, LayoutSide::Front);
	}

	/**
	 * Add a diagonal ladder, that connects a single line to every second row on its left.
	 * @param start The column where the ladder starts.
	 * @param line The row of the single line, this is also the first row that is connected.
	 * @param branches The number of rows to connect, including the first.
	 */
	void AddLadder(int start, int line, int branches)
	{
		for (int i = 0; i < 2 * (branches - 1); i++) {
			this->AddTrack(start + i, line + i, LayoutSide::Back, LayoutSide::Left);
			this->AddTrack(start + i, line + i + 1, LayoutSide::Right, LayoutSide::Front);
		}
	}

	/**
	 * Add the exit signals and platforms of a terminus.
	 * @param column The column of the signals, the platforms start in the next one.
	 */
	void AddTerminusPlatforms(int column)
	{
		for (int row = 0; row < this->params.platforms; row++) {
			this->AddStraight(column, column, row);
			/* Entering trains have to pass this from behind, so it cannot be one-way. */
			this->AddSignal(column, row, LayoutSide::Back, SignalType::Path);
		}
		this->AddPlatforms(column + 1, column + this->params.length, {0, this->params.platforms - 1});
	}

	/**
	 * Finish the layout.
	 * @return The layout.
	 */
	RailLayout Finish() const
	{
		bool along_x = DiagDirToAxis(this->params.entry_side) == Axis::X;
		RailLayout layout;
		layout.width = along_x ? this->columns : this->rows;
		layout.height = along_x ? this->rows : this->columns;
		layout.lowered = this->lowered;
		layout.platform_x = UINT16_MAX;
		layout.platform_y = UINT16_MAX;
		for (const auto &item : this->tiles) {
			const RailLayoutTile &tile = item.second;
			layout.tiles.push_back(tile);
			if (!tile.platform) continue;
			layout.platform_x = std::min(layout.platform_x, tile.x);
			layout.platform_y = std::min(layout.platform_y, tile.y);
		}
		return layout;
	}
};

/**
 * Generate a terminus.
 *
 * The entry and exit line meet in a scissors crossover, after which each of them fans out to half of the
 * platforms. This way every platform can be reached from the entry line, and can reach the exit line.
 * @param params The parameters of the layout.
 * @return The layout.
 */
static RailLayout GenerateTerminus(const RailLayoutParams &params)
{
	const int near_half = CeilDiv(params.platforms, 2);
	const int entry = near_half - 1;
	const int exit = near_half;
	const RowRange near_rows{0, entry};
	const RowRange far_rows{exit, params.platforms - 1};
	const bool has_far_rows = params.platforms > 1;

	const int fan_depth = near_rows.GetFanDepth(entry); // The far rows are never more than the near rows.
	const int crossover = params.approach;
	const int fan = crossover + 1;
	const int signals = fan + fan_depth;

	RailLayoutBuilder builder(params, signals + 1 + params.length, std::max<int>(params.platforms, 2));

	builder.AddStraight(0, crossover - 1, entry);
	builder.AddStraight(0, crossover - 1, exit);
	builder.AddSignal(crossover - 1, entry, LayoutSide::Front, SignalType::PathOneWay);
	/* Far away from the junction, so a train that waits here has cleared the junction if the approach is long enough. */
	builder.AddSignal(0, exit, LayoutSide::Back, SignalType::PathOneWay);

	builder.AddCrossover(crossover, entry, exit, has_far_rows);

	builder.AddFan(fan, fan_depth, entry, near_rows, LayoutSide::Front);
	if (has_far_rows) builder.AddFan(fan, fan_depth, exit, far_rows, LayoutSide::Front);

	builder.AddTerminusPlatforms(signals);

	return builder.Finish();
}

/**
 * Generate a fast terminus.
 *
 * Every pair of platforms has its own entry and exit track with a crossover, so trains only get in the way of
 * trains that use the same pair. All entry tracks branch off from a diagonal ladder. The exit tracks
 * go below this ladder in a tunnel, and join in a second ladder on the outside.
 * @param params The parameters of the layout.
 * @return The layout.
 */
static RailLayout GenerateFastTerminus(const RailLayoutParams &params)
{
	const int pairs = CeilDiv(params.platforms, 2);
	const int exit_ladder = params.approach;
	/* Between the ladders there must be space for a signal, a ramp and a tunnel entrance on each exit track. */
	const int entry_ladder = exit_ladder + 4;
	/* The second to last pair has the last tunnel, on the other end that also needs an entrance and a ramp. */
	const int crossover = entry_ladder + 2 * pairs;
	const int signals = crossover + 1;

	RailLayoutBuilder builder(params, signals + 1 + params.length, 2 * pairs);

	builder.AddLadder(exit_ladder, 1, pairs);
	builder.AddLadder(entry_ladder, 0, pairs);

	for (int pair = 0; pair < pairs; pair++) {
		const int entry = 2 * pair;
		const int exit = entry + 1;

		builder.AddStraight(pair == 0 ? 0 : entry_ladder + entry, crossover - 1, entry);

		const int exit_start = pair == 0 ? 0 : exit_ladder + entry;
		if (pair == pairs - 1) {
			/* The ladder with the entry tracks ends here, so there is nothing to cross. */
			builder.AddStraight(exit_start, crossover - 1, exit);
		} else {
			const int crossing = entry_ladder + entry;
			builder.AddStraight(exit_start, crossing - 3, exit);
			builder.AddTunnel(crossing, crossing + 1, exit);
			builder.AddStraight(crossing + 4, crossover - 1, exit);
		}

		builder.AddCrossover(crossover, entry, exit, exit < params.platforms);

		/* Let trains leave the platforms as soon as their own exit track is free, and wait for their turn here. */
		builder.AddSignal(exit_ladder + entry + 1, exit, LayoutSide::Back, SignalType::PathOneWay);
	}
	/* The next train can join when the previous one has passed this. Unlike with a normal terminus, trains
	 * that have to wait here are only in the way of other leaving trains. */
	builder.AddSignal(exit_ladder - 1, 1, LayoutSide::Back, SignalType::PathOneWay);

	/* Trains wait for a free platform before the first junction, and for the line to clear at the end of the approach. */
	builder.AddSignal(entry_ladder - 1, 0, LayoutSide::Front, SignalType::PathOneWay);
	builder.AddSignal(0, 1, LayoutSide::Back, SignalType::PathOneWay);

	builder.AddTerminusPlatforms(signals);

	return builder.Finish();
}

/** A group of platforms that is used in a single direction. */
struct OneWayGroup {
	int line; ///< Row of the entry and exit line.
	RowRange rows; ///< Rows of the platforms.
	LayoutSide heading; ///< Direction of travel.
};

/**
 * Generate a layout where trains enter on one side of the platforms, and leave on the other.
 * @param params The parameters of the layout.
 * @param groups The groups of platforms.
 * @return The layout.
 */
static RailLayout GenerateOneWayGroups(const RailLayoutParams &params, std::span<const OneWayGroup> groups)
{
	int fan_depth = 0;
	for (const OneWayGroup &group : groups) fan_depth = std::max(fan_depth, group.rows.GetFanDepth(group.line));

	/* All columns are symmetrical around the platforms. */
	const int back_fan = params.approach;
	const int back_signals = back_fan + fan_depth;
	const int platforms = back_signals + 1;
	const int front_signals = platforms + params.length;
	const int front_fan = front_signals + fan_depth; // Column nearest to the approach.
	const int columns = front_fan + params.approach + 1;

	RailLayoutBuilder builder(params, columns, params.platforms);

	for (const OneWayGroup &group : groups) {
		const bool forward = group.heading == LayoutSide::Front;

		builder.AddStraight(0, back_fan - 1, group.line);
		builder.AddStraight(front_fan + 1, columns - 1, group.line);

		/* Wait for a free platform before the junction, and leave a train length of space after the merge. */
		builder.AddSignal(forward ? back_fan - 1 : front_fan + 1, group.line, group.heading, SignalType::PathOneWay);
		builder.AddSignal(forward ? columns - 1 : 0, group.line, group.heading, SignalType::PathOneWay);

		builder.AddFan(back_fan, fan_depth, group.line, group.rows, LayoutSide::Front);
		builder.AddFan(front_fan, fan_depth, group.line, group.rows, LayoutSide::Back);

		for (int row = group.rows.first; row <= group.rows.last; row++) {
			builder.AddStraight(back_signals, back_signals, row);
			builder.AddStraight(front_signals, front_signals, row);
			builder.AddSignal(forward ? front_signals : back_signals, row, group.heading, SignalType::PathOneWay);
		}
		builder.AddPlatforms(platforms, front_signals - 1, group.rows);
	}

	return builder.Finish();
}

/**
 * Check whether a layout can be generated from these parameters.
 * @return \c true iff the parameters are valid.
 */
bool RailLayoutParams::IsValid() const
{
	return this->type < RailLayoutType::End && IsValidDiagDirection(this->entry_side) &&
			this->platforms >= (this->type == RailLayoutType::Through ? 2 : 1) &&
			this->length >= 1 && this->approach >= 1;
}

/**
 * Check whether this is a terminus with separate tracks for each pair of platforms.
 * With a single pair of platforms there is nothing to separate, so then it is a normal terminus.
 * @return \c true iff this is a fast terminus.
 */
bool RailLayoutParams::IsFastTerminus() const
{
	return this->type == RailLayoutType::Terminus && this->fast && this->platforms > 2;
}

/**
 * Generate a layout.
 * @param params The parameters of the layout, these must be valid.
 * @return The layout.
 */
RailLayout GenerateRailLayout(const RailLayoutParams &params)
{
	assert(params.IsValid());

	const int last_row = params.platforms - 1;
	switch (params.type) {
		case RailLayoutType::Terminus:
			return params.IsFastTerminus() ? GenerateFastTerminus(params) : GenerateTerminus(params);

		case RailLayoutType::RoRo: {
			const OneWayGroup groups[] = {{last_row / 2, {0, last_row}, LayoutSide::Front}};
			return GenerateOneWayGroups(params, groups);
		}

		case RailLayoutType::Through: {
			const int split = CeilDiv(params.platforms, 2);
			const OneWayGroup groups[] = {
				{split - 1, {0, split - 1}, LayoutSide::Front},
				{split, {split, last_row}, LayoutSide::Back},
			};
			return GenerateOneWayGroups(params, groups);
		}

		default: NOT_REACHED();
	}
}
