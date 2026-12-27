/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file rail_layout_gui.cpp GUI of the station layout library. */

#include "stdafx.h"
#include "rail_layout_gui.h"
#include "command_func.h"
#include "direction_func.h"
#include "gfx_func.h"
#include "map_func.h"
#include "palette_func.h"
#include "rail_layout_cmd.h"
#include "settings_type.h"
#include "sound_func.h"
#include "station_gui.h"
#include "strings_func.h"
#include "tilehighlight_func.h"
#include "timer/timer_game_calendar.h"
#include "track_func.h"
#include "viewport_func.h"
#include "window_func.h"
#include "window_gui.h"
#include "zoom_func.h"

#include "widgets/rail_layout_widget.h"

#include "table/strings.h"

#include "safeguards.h"

static constexpr int MAX_LAYOUT_APPROACH = 32; ///< Maximum length of the approach that can be chosen in the GUI.

static RailLayoutParams _rail_layout_gui; ///< The currently selected layout.

/**
 * Get the sides of the tile that a track connects.
 * @param track The track.
 * @return The two sides.
 */
static std::pair<DiagDirection, DiagDirection> GetTrackSides(Track track)
{
	switch (track) {
		case Track::X: return {DiagDirection::NE, DiagDirection::SW};
		case Track::Y: return {DiagDirection::NW, DiagDirection::SE};
		case Track::Upper: return {DiagDirection::NW, DiagDirection::NE};
		case Track::Lower: return {DiagDirection::SW, DiagDirection::SE};
		case Track::Left: return {DiagDirection::NW, DiagDirection::SW};
		case Track::Right: return {DiagDirection::NE, DiagDirection::SE};
		default: NOT_REACHED();
	}
}

/** Window to select a layout and its parameters. */
struct RailLayoutWindow : public PickerWindowBase {
	RailLayout layout; ///< The layout with the current parameters.

	RailLayoutWindow(WindowDesc &desc, Window *parent) : PickerWindowBase(desc, parent)
	{
		this->CreateNestedTree();
		this->FinishInitNested(TransportType::Rail);
		this->OnInvalidateData();
	}

	/**
	 * Get the maximum number and length of the platforms.
	 * @return The maximum.
	 */
	static int GetMaxPlatformSize()
	{
		return _settings_game.station.station_spread;
	}

	/**
	 * Get the minimum number of platforms.
	 * @return The minimum.
	 */
	static int GetMinPlatforms()
	{
		return _rail_layout_gui.type == RailLayoutType::Through ? 2 : 1;
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		switch (widget) {
			case WID_RL_PREVIEW:
				size.width = std::max<uint>(size.width, ScaleGUITrad(240));
				size.height = std::max<uint>(size.height, ScaleGUITrad(130));
				break;

			case WID_RL_PLATFORMS:
			case WID_RL_LENGTH:
			case WID_RL_APPROACH:
				size.width = std::max(size.width, 3 * GetDigitWidth() + padding.width);
				break;
		}
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		switch (widget) {
			case WID_RL_SIZE: return GetString(STR_RAIL_LAYOUT_SIZE, this->layout.width, this->layout.height);
			case WID_RL_PLATFORMS: return GetString(STR_JUST_INT, _rail_layout_gui.platforms);
			case WID_RL_LENGTH: return GetString(STR_JUST_INT, _rail_layout_gui.length);
			case WID_RL_APPROACH: return GetString(STR_JUST_INT, _rail_layout_gui.approach);
			default: return this->Window::GetWidgetString(widget, stringid);
		}
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_RL_PREVIEW) return;

		const Rect ir = r.Shrink(WidgetDimensions::scaled.framerect);
		const int tiles = this->layout.width + this->layout.height;

		/* Size of half a tile. Tiles are twice as wide as they are high, like in the game. */
		const float half_height = std::min(ir.Width() / 2.0f, static_cast<float>(ir.Height())) / tiles;
		const float half_width = 2 * half_height;
		const float origin_x = ir.left + (ir.Width() - tiles * half_width) / 2 + this->layout.width * half_width;
		const float origin_y = ir.top + (ir.Height() - tiles * half_height) / 2;

		/* Convert from tile coordinates to the screen. */
		auto to_screen = [&](float x, float y) -> Point {
			return {static_cast<int>(origin_x + (y - x) * half_width), static_cast<int>(origin_y + (x + y) * half_height)};
		};
		/* Get the middle of a side of a tile. */
		auto side_to_screen = [&](const RailLayoutTile &lt, DiagDirection side) -> Point {
			TileIndexDiffC diff = TileIndexDiffCByDiagDir(side);
			return to_screen(lt.x + 0.5f + diff.x * 0.5f, lt.y + 0.5f + diff.y * 0.5f);
		};

		const int line_width = std::max(1, ScaleGUITrad(1));
		for (const RailLayoutTile &lt : this->layout.tiles) {
			for (Track track : lt.tracks) {
				auto [a, b] = GetTrackSides(track);
				Point from = side_to_screen(lt, a);
				Point to = side_to_screen(lt, b);
				GfxDrawLine(from.x, from.y, to.x, to.y, lt.platform ? PC_YELLOW : PC_BLACK, lt.platform ? line_width * 3 : line_width);
			}
		}

		/* Draw signals as arrows in the direction of travel, over all tracks. */
		const float arrow = ScaleGUITrad(3) / std::max(half_height, 0.1f);
		for (const RailLayoutTile &lt : this->layout.tiles) {
			if (!IsValidTrackdir(lt.signal)) continue;
			TileIndexDiffC diff = TileIndexDiffCByDiagDir(TrackdirToExitdir(lt.signal));
			const float x = lt.x + 0.5f;
			const float y = lt.y + 0.5f;
			Point tip = to_screen(x + diff.x * arrow / 2, y + diff.y * arrow / 2);
			for (int side : {-1, 1}) {
				Point tail = to_screen(x - (diff.x + side * diff.y) * arrow / 2, y - (diff.y + side * diff.x) * arrow / 2);
				GfxDrawLine(tail.x, tail.y, tip.x, tip.y, lt.signal_type == SignalType::PathOneWay ? PC_WHITE : PC_GREEN, line_width);
			}
		}
	}

	/**
	 * Change one of the numeric parameters.
	 * @param value The parameter to change.
	 * @param change The amount to change it with.
	 */
	void ChangeValue(uint8_t &value, int change)
	{
		if (IsCtrlPressed()) change *= 5;
		/* The range is enforced when invalidating. */
		value = ClampTo<uint8_t>(std::max(value + change, 1));
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		switch (widget) {
			case WID_RL_TYPE_TERMINUS:
			case WID_RL_TYPE_RORO:
			case WID_RL_TYPE_THROUGH:
				_rail_layout_gui.type = static_cast<RailLayoutType>(widget - WID_RL_TYPE_TERMINUS);
				break;

			case WID_RL_PLATFORMS_DECREASE: this->ChangeValue(_rail_layout_gui.platforms, -1); break;
			case WID_RL_PLATFORMS_INCREASE: this->ChangeValue(_rail_layout_gui.platforms, 1); break;
			case WID_RL_LENGTH_DECREASE: this->ChangeValue(_rail_layout_gui.length, -1); break;
			case WID_RL_LENGTH_INCREASE: this->ChangeValue(_rail_layout_gui.length, 1); break;
			case WID_RL_APPROACH_DECREASE: this->ChangeValue(_rail_layout_gui.approach, -1); break;
			case WID_RL_APPROACH_INCREASE: this->ChangeValue(_rail_layout_gui.approach, 1); break;

			case WID_RL_ROTATE:
				_rail_layout_gui.entry_side = ChangeDiagDir(_rail_layout_gui.entry_side, DiagDirDiff::Right90);
				break;

			case WID_RL_LEFT_HAND:
				_rail_layout_gui.left_hand = !_rail_layout_gui.left_hand;
				break;

			case WID_RL_FAST:
				_rail_layout_gui.fast = !_rail_layout_gui.fast;
				break;

			default: return;
		}

		SndClickBeep();
		CloseWindowById(WindowClass::JoinStation, 0);
		this->InvalidateData();
	}

	/**
	 * Some data on this window has become invalid.
	 * @param data Information about the changed data.
	 * @param gui_scope Whether the call is done from GUI scope. You may not do everything when not in GUI scope. See #InvalidateWindowData() for details.
	 */
	void OnInvalidateData([[maybe_unused]] int data = 0, [[maybe_unused]] bool gui_scope = true) override
	{
		if (!gui_scope) return;

		/* The limits depend on the type and on game settings. */
		RailLayoutParams &params = _rail_layout_gui;
		params.platforms = Clamp<int>(params.platforms, GetMinPlatforms(), GetMaxPlatformSize());
		params.length = Clamp<int>(params.length, 1, GetMaxPlatformSize());
		params.approach = Clamp<int>(params.approach, 1, MAX_LAYOUT_APPROACH);

		this->layout = GenerateRailLayout(params);
		SetTileSelectSize(this->layout.width, this->layout.height);

		for (WidgetID widget = WID_RL_TYPE_TERMINUS; widget <= WID_RL_TYPE_THROUGH; widget++) {
			this->SetWidgetLoweredState(widget, widget - WID_RL_TYPE_TERMINUS == to_underlying(params.type));
		}
		this->SetWidgetLoweredState(WID_RL_LEFT_HAND, params.left_hand);
		/* Keep the choice when it doesn't apply, so it is still there when switching back. */
		this->SetWidgetLoweredState(WID_RL_FAST, params.fast);
		this->SetWidgetDisabledState(WID_RL_FAST, params.type != RailLayoutType::Terminus || params.platforms <= 2);

		this->SetWidgetDisabledState(WID_RL_PLATFORMS_DECREASE, params.platforms <= GetMinPlatforms());
		this->SetWidgetDisabledState(WID_RL_PLATFORMS_INCREASE, params.platforms >= GetMaxPlatformSize());
		this->SetWidgetDisabledState(WID_RL_LENGTH_DECREASE, params.length <= 1);
		this->SetWidgetDisabledState(WID_RL_LENGTH_INCREASE, params.length >= GetMaxPlatformSize());
		this->SetWidgetDisabledState(WID_RL_APPROACH_DECREASE, params.approach <= 1);
		this->SetWidgetDisabledState(WID_RL_APPROACH_INCREASE, params.approach >= MAX_LAYOUT_APPROACH);
		this->SetDirty();
	}
};

/** Nested widget definition of the layout window. */
static constexpr std::initializer_list<NWidgetPart> _nested_rail_layout_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::DarkGreen),
		NWidget(WWT_CAPTION, Colours::DarkGreen), SetStringTip(STR_RAIL_LAYOUT_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::DarkGreen),
		NWidget(NWID_VERTICAL), SetPIP(0, WidgetDimensions::unscaled.vsep_picker, 0), SetPadding(WidgetDimensions::unscaled.picker),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_RL_TYPE_TERMINUS), SetMinimalSize(60, 12), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_TERMINUS, STR_RAIL_LAYOUT_TERMINUS_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_RL_TYPE_RORO), SetMinimalSize(60, 12), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_RORO, STR_RAIL_LAYOUT_RORO_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_RL_TYPE_THROUGH), SetMinimalSize(60, 12), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_THROUGH, STR_RAIL_LAYOUT_THROUGH_TOOLTIP),
			EndContainer(),
			NWidget(WWT_PANEL, Colours::DarkGreen, WID_RL_PREVIEW), SetFill(1, 0), SetToolTip(STR_RAIL_LAYOUT_PREVIEW_TOOLTIP), EndContainer(),
			NWidget(WWT_LABEL, Colours::Invalid, WID_RL_SIZE), SetFill(1, 0),
			NWidget(NWID_HORIZONTAL), SetPIP(0, WidgetDimensions::unscaled.hsep_normal, 0),
				NWidget(WWT_TEXT, Colours::Invalid), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_PLATFORMS, STR_RAIL_LAYOUT_PLATFORMS_TOOLTIP),
				NWidget(NWID_HORIZONTAL),
					NWidget(WWT_PUSHARROWBTN, Colours::Grey, WID_RL_PLATFORMS_DECREASE), SetMinimalSize(9, 12), SetArrowWidgetTypeTip(ArrowWidgetType::Decrease, STR_RAIL_LAYOUT_PLATFORMS_TOOLTIP),
					NWidget(WWT_PUSHARROWBTN, Colours::Grey, WID_RL_PLATFORMS_INCREASE), SetMinimalSize(9, 12), SetArrowWidgetTypeTip(ArrowWidgetType::Increase, STR_RAIL_LAYOUT_PLATFORMS_TOOLTIP),
				EndContainer(),
				NWidget(WWT_LABEL, Colours::Invalid, WID_RL_PLATFORMS), SetToolTip(STR_RAIL_LAYOUT_PLATFORMS_TOOLTIP), SetTextStyle(TextColour::Orange),
			EndContainer(),
			NWidget(NWID_HORIZONTAL), SetPIP(0, WidgetDimensions::unscaled.hsep_normal, 0),
				NWidget(WWT_TEXT, Colours::Invalid), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_LENGTH, STR_RAIL_LAYOUT_LENGTH_TOOLTIP),
				NWidget(NWID_HORIZONTAL),
					NWidget(WWT_PUSHARROWBTN, Colours::Grey, WID_RL_LENGTH_DECREASE), SetMinimalSize(9, 12), SetArrowWidgetTypeTip(ArrowWidgetType::Decrease, STR_RAIL_LAYOUT_LENGTH_TOOLTIP),
					NWidget(WWT_PUSHARROWBTN, Colours::Grey, WID_RL_LENGTH_INCREASE), SetMinimalSize(9, 12), SetArrowWidgetTypeTip(ArrowWidgetType::Increase, STR_RAIL_LAYOUT_LENGTH_TOOLTIP),
				EndContainer(),
				NWidget(WWT_LABEL, Colours::Invalid, WID_RL_LENGTH), SetToolTip(STR_RAIL_LAYOUT_LENGTH_TOOLTIP), SetTextStyle(TextColour::Orange),
			EndContainer(),
			NWidget(NWID_HORIZONTAL), SetPIP(0, WidgetDimensions::unscaled.hsep_normal, 0),
				NWidget(WWT_TEXT, Colours::Invalid), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_APPROACH, STR_RAIL_LAYOUT_APPROACH_TOOLTIP),
				NWidget(NWID_HORIZONTAL),
					NWidget(WWT_PUSHARROWBTN, Colours::Grey, WID_RL_APPROACH_DECREASE), SetMinimalSize(9, 12), SetArrowWidgetTypeTip(ArrowWidgetType::Decrease, STR_RAIL_LAYOUT_APPROACH_TOOLTIP),
					NWidget(WWT_PUSHARROWBTN, Colours::Grey, WID_RL_APPROACH_INCREASE), SetMinimalSize(9, 12), SetArrowWidgetTypeTip(ArrowWidgetType::Increase, STR_RAIL_LAYOUT_APPROACH_TOOLTIP),
				EndContainer(),
				NWidget(WWT_LABEL, Colours::Invalid, WID_RL_APPROACH), SetToolTip(STR_RAIL_LAYOUT_APPROACH_TOOLTIP), SetTextStyle(TextColour::Orange),
			EndContainer(),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_RL_ROTATE), SetMinimalSize(60, 12), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_ROTATE, STR_RAIL_LAYOUT_ROTATE_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_RL_LEFT_HAND), SetMinimalSize(60, 12), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_LEFT_HAND, STR_RAIL_LAYOUT_LEFT_HAND_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL), SetPIP(0, WidgetDimensions::unscaled.hsep_wide, 0),
				NWidget(WWT_BOOLBTN, Colours::Grey, WID_RL_FAST), SetAlternateColourTip(Colours::Green, STR_RAIL_LAYOUT_FAST_TOOLTIP),
				NWidget(WWT_TEXT, Colours::Invalid), SetFill(1, 0), SetStringTip(STR_RAIL_LAYOUT_FAST, STR_RAIL_LAYOUT_FAST_TOOLTIP),
			EndContainer(),
		EndContainer(),
	EndContainer(),
};

/** Window description of the layout window; it takes the place of the normal station window. */
static WindowDesc _rail_layout_desc(
	WindowPosition::Automatic, {}, 0, 0,
	WindowClass::BuildStation, WindowClass::BuildToolbar,
	WindowDefaultFlag::Construction,
	_nested_rail_layout_widgets
);

/**
 * Open the window to select a layout.
 * @param parent The rail toolbar.
 */
void ShowRailLayoutPicker(Window *parent)
{
	new RailLayoutWindow(_rail_layout_desc, parent);
}

/**
 * Callback for building a layout.
 * @param result The result of the command.
 * @param err_tile The tile that caused an error, if known.
 */
void CcBuildRailLayout(Commands, const CommandCost &result, Money, TileIndex err_tile)
{
	if (result.Failed()) {
		SetRedErrorSquare(err_tile);
		return;
	}

	if (_settings_client.sound.confirm) SndPlayFx(SND_20_CONSTRUCTION_RAIL);
	if (!_settings_client.gui.persistent_buildingtools) ResetObjectToPlace();
}

/**
 * Build the selected layout, possibly after asking which station to join.
 * @param tile The northern tile of the layout.
 * @param railtype The type of rail to build.
 */
void PlaceRailLayout(TileIndex tile, RailType railtype)
{
	const RailLayoutParams params = _rail_layout_gui;
	const RailLayout layout = GenerateRailLayout(params);
	const SignalVariant sigvar = TimerGameCalendar::year < _settings_client.gui.semaphore_build_before ? SignalVariant::Semaphore : SignalVariant::Electric;
	const bool adjacent = IsCtrlPressed();

	auto proc = [=](bool test, StationID to_join) -> bool {
		if (test) {
			return std::get<0>(Command<Commands::BuildRailLayout>::Do(CommandFlagsToDCFlags(GetCommandFlags<Commands::BuildRailLayout>()), tile, railtype,
					params.type, params.entry_side, params.left_hand, params.platforms, params.length, params.approach, params.fast, sigvar, StationID::Invalid(), adjacent)).Succeeded();
		} else {
			return Command<Commands::BuildRailLayout>::Post(STR_ERROR_CAN_T_BUILD_RAIL_LAYOUT, CcBuildRailLayout, tile, railtype,
					params.type, params.entry_side, params.left_hand, params.platforms, params.length, params.approach, params.fast, sigvar, to_join, adjacent);
		}
	};

	if (TileAddWrap(tile, layout.width - 1, layout.height - 1) == INVALID_TILE) {
		/* There is no valid area to look for stations around; this always fails, but with a proper error message. */
		proc(false, StationID::Invalid());
		return;
	}

	TileArea platforms(tile + TileDiffXY(layout.platform_x, layout.platform_y), params.platforms, params.length);
	if (DiagDirToAxis(params.entry_side) == Axis::X) std::swap(platforms.w, platforms.h);
	ShowSelectStationIfNeeded(platforms, proc);
}
