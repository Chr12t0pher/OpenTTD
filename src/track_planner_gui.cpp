/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file track_planner_gui.cpp Window for planning and building parallel railway tracks. */

#include "stdafx.h"
#include "track_planner_gui.h"

#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "core/backup_type.hpp"
#include "dropdown_func.h"
#include "dropdown_type.h"
#include "error.h"
#include "gfx_func.h"
#include "rail.h"
#include "settings_type.h"
#include "slider_func.h"
#include "sound_func.h"
#include "strings_func.h"
#include "tilehighlight_func.h"
#include "toolbar_gui.h"
#include "track_planner.h"
#include "transport_type.h"
#include "window_func.h"
#include "window_gui.h"
#include "zoom_func.h"

#include "widgets/track_planner_widget.h"

#include "table/sprites.h"
#include "table/strings.h"

#include "safeguards.h"

/** Common combination of priorities. */
struct TrackPlannerPreset {
	StringID name; ///< Name for the user.
	uint8_t cost; ///< Value of the cost slider.
	uint8_t terraform; ///< Value of the terraforming slider.
	uint8_t speed; ///< Value of the speed slider.
	uint8_t flatness; ///< Value of the flatness slider.
	uint8_t straightness; ///< Value of the straightness slider.
};

/** All presets. */
static constexpr TrackPlannerPreset _track_planner_presets[] = {
	{STR_TRACK_PLANNER_PRESET_BALANCED, 5, 5, 5, 5, 5},
	{STR_TRACK_PLANNER_PRESET_CHEAPEST, 10, 1, 1, 1, 1},
	{STR_TRACK_PLANNER_PRESET_FASTEST, 1, 1, 10, 8, 6},
	{STR_TRACK_PLANNER_PRESET_LANDSCAPE, 3, 10, 3, 2, 2},
	{STR_TRACK_PLANNER_PRESET_FLATTEST, 2, 2, 4, 10, 3},
	{STR_TRACK_PLANNER_PRESET_STRAIGHTEST, 2, 2, 5, 3, 10},
};

/** Window for planning parallel tracks. */
struct TrackPlannerWindow : Window {
	static constexpr std::chrono::milliseconds SEARCH_TIME{12}; ///< Time to spend on searching each time the window is updated.
	static constexpr uint SEARCH_STEP = 64; ///< Number of nodes to search before looking at the clock.

	TrackPlanner planner; ///< The planner.
	TileIndex start = INVALID_TILE; ///< Selected start of the route.
	TileIndex end = INVALID_TILE; ///< Selected end of the route.
	bool building = false; ///< Whether the plan is being built.

	TrackPlannerWindow(WindowDesc &desc, WindowNumber window_number) : Window(desc)
	{
		this->InitNested(window_number);
		this->UpdateButtons();
	}

	void Close([[maybe_unused]] int data = 0) override
	{
		_track_plan_builder.Stop();
		SetPlannedTrackHighlight(nullptr, INVALID_TILE);
		this->Window::Close();
	}

	/**
	 * Get the setting that belongs to a slider.
	 * @param widget The widget.
	 * @return The setting, or \c nullptr if the widget is not a slider.
	 */
	static uint8_t *GetSliderSetting(WidgetID widget)
	{
		switch (widget) {
			case WID_TP_COST: return &_settings_client.gui.track_planner_cost;
			case WID_TP_TERRAFORM: return &_settings_client.gui.track_planner_terraform;
			case WID_TP_SPEED: return &_settings_client.gui.track_planner_speed;
			case WID_TP_FLATNESS: return &_settings_client.gui.track_planner_flatness;
			case WID_TP_STRAIGHTNESS: return &_settings_client.gui.track_planner_straightness;
			default: return nullptr;
		}
	}

	/**
	 * Get the setting that belongs to one of the toggle buttons.
	 * @param widget The widget.
	 * @return The setting, or \c nullptr if the widget is not a toggle button.
	 */
	static bool *GetToggleSetting(WidgetID widget)
	{
		switch (widget) {
			case WID_TP_ALLOW_TERRAFORM: return &_settings_client.gui.track_planner_allow_terraform;
			case WID_TP_ALLOW_BRIDGES: return &_settings_client.gui.track_planner_allow_bridges;
			case WID_TP_ALLOW_TUNNELS: return &_settings_client.gui.track_planner_allow_tunnels;
			case WID_TP_ALLOW_CROSSINGS: return &_settings_client.gui.track_planner_allow_crossings;
			default: return nullptr;
		}
	}

	/**
	 * Find the preset that matches the sliders.
	 * @return Index of the preset, or -1.
	 */
	static int GetPreset()
	{
		const GUISettings &gui = _settings_client.gui;
		for (int i = 0; i < static_cast<int>(std::size(_track_planner_presets)); i++) {
			const TrackPlannerPreset &p = _track_planner_presets[i];
			if (p.cost == gui.track_planner_cost && p.terraform == gui.track_planner_terraform && p.speed == gui.track_planner_speed &&
					p.flatness == gui.track_planner_flatness && p.straightness == gui.track_planner_straightness) {
				return i;
			}
		}
		return -1;
	}

	/** Make the buttons match the current state. */
	void UpdateButtons()
	{
		for (uint i = 0; i < TRACK_PLANNER_MAX_TRACKS; i++) this->SetWidgetLoweredState(WID_TP_TRACKS_1 + i, _settings_client.gui.track_planner_tracks == i + 1);
		for (WidgetID widget : {WID_TP_ALLOW_TERRAFORM, WID_TP_ALLOW_BRIDGES, WID_TP_ALLOW_TUNNELS, WID_TP_ALLOW_CROSSINGS}) {
			this->SetWidgetLoweredState(widget, *GetToggleSetting(widget));
		}
		this->SetWidgetDisabledState(WID_TP_SELECT, this->building);
		this->SetWidgetDisabledState(WID_TP_BUILD, this->building || this->planner.GetStatus() != TrackPlanner::Status::Found);
		this->SetWidgetDisabledState(WID_TP_CLEAR, this->start == INVALID_TILE);
		this->SetDirty();
	}

	/** Show the current plan in the viewport. */
	void UpdateHighlight()
	{
		SetPlannedTrackHighlight(this->planner.GetStatus() == TrackPlanner::Status::Found ? &this->planner.GetPlan() : nullptr, this->start);
	}

	/** Start searching, if the route has been selected. */
	void StartPlanning()
	{
		if (this->building) return;

		this->planner.Reset();
		if (this->start != INVALID_TILE && this->end != INVALID_TILE) {
			const GUISettings &gui = _settings_client.gui;
			TrackPlanOptions options;
			options.railtype = _last_built_railtype;
			options.tracks = gui.track_planner_tracks;
			options.cost = gui.track_planner_cost;
			options.terraform = gui.track_planner_terraform;
			options.speed = gui.track_planner_speed;
			options.flatness = gui.track_planner_flatness;
			options.straightness = gui.track_planner_straightness;
			options.allow_terraform = gui.track_planner_allow_terraform;
			options.allow_bridges = gui.track_planner_allow_bridges;
			options.allow_tunnels = gui.track_planner_allow_tunnels;
			options.allow_crossings = gui.track_planner_allow_crossings;
			this->planner.Start(this->start, this->end, options);
		}
		this->UpdateHighlight();
		this->UpdateButtons();
	}

	/** Forget the route. */
	void Clear()
	{
		_track_plan_builder.Stop();
		this->building = false;
		this->start = INVALID_TILE;
		this->end = INVALID_TILE;
		this->StartPlanning();
	}

	/** Start building the plan. */
	void Build()
	{
		/* The game may have changed since the plan was made. */
		if (!this->planner.Revalidate()) {
			this->StartPlanning();
			return;
		}

		{
			AutoRestoreBackup cur_company(_current_company, _local_company);
			if (this->planner.GetPlan().cost > GetAvailableMoneyForCommand()) {
				ShowErrorMessage(GetEncodedString(STR_ERROR_CAN_T_BUILD_PLANNED_TRACK), GetEncodedString(STR_ERROR_NOT_ENOUGH_CASH_REQUIRES_CURRENCY, this->planner.GetPlan().cost), WarningLevel::Info);
				return;
			}
		}

		if (this->IsWidgetLowered(WID_TP_SELECT)) ResetObjectToPlace();
		_track_plan_builder.Start(this->planner.GetPlan(), this->planner.GetOptions().railtype);
		this->building = true;
		this->UpdateButtons();
	}

	void OnRealtimeTick([[maybe_unused]] uint delta_ms) override
	{
		if (this->building) {
			if (!_track_plan_builder.Tick()) {
				this->Clear();
			} else {
				this->SetWidgetDirty(WID_TP_STATUS);
			}
			return;
		}

		if (this->planner.GetStatus() != TrackPlanner::Status::Searching) return;

		auto finish = std::chrono::steady_clock::now() + SEARCH_TIME;
		while (this->planner.Step(SEARCH_STEP) == TrackPlanner::Status::Searching) {
			if (std::chrono::steady_clock::now() >= finish) return;
		}
		this->UpdateHighlight();
		this->UpdateButtons();
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_TP_PRESET) {
			int preset = GetPreset();
			return GetString(preset < 0 ? STR_TRACK_PLANNER_PRESET_CUSTOM : _track_planner_presets[preset].name);
		}
		return this->Window::GetWidgetString(widget, stringid);
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		if (widget == WID_TP_PRESET) {
			for (const TrackPlannerPreset &preset : _track_planner_presets) {
				size.width = std::max(size.width, GetStringBoundingBox(preset.name).width + padding.width);
			}
		} else if (widget == WID_TP_STATUS) {
			size.width = std::max(size.width, GetStringBoundingBox(GetString(STR_TRACK_PLANNER_PLAN_ROUTE, 8888, 888, 888)).width + padding.width);
			size.width = std::max(size.width, GetStringBoundingBox(GetString(STR_TRACK_PLANNER_PLAN_WORKS, 88, 88, 88888)).width + padding.width);
			size.height = 3 * GetCharacterHeight(FontSize::Normal) + padding.height;
		} else if (GetSliderSetting(widget) != nullptr) {
			size.width = std::max<uint>(size.width, ScaleGUITrad(120));
			size.height = std::max<uint>(size.height, GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.framerect.Vertical());
		}
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (const uint8_t *setting = GetSliderSetting(widget); setting != nullptr) {
			DrawSliderWidget(r, Colours::DarkGreen, Colours::Grey, TextColour::Black, 0, TRACK_PLANNER_MAX_WEIGHT, 0, *setting, nullptr);
			return;
		}
		if (widget != WID_TP_STATUS) return;

		Rect tr = r.Shrink(WidgetDimensions::scaled.framerect);
		if (this->building) {
			DrawStringMultiLine(tr, GetString(STR_TRACK_PLANNER_STATUS_BUILDING, _track_plan_builder.GetProgress()));
			return;
		}

		switch (this->planner.GetStatus()) {
			case TrackPlanner::Status::Idle:
				DrawStringMultiLine(tr, !this->IsWidgetLowered(WID_TP_SELECT) ? STR_TRACK_PLANNER_STATUS_IDLE :
						this->start == INVALID_TILE ? STR_TRACK_PLANNER_STATUS_SELECT_START : STR_TRACK_PLANNER_STATUS_SELECT_END);
				break;

			case TrackPlanner::Status::Searching: DrawStringMultiLine(tr, STR_TRACK_PLANNER_STATUS_SEARCHING); break;
			case TrackPlanner::Status::NoRoute: DrawStringMultiLine(tr, STR_TRACK_PLANNER_STATUS_NO_ROUTE); break;
			case TrackPlanner::Status::TooComplex: DrawStringMultiLine(tr, STR_TRACK_PLANNER_STATUS_TOO_COMPLEX); break;

			case TrackPlanner::Status::Found: {
				const TrackPlan &plan = this->planner.GetPlan();
				int line = GetCharacterHeight(FontSize::Normal);
				DrawString(tr, GetString(STR_TRACK_PLANNER_PLAN_COST, plan.cost));
				tr.top += line;
				DrawString(tr, GetString(STR_TRACK_PLANNER_PLAN_ROUTE, plan.length, plan.curves, plan.slopes));
				tr.top += line;
				DrawString(tr, GetString(STR_TRACK_PLANNER_PLAN_WORKS, plan.bridges, plan.tunnels, plan.terraforming));
				break;
			}
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (uint8_t *setting = GetSliderSetting(widget); setting != nullptr) {
			if (ClickSliderWidget(this->GetWidget<NWidgetBase>(widget)->GetCurrentRect(), pt, 0, TRACK_PLANNER_MAX_WEIGHT, 0, *setting)) this->StartPlanning();
			if (click_count > 0) this->mouse_capture_widget = widget;
			return;
		}
		if (bool *setting = GetToggleSetting(widget); setting != nullptr) {
			*setting = !*setting;
			SndClickBeep();
			this->StartPlanning();
			this->UpdateButtons();
			return;
		}

		switch (widget) {
			case WID_TP_TRACKS_1:
			case WID_TP_TRACKS_2:
			case WID_TP_TRACKS_3:
			case WID_TP_TRACKS_4:
				_settings_client.gui.track_planner_tracks = widget - WID_TP_TRACKS_1 + 1;
				SndClickBeep();
				this->StartPlanning();
				this->UpdateButtons();
				break;

			case WID_TP_PRESET: {
				DropDownList list;
				for (int i = 0; i < static_cast<int>(std::size(_track_planner_presets)); i++) list.push_back(MakeDropDownListStringItem(_track_planner_presets[i].name, i));
				ShowDropDownList(this, std::move(list), GetPreset(), widget);
				break;
			}

			case WID_TP_SELECT:
				HandlePlacePushButton(this, WID_TP_SELECT, GetRailTypeInfo(_last_built_railtype)->cursor.autorail, HT_RECT);
				if (this->IsWidgetLowered(WID_TP_SELECT)) {
					this->start = INVALID_TILE;
					this->end = INVALID_TILE;
					this->StartPlanning();
				}
				this->UpdateButtons();
				break;

			case WID_TP_BUILD:
				SndClickBeep();
				this->Build();
				break;

			case WID_TP_CLEAR:
				SndClickBeep();
				if (this->IsWidgetLowered(WID_TP_SELECT)) ResetObjectToPlace();
				this->Clear();
				break;
		}
	}

	void OnDropdownSelect(WidgetID widget, int index, int) override
	{
		if (widget != WID_TP_PRESET || !IsInsideMM(index, 0, std::size(_track_planner_presets))) return;

		const TrackPlannerPreset &preset = _track_planner_presets[index];
		_settings_client.gui.track_planner_cost = preset.cost;
		_settings_client.gui.track_planner_terraform = preset.terraform;
		_settings_client.gui.track_planner_speed = preset.speed;
		_settings_client.gui.track_planner_flatness = preset.flatness;
		_settings_client.gui.track_planner_straightness = preset.straightness;
		this->StartPlanning();
		this->UpdateButtons();
	}

	void OnPlaceObject([[maybe_unused]] Point pt, TileIndex tile) override
	{
		if (this->building) return;

		if (this->start == INVALID_TILE) {
			this->start = tile;
			this->UpdateHighlight();
			this->UpdateButtons();
			return;
		}

		this->end = tile;
		ResetObjectToPlace();
		this->StartPlanning();
	}

	void OnPlaceObjectAbort() override
	{
		this->RaiseWidget(WID_TP_SELECT);
		if (this->end == INVALID_TILE) {
			this->start = INVALID_TILE;
			this->UpdateHighlight();
		}
		this->UpdateButtons();
	}
};

/** Widgets of the track planner window. */
static constexpr std::initializer_list<NWidgetPart> _nested_track_planner_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::DarkGreen),
		NWidget(WWT_CAPTION, Colours::DarkGreen, WID_TP_CAPTION), SetStringTip(STR_TRACK_PLANNER_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_STICKYBOX, Colours::DarkGreen),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::DarkGreen),
		NWidget(NWID_VERTICAL), SetPIP(0, WidgetDimensions::unscaled.vsep_normal, 0), SetPadding(WidgetDimensions::unscaled.framerect),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_TEXT, Colours::Invalid), SetStringTip(STR_TRACK_PLANNER_TRACKS), SetFill(1, 1), SetPadding(0, 4, 0, 0),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TP_TRACKS_1), SetMinimalSize(20, 12), SetStringTip(STR_BLACK_1, STR_TRACK_PLANNER_TRACKS_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TP_TRACKS_2), SetMinimalSize(20, 12), SetStringTip(STR_BLACK_2, STR_TRACK_PLANNER_TRACKS_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TP_TRACKS_3), SetMinimalSize(20, 12), SetStringTip(STR_BLACK_3, STR_TRACK_PLANNER_TRACKS_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TP_TRACKS_4), SetMinimalSize(20, 12), SetStringTip(STR_BLACK_4, STR_TRACK_PLANNER_TRACKS_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_TEXT, Colours::Invalid), SetStringTip(STR_TRACK_PLANNER_PRESET), SetFill(1, 1), SetPadding(0, 4, 0, 0),
				NWidget(WWT_DROPDOWN, Colours::Grey, WID_TP_PRESET), SetToolTip(STR_TRACK_PLANNER_PRESET_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_TEXT, Colours::Invalid), SetStringTip(STR_TRACK_PLANNER_COST), SetFill(1, 1), SetPadding(0, 4, 0, 0),
				NWidget(WWT_EMPTY, Colours::Invalid, WID_TP_COST), SetFill(0, 1), SetToolTip(STR_TRACK_PLANNER_COST_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_TEXT, Colours::Invalid), SetStringTip(STR_TRACK_PLANNER_TERRAFORM), SetFill(1, 1), SetPadding(0, 4, 0, 0),
				NWidget(WWT_EMPTY, Colours::Invalid, WID_TP_TERRAFORM), SetFill(0, 1), SetToolTip(STR_TRACK_PLANNER_TERRAFORM_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_TEXT, Colours::Invalid), SetStringTip(STR_TRACK_PLANNER_SPEED), SetFill(1, 1), SetPadding(0, 4, 0, 0),
				NWidget(WWT_EMPTY, Colours::Invalid, WID_TP_SPEED), SetFill(0, 1), SetToolTip(STR_TRACK_PLANNER_SPEED_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_TEXT, Colours::Invalid), SetStringTip(STR_TRACK_PLANNER_FLATNESS), SetFill(1, 1), SetPadding(0, 4, 0, 0),
				NWidget(WWT_EMPTY, Colours::Invalid, WID_TP_FLATNESS), SetFill(0, 1), SetToolTip(STR_TRACK_PLANNER_FLATNESS_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_TEXT, Colours::Invalid), SetStringTip(STR_TRACK_PLANNER_STRAIGHTNESS), SetFill(1, 1), SetPadding(0, 4, 0, 0),
				NWidget(WWT_EMPTY, Colours::Invalid, WID_TP_STRAIGHTNESS), SetFill(0, 1), SetToolTip(STR_TRACK_PLANNER_STRAIGHTNESS_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TP_ALLOW_TERRAFORM), SetFill(1, 0), SetStringTip(STR_TRACK_PLANNER_ALLOW_TERRAFORM, STR_TRACK_PLANNER_ALLOW_TERRAFORM_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TP_ALLOW_BRIDGES), SetFill(1, 0), SetStringTip(STR_TRACK_PLANNER_ALLOW_BRIDGES, STR_TRACK_PLANNER_ALLOW_BRIDGES_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TP_ALLOW_CROSSINGS), SetFill(1, 0), SetStringTip(STR_TRACK_PLANNER_ALLOW_CROSSINGS, STR_TRACK_PLANNER_ALLOW_CROSSINGS_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TP_ALLOW_TUNNELS), SetFill(1, 0), SetStringTip(STR_TRACK_PLANNER_ALLOW_TUNNELS, STR_TRACK_PLANNER_ALLOW_TUNNELS_TOOLTIP),
			EndContainer(),
		EndContainer(),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::DarkGreen, WID_TP_STATUS), SetPadding(0), SetFill(1, 0),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_TEXTBTN, Colours::DarkGreen, WID_TP_SELECT), SetFill(1, 0), SetStringTip(STR_TRACK_PLANNER_SELECT, STR_TRACK_PLANNER_SELECT_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_TP_BUILD), SetFill(1, 0), SetStringTip(STR_TRACK_PLANNER_BUILD, STR_TRACK_PLANNER_BUILD_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_TP_CLEAR), SetFill(1, 0), SetStringTip(STR_TRACK_PLANNER_CLEAR, STR_TRACK_PLANNER_CLEAR_TOOLTIP),
	EndContainer(),
};

/** Window definition of the track planner window. */
static WindowDesc _track_planner_desc(
	WindowPosition::Automatic, "track_planner", 0, 0,
	WindowClass::TrackPlanner, WindowClass::None,
	WindowDefaultFlag::Construction,
	_nested_track_planner_widgets
);

/** Open the track planner, or bring it to the front. */
void ShowTrackPlannerWindow()
{
	if (!Company::IsValidID(_local_company)) return;
	AllocateWindowDescFront<TrackPlannerWindow>(_track_planner_desc, TransportType::Rail);
}
