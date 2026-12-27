/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file rail_layout.cpp Test functionality of the station layout library. */

#include "../stdafx.h"

#include "../3rdparty/catch2/catch.hpp"

#include "../direction_func.h"
#include "../map_func.h"
#include "../rail_layout.h"
#include "../track_func.h"

#include "../safeguards.h"

/** Position and direction of travel of a train. */
using TrainPosition = std::tuple<int, int, Trackdir>;

/** A layout as seen by the trains. */
class LayoutNetwork {
public:
	std::map<std::pair<int, int>, RailLayoutTile> tiles; ///< The tiles by location.
	std::set<std::pair<uint16_t, uint16_t>> lowered; ///< Lowered tile corners.
	std::set<TrainPosition> entries; ///< Positions where a train can enter the layout.

	/**
	 * Get the lowered corners of a side of a tile.
	 * @param lt The tile.
	 * @param side The side.
	 * @return The number of lowered corners.
	 */
	int GetLowered(const RailLayoutTile &lt, DiagDirection side) const
	{
		int dx = side == DiagDirection::SW ? 1 : 0;
		int dy = side == DiagDirection::SE ? 1 : 0;
		bool along_x = DiagDirToAxis(side) == Axis::Y; // Sides at constant Y go along X.
		return this->lowered.contains({lt.x + dx, lt.y + dy}) + this->lowered.contains({lt.x + dx + along_x, lt.y + dy + !along_x});
	}

	/**
	 * Get all lowered corners of a tile.
	 * @param lt The tile.
	 * @return The number of lowered corners.
	 */
	int GetLowered(const RailLayoutTile &lt) const { return this->GetLowered(lt, DiagDirection::NE) + this->GetLowered(lt, DiagDirection::SW); }

	/** Check that the slopes of the land are suitable for the tracks. */
	void CheckSlopes() const
	{
		for (const auto &[pos, lt] : this->tiles) {
			if (IsValidDiagDirection(lt.tunnel)) {
				/* Going into a tunnel is going into the slope. */
				CHECK(this->GetLowered(lt, ReverseDiagDir(lt.tunnel)) == 2);
				CHECK(this->GetLowered(lt, lt.tunnel) == 0);
				continue;
			}
			/* With a single lowered corner the foundation makes the track level. */
			if (this->GetLowered(lt) <= 1) continue;
			/* Otherwise it has to be a ramp to a tunnel. */
			CHECK((lt.tracks == Track::X || lt.tracks == Track::Y));
			CHECK(this->GetLowered(lt) == 2);
			int tunnels = 0;
			for (DiagDirection side : AxisToDiagDirs(lt.tracks == Track::X ? Axis::X : Axis::Y)) {
				auto it = this->tiles.find(Move(pos, side));
				if (this->GetLowered(lt, side) == 2 && it != this->tiles.end() && it->second.tunnel == side) tunnels++;
			}
			CHECK(tunnels == 1);
		}
	}

	LayoutNetwork(const RailLayout &layout) : lowered(layout.lowered)
	{
		for (const RailLayoutTile &lt : layout.tiles) {
			CHECK(lt.x < layout.width);
			CHECK(lt.y < layout.height);
			CHECK(lt.tracks.Any());
			/* Signals and platforms can only be on a single straight track. */
			if (lt.platform || IsValidTrackdir(lt.signal)) CHECK((lt.tracks == Track::X || lt.tracks == Track::Y));
			if (IsValidTrackdir(lt.signal)) CHECK(lt.tracks == TrackdirToTrack(lt.signal));
			CHECK(this->tiles.try_emplace({lt.x, lt.y}, lt).second);
		}

		for (const auto &[pos, lt] : this->tiles) {
			for (Trackdir td : TrackBitsToTrackdirBits(lt.tracks)) {
				if (lt.platform || this->IsBlocked(lt, td)) continue;
				/* A train can come in here if there's nothing behind it. */
				if (!this->tiles.contains(Move(pos, TrackdirToExitdir(ReverseTrackdir(td))))) this->entries.emplace(pos.first, pos.second, td);
			}
		}
	}

	static std::pair<int, int> Move(std::pair<int, int> pos, DiagDirection dir)
	{
		TileIndexDiffC diff = TileIndexDiffCByDiagDir(dir);
		return {pos.first + diff.x, pos.second + diff.y};
	}

	static bool IsBlocked(const RailLayoutTile &lt, Trackdir td)
	{
		return lt.signal_type == SignalType::PathOneWay && lt.signal == ReverseTrackdir(td);
	}

	/**
	 * Drive everywhere from a starting point, without making 90 degree turns.
	 * @param start The starting point.
	 * @param[out] exits The positions where the train leaves the layout.
	 * @return All visited positions.
	 */
	std::set<TrainPosition> Drive(TrainPosition start, std::set<TrainPosition> &exits) const
	{
		std::set<TrainPosition> visited;
		std::vector<TrainPosition> queue{start};
		while (!queue.empty()) {
			TrainPosition train = queue.back();
			queue.pop_back();
			if (!visited.insert(train).second) continue;

			auto [x, y, td] = train;
			DiagDirection heading = TrackdirToExitdir(td);
			auto next = this->tiles.find(Move({x, y}, heading));
			if (this->tiles.at({x, y}).tunnel == heading) {
				/* Go to the other end; everything above the tunnel must be level land. */
				while (next != this->tiles.end() && next->second.tunnel != ReverseDiagDir(heading)) {
					CHECK(this->GetLowered(next->second) == 0);
					next = this->tiles.find(Move(next->first, heading));
				}
				REQUIRE(next != this->tiles.end());
			}
			if (next == this->tiles.end()) {
				if (this->tiles.at({x, y}).platform) {
					queue.emplace_back(x, y, ReverseTrackdir(td));
				} else {
					exits.insert(train);
				}
				continue;
			}

			TrackdirBits reachable = TrackdirReachesTrackdirs(td) & TrackBitsToTrackdirBits(next->second.tracks);
			reachable.Reset(TrackdirCrossesTrackdirs(td));
			/* Track must never end against the side of a tile. */
			CHECK(reachable.Any());
			for (Trackdir next_td : reachable) {
				if (!IsBlocked(next->second, next_td)) queue.emplace_back(next->first.first, next->first.second, next_td);
			}
		}
		return visited;
	}
};

/**
 * Get the platforms that have been visited.
 * @param network The layout.
 * @param params The parameters of the layout.
 * @param visited The visited positions.
 * @return The rows of the platforms on the map.
 */
static std::set<int> GetPlatforms(const LayoutNetwork &network, const RailLayoutParams &params, const std::set<TrainPosition> &visited)
{
	std::set<int> result;
	for (auto [x, y, td] : visited) {
		if (network.tiles.at({x, y}).platform) result.insert(DiagDirToAxis(params.entry_side) == Axis::X ? y : x);
	}
	return result;
}

TEST_CASE("RailLayout - All trains reach their platforms")
{
	for (auto [type, fast] : {std::pair{RailLayoutType::Terminus, false}, {RailLayoutType::Terminus, true}, {RailLayoutType::RoRo, false}, {RailLayoutType::Through, false}}) {
		for (DiagDirection side : {DiagDirection::NE, DiagDirection::SE, DiagDirection::SW, DiagDirection::NW}) {
			for (bool left_hand : {false, true}) {
				for (uint8_t platforms : {1, 2, 3, 4, 5, 6, 7, 10, 64}) {
					for (uint8_t length : {1, 5}) {
						for (uint8_t approach : {1, 4}) {
							RailLayoutParams params{type, side, left_hand, platforms, length, approach, fast};
							CAPTURE(type, fast, side, left_hand, platforms, length, approach);
							if (!params.IsValid()) {
								CHECK((type == RailLayoutType::Through && platforms == 1));
								continue;
							}

							RailLayout layout = GenerateRailLayout(params);
							LayoutNetwork network(layout);
							network.CheckSlopes();
							CHECK(layout.lowered.empty() != params.IsFastTerminus());

							/* The platforms are a rectangle of the requested size. */
							bool along_x = DiagDirToAxis(side) == Axis::X;
							int platform_tiles = 0;
							for (const RailLayoutTile &lt : layout.tiles) {
								if (!lt.platform) continue;
								platform_tiles++;
								CHECK(IsInsideMM(lt.x, layout.platform_x, layout.platform_x + (along_x ? length : platforms)));
								CHECK(IsInsideMM(lt.y, layout.platform_y, layout.platform_y + (along_x ? platforms : length)));
							}
							CHECK(platform_tiles == platforms * length);

							/* Drive from every entry. */
							std::set<TrainPosition> used;
							std::set<int> reached;
							CHECK(network.entries.size() == (type == RailLayoutType::Through ? 2 : 1));
							for (const TrainPosition &entry : network.entries) {
								std::set<TrainPosition> exits;
								std::set<TrainPosition> visited = network.Drive(entry, exits);
								CHECK(exits.size() == 1);
								DiagDirection heading = TrackdirToExitdir(std::get<2>(entry));
								DiagDirection exit_heading = TrackdirToExitdir(std::get<2>(*exits.begin()));
								if (type == RailLayoutType::Terminus) {
									CHECK(heading == ReverseDiagDir(side));
									CHECK(exit_heading == side);
								} else {
									CHECK(exit_heading == heading);
								}

								/* On double track, the oncoming track is on the correct side. */
								if (type == RailLayoutType::Terminus) {
									DiagDirection to_exit = ChangeDiagDir(heading, left_hand ? DiagDirDiff::Right90 : DiagDirDiff::Left90);
									CHECK(LayoutNetwork::Move({std::get<0>(entry), std::get<1>(entry)}, to_exit) == std::pair{std::get<0>(*exits.begin()), std::get<1>(*exits.begin())});
								}

								for (int platform : GetPlatforms(network, params, visited)) CHECK(reached.insert(platform).second);

								/* A train at any platform can leave. */
								for (const TrainPosition &pos : visited) {
									if (!network.tiles.at({std::get<0>(pos), std::get<1>(pos)}).platform) continue;
									std::set<TrainPosition> platform_exits;
									network.Drive(pos, platform_exits);
									CHECK(platform_exits == exits);
								}
								used.merge(visited);
							}
							CHECK(reached.size() == platforms);

							/* There is no useless track. */
							for (const RailLayoutTile &lt : layout.tiles) {
								for (Track track : lt.tracks) {
									CHECK((used.contains({lt.x, lt.y, TrackToTrackdir(track)}) || used.contains({lt.x, lt.y, ReverseTrackdir(TrackToTrackdir(track))})));
								}
							}
						}
					}
				}
			}
		}
	}
}

TEST_CASE("RailLayout - Known layout")
{
	/* Two platforms of length 1, entry from the north-east: approach, crossover, signals and platforms. */
	RailLayout layout = GenerateRailLayout({RailLayoutType::Terminus, DiagDirection::NE, false, 2, 1, 1});
	CHECK(layout.width == 4);
	CHECK(layout.height == 2);
	REQUIRE(layout.tiles.size() == 8);
	CHECK(layout.platform_x == 3);
	CHECK(layout.platform_y == 0);

	const RailLayoutTile &entry = layout.tiles[0];
	CHECK(entry.signal == DiagDirToDiagTrackdir(DiagDirection::SW));
	CHECK(entry.signal_type == SignalType::PathOneWay);
	CHECK(layout.tiles[1].tracks == TrackBits{Track::X, Track::Lower, Track::Right});
	const RailLayoutTile &exit = layout.tiles[4];
	CHECK(exit.signal == DiagDirToDiagTrackdir(DiagDirection::NE));
	CHECK(layout.tiles[5].tracks == TrackBits{Track::X, Track::Upper, Track::Left});
}

TEST_CASE("RailLayout - Fast terminus")
{
	/* All pairs of platforms but the last have a tunnel, and thus two entrances. */
	for (uint8_t platforms : {3, 4, 5, 6, 12}) {
		RailLayout layout = GenerateRailLayout({RailLayoutType::Terminus, DiagDirection::NE, false, platforms, 4, 4, true});
		CHECK(std::ranges::count_if(layout.tiles, [](const RailLayoutTile &lt) { return IsValidDiagDirection(lt.tunnel); }) == 2 * (CeilDiv(platforms, 2) - 1));
	}

	/* It makes no difference for a single pair of platforms. */
	CHECK(GenerateRailLayout({RailLayoutType::Terminus, DiagDirection::NE, false, 2, 4, 4, true}).tiles.size() == GenerateRailLayout({RailLayoutType::Terminus, DiagDirection::NE, false, 2, 4, 4, false}).tiles.size());
}

TEST_CASE("RailLayout - Invalid parameters")
{
	CHECK_FALSE(RailLayoutParams{RailLayoutType::End, DiagDirection::NE, false, 2, 1, 1}.IsValid());
	CHECK_FALSE(RailLayoutParams{RailLayoutType::RoRo, DiagDirection::Invalid, false, 2, 1, 1}.IsValid());
	CHECK_FALSE(RailLayoutParams{RailLayoutType::RoRo, DiagDirection::NE, false, 0, 1, 1}.IsValid());
	CHECK_FALSE(RailLayoutParams{RailLayoutType::RoRo, DiagDirection::NE, false, 2, 0, 1}.IsValid());
	CHECK_FALSE(RailLayoutParams{RailLayoutType::RoRo, DiagDirection::NE, false, 2, 1, 0}.IsValid());
	CHECK_FALSE(RailLayoutParams{RailLayoutType::Through, DiagDirection::NE, false, 1, 1, 1}.IsValid());
}
