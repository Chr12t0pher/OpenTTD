/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_gui.cpp User interface of dispatch pools. */

#include "stdafx.h"
#include "cargotype.h"
#include "command_func.h"
#include "company_func.h"
#include "core/string_consumer.hpp"
#include "depot_base.h"
#include "depot_map.h"
#include "dispatch_base.h"
#include "dispatch_cmd.h"
#include "dispatch_func.h"
#include "dispatch_gui.h"
#include "dropdown_func.h"
#include "gfx_func.h"
#include "group.h"
#include "industry.h"
#include "station_base.h"
#include "strings_func.h"
#include "textbuf_gui.h"
#include "tilehighlight_func.h"
#include "timer/timer.h"
#include "timer/timer_window.h"
#include "train.h"
#include "viewport_func.h"
#include "zoom_func.h"
#include "window_func.h"
#include "window_gui.h"

#include "widgets/dispatch_widget.h"

#include "table/sprites.h"
#include "table/strings.h"

#include "safeguards.h"

static constexpr std::initializer_list<NWidgetPart> _nested_dispatch_pool_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_DP_CAPTION),
		NWidget(WWT_SHADEBOX, Colours::Grey),
		NWidget(WWT_DEFSIZEBOX, Colours::Grey),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_TEXTBTN, Colours::Grey, WID_DP_ENABLE), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_ENABLE_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_DELETE), SetFill(1, 0), SetResize(1, 0), SetStringTip(STR_DISPATCH_POOL_DELETE, STR_DISPATCH_POOL_DELETE_TOOLTIP),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_DROPDOWN, Colours::Grey, WID_DP_CARGO), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_CARGO_TOOLTIP),
		NWidget(WWT_TEXTBTN, Colours::Grey, WID_DP_DROPOFF), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_DROPOFF_TOOLTIP),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_DROPDOWN, Colours::Grey, WID_DP_DROPOFF_ACTION), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_DROPOFF_ACTION_TOOLTIP),
		NWidget(WWT_DROPDOWN, Colours::Grey, WID_DP_SPARE_ACTION), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_SPARE_ACTION_TOOLTIP),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_DROPDOWN, Colours::Grey, WID_DP_DEPOT), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_DEPOT_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_MIN_LOAD), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_MIN_LOAD_TOOLTIP),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_MAX_WAIT), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_MAX_WAIT_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_MAX_LOAD_TIME), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_MAX_LOAD_TIME_TOOLTIP),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_CARGO_WEIGHT), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_CARGO_WEIGHT_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_WAITING_WEIGHT), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_WAITING_WEIGHT_TOOLTIP),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_DISTANCE_WEIGHT), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_DISTANCE_WEIGHT_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_PRIORITY_WEIGHT), SetFill(1, 0), SetResize(1, 0), SetToolTip(STR_DISPATCH_POOL_PRIORITY_WEIGHT_TOOLTIP),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::Grey, WID_DP_HEADER), SetFill(1, 0), SetResize(1, 0), EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_MATRIX, Colours::Grey, WID_DP_PICKUPS), SetFill(1, 1), SetResize(1, 1), SetMatrixDataTip(1, 0, STR_DISPATCH_POOL_PICKUPS_TOOLTIP), SetScrollbar(WID_DP_SCROLLBAR),
		NWidget(NWID_VSCROLLBAR, Colours::Grey, WID_DP_SCROLLBAR),
	EndContainer(),
	NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
		NWidget(WWT_TEXTBTN, Colours::Grey, WID_DP_ADD_PICKUP), SetFill(1, 0), SetResize(1, 0), SetStringTip(STR_DISPATCH_POOL_ADD_PICKUP, STR_DISPATCH_POOL_ADD_PICKUP_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_REMOVE_PICKUP), SetFill(1, 0), SetResize(1, 0), SetStringTip(STR_DISPATCH_POOL_REMOVE_PICKUP, STR_DISPATCH_POOL_REMOVE_PICKUP_TOOLTIP),
		NWidget(WWT_DROPDOWN, Colours::Grey, WID_DP_PRIORITY), SetFill(1, 0), SetResize(1, 0), SetStringTip(STR_DISPATCH_POOL_PRIORITY, STR_DISPATCH_POOL_PRIORITY_TOOLTIP),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_DP_MAX_TRAINS), SetFill(1, 0), SetResize(1, 0), SetStringTip(STR_DISPATCH_POOL_MAX_TRAINS, STR_DISPATCH_POOL_MAX_TRAINS_TOOLTIP),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PANEL, Colours::Grey, WID_DP_STATUS), SetFill(1, 0), SetResize(1, 0), EndContainer(),
		NWidget(WWT_RESIZEBOX, Colours::Grey),
	EndContainer(),
};

static constexpr StringID _dispatch_priority_strings[] = {
	STR_DISPATCH_PRIORITY_LOW,
	STR_DISPATCH_PRIORITY_NORMAL,
	STR_DISPATCH_PRIORITY_HIGH,
};
static_assert(std::size(_dispatch_priority_strings) == to_underlying(DispatchPriority::End));

static constexpr StringID _dispatch_dropoff_action_strings[] = {
	STR_DISPATCH_DROPOFF_ACTION_TRANSFER,
	STR_DISPATCH_DROPOFF_ACTION_UNLOAD,
};
static_assert(std::size(_dispatch_dropoff_action_strings) == to_underlying(DispatchDropoffAction::End));

static constexpr StringID _dispatch_spare_action_strings[] = {
	STR_DISPATCH_SPARE_ACTION_PICKUP,
	STR_DISPATCH_SPARE_ACTION_DEPOT,
};
static_assert(std::size(_dispatch_spare_action_strings) == to_underlying(DispatchSpareAction::End));

static constexpr StringID _dispatch_depot_strings[] = {
	STR_DISPATCH_DEPOT_NEAREST,
	STR_DISPATCH_DEPOT_CHOOSE,
};

/**
 * Get the rail station of the local company at a tile.
 * @param tile The tile.
 * @return The station, or \c nullptr.
 */
static const Station *GetDispatchStationFromTile(TileIndex tile)
{
	const Station *st = nullptr;
	if (IsTileType(tile, TileType::Station)) {
		st = Station::GetByTile(tile);
	} else if (IsTileType(tile, TileType::Industry)) {
		st = Industry::GetByTile(tile)->neutral_station;
	}
	return st;
}

/**
 * Describe the last decision of the dispatcher for a train.
 * @param v The train, a member of a pool.
 * @return The description.
 */
std::string GetDispatchReasonString(const Vehicle *v)
{
	const DispatchJob &job = Train::From(v)->dispatch;
	const DispatchPool *pool = DispatchPool::Get(job.pool);
	const uint64_t days = job.reason_age / Ticks::DAY_TICKS;

	switch (job.reason) {
		case DispatchReasonType::Normal: return GetString(STR_DISPATCH_REASON_NORMAL, job.pickup, pool->cargo, job.reason_unclaimed, days, job.reason_distance);
		case DispatchReasonType::Overdue: return GetString(STR_DISPATCH_REASON_OVERDUE, job.pickup, days);
		case DispatchReasonType::Bootstrap: return GetString(STR_DISPATCH_REASON_BOOTSTRAP, job.pickup);
		case DispatchReasonType::Standby: return GetString(STR_DISPATCH_REASON_STANDBY, job.pickup, pool->policy.min_load);
		case DispatchReasonType::NoPickup: return GetString(STR_DISPATCH_REASON_NO_PICKUP, pool->policy.min_load);
		case DispatchReasonType::CannotCarry: return GetString(STR_DISPATCH_REASON_CANNOT_CARRY, CargoSpec::Get(pool->cargo)->name);
		case DispatchReasonType::MixedCargo: return GetString(STR_DISPATCH_REASON_MIXED_CARGO);
		case DispatchReasonType::NoDepot: return GetString(STR_DISPATCH_REASON_NO_DEPOT);
		case DispatchReasonType::None: break;
	}
	return GetString(job.phase == DispatchPhase::ToDropoff ? STR_DISPATCH_REASON_DELIVERING : STR_DISPATCH_REASON_NONE);
}

/** Window to configure and watch a dispatch pool. */
struct DispatchPoolWindow : Window {
private:
	/** Columns of the pickup list. */
	enum class Column : uint8_t {
		Station,
		Waiting,
		Claimed,
		Trains,
		LastService,
		Status,
		Priority,
		MaxTrains,
		End,
	};

	static constexpr StringID COLUMN_TITLES[] = {
		STR_DISPATCH_COLUMN_STATION,
		STR_DISPATCH_COLUMN_WAITING,
		STR_DISPATCH_COLUMN_CLAIMED,
		STR_DISPATCH_COLUMN_TRAINS,
		STR_DISPATCH_COLUMN_LAST_SERVICE,
		STR_DISPATCH_COLUMN_STATUS,
		STR_DISPATCH_COLUMN_PRIORITY,
		STR_DISPATCH_COLUMN_MAX_TRAINS,
	};
	static_assert(std::size(COLUMN_TITLES) == to_underlying(Column::End));

	static constexpr uint STATUS_LINES = 4; ///< Lines in the summary, including one for the warning.

	std::array<uint, to_underlying(Column::End)> column_width{}; ///< Width of all columns but the first, which takes the rest.
	Scrollbar *vscroll = nullptr;
	StationID selected = StationID::Invalid(); ///< Selected pickup.
	WidgetID query_widget = INVALID_WIDGET; ///< For which widget a number is being asked.
	WidgetID place_widget = INVALID_WIDGET; ///< For which widget a tile is being selected.
	bool had_pool = false; ///< Whether the pool existed at some time.

	/**
	 * Get the pool this window is about.
	 * @return The pool, or \c nullptr when it is not there (yet).
	 */
	const DispatchPool *GetPool() const { return DispatchPool::GetByGroup(static_cast<GroupID>(this->window_number)); }

	/**
	 * Get the numeric setting changed by a widget.
	 * @param widget The widget.
	 * @return The setting, or DispatchSetting::End.
	 */
	static DispatchSetting GetSetting(WidgetID widget)
	{
		switch (widget) {
			case WID_DP_MIN_LOAD: return DispatchSetting::MinLoad;
			case WID_DP_MAX_WAIT: return DispatchSetting::MaxWait;
			case WID_DP_MAX_LOAD_TIME: return DispatchSetting::MaxLoadTime;
			case WID_DP_CARGO_WEIGHT: return DispatchSetting::CargoWeight;
			case WID_DP_WAITING_WEIGHT: return DispatchSetting::WaitingWeight;
			case WID_DP_DISTANCE_WEIGHT: return DispatchSetting::DistanceWeight;
			case WID_DP_PRIORITY_WEIGHT: return DispatchSetting::PriorityWeight;
			default: return DispatchSetting::End;
		}
	}

	/**
	 * Get the value of a numeric setting, in the unit shown to the player.
	 * @param policy The settings.
	 * @param setting The setting.
	 * @return The value.
	 */
	static uint GetSettingValue(const DispatchPolicy &policy, DispatchSetting setting)
	{
		switch (setting) {
			case DispatchSetting::MinLoad: return policy.min_load;
			case DispatchSetting::MaxWait: return static_cast<uint>(policy.max_wait / Ticks::DAY_TICKS);
			case DispatchSetting::MaxLoadTime: return static_cast<uint>(policy.max_load_time / Ticks::DAY_TICKS);
			case DispatchSetting::CargoWeight: return policy.cargo_weight;
			case DispatchSetting::WaitingWeight: return policy.waiting_weight;
			case DispatchSetting::DistanceWeight: return policy.distance_weight;
			case DispatchSetting::PriorityWeight: return policy.priority_weight;
			default: NOT_REACHED();
		}
	}

	/** Update the state of all widgets to match the pool. */
	void UpdateWidgets()
	{
		const DispatchPool *pool = this->GetPool();
		if (pool != nullptr) this->had_pool = true;
		if (pool == nullptr || pool->GetPickup(this->selected) == nullptr) this->selected = StationID::Invalid();
		this->vscroll->SetCount(pool == nullptr ? 0 : pool->pickups.size());

		const bool disabled = pool == nullptr || this->owner != _local_company;
		for (WidgetID widget = WID_DP_ENABLE; widget <= WID_DP_SPARE_ACTION; widget++) this->SetWidgetDisabledState(widget, disabled);
		this->SetWidgetDisabledState(WID_DP_CARGO, disabled || pool->enabled);
		this->SetWidgetDisabledState(WID_DP_ADD_PICKUP, disabled);
		this->SetWidgetsDisabledState(disabled || this->selected == StationID::Invalid(), WID_DP_REMOVE_PICKUP, WID_DP_PRIORITY, WID_DP_MAX_TRAINS);
		this->SetWidgetLoweredState(WID_DP_ENABLE, pool != nullptr && pool->enabled);
	}

	/**
	 * Draw one line of the pickup list.
	 * @param r Area of the line.
	 * @param texts Text for each column.
	 * @param colour Colour of the text.
	 * @param status_colour Colour of the status column.
	 */
	void DrawColumns(Rect r, const std::array<std::string, to_underlying(Column::End)> &texts, TextColour colour, TextColour status_colour) const
	{
		const bool rtl = _current_text_dir == TD_RTL;
		for (size_t i = texts.size() - 1; i > 0; i--) {
			const Column column = static_cast<Column>(i);
			const bool number = column != Column::Status && column != Column::Priority;
			DrawString(r.WithWidth(this->column_width[i], !rtl), texts[i], column == Column::Status ? status_colour : colour, number ? AlignmentH::End : AlignmentH::Start);
			r = r.Indent(this->column_width[i] + WidgetDimensions::scaled.hsep_wide, !rtl);
		}
		DrawString(r, texts[0], colour);
	}

	/**
	 * Draw the visible part of the pickup list.
	 * @param r Area of the widget.
	 */
	void DrawPickups(const Rect &r) const
	{
		const DispatchPool *pool = this->GetPool();
		if (pool == nullptr) return;

		const std::vector<DispatchPickupStatus> status = GetDispatchPickupStatus(*pool);
		Rect line = r.WithHeight(this->resize.step_height).Shrink(WidgetDimensions::scaled.framerect);
		auto [first, last] = this->vscroll->GetVisibleRangeIterators(pool->pickups);
		for (auto it = first; it != last; ++it) {
			const DispatchPickupStatus &s = status[it - std::begin(pool->pickups)];
			const TimerGameTick::TickCounter age = TimerGameTick::counter - it->last_service_tick;

			StringID status_string = STR_DISPATCH_STATUS_OK;
			TextColour status_colour = TextColour::Green;
			if (s.unreachable) {
				status_string = STR_DISPATCH_STATUS_UNREACHABLE;
				status_colour = TextColour::Red;
			} else if (age >= pool->policy.max_wait) {
				status_string = STR_DISPATCH_STATUS_OVERDUE;
				status_colour = TextColour::Orange;
			}

			this->DrawColumns(line, {
				GetString(STR_STATION_NAME, it->station),
				GetString(STR_JUST_COMMA, s.waiting),
				GetString(STR_JUST_COMMA, s.claimed),
				GetString(STR_JUST_COMMA, s.assigned),
				GetString(STR_DISPATCH_DAYS, age / Ticks::DAY_TICKS),
				GetString(status_string),
				GetString(_dispatch_priority_strings[to_underlying(it->priority)]),
				it->max_trains == 0 ? GetString(STR_DISPATCH_NO_LIMIT) : GetString(STR_JUST_COMMA, it->max_trains),
			}, it->station == this->selected ? TextColour::White : TextColour::Black, status_colour);
			line = line.Translate(0, this->resize.step_height);
		}
	}

	/**
	 * Draw the summary of the trains in the pool.
	 * @param r Area of the widget.
	 */
	void DrawStatus(const Rect &r) const
	{
		const DispatchPool *pool = this->GetPool();
		if (pool == nullptr) return;

		Rect line = r.Shrink(WidgetDimensions::scaled.framerect);
		if (!pool->enabled) {
			DrawStringMultiLine(line, STR_DISPATCH_POOL_HELP, TextColour::Black);
			return;
		}

		uint travelling = 0;
		uint loading = 0;
		uint standby = 0;
		uint delivering = 0;
		uint idle = 0;
		bool no_depot = false;
		for (VehicleID id : pool->members) {
			const DispatchJob &job = Train::Get(id)->dispatch;
			no_depot |= job.reason == DispatchReasonType::NoDepot && job.phase == DispatchPhase::Idle;
			switch (job.phase) {
				case DispatchPhase::ToPickup: (job.standby ? standby : travelling)++; break;
				case DispatchPhase::Loading: (job.standby ? standby : loading)++; break;
				case DispatchPhase::ToDropoff: delivering++; break;
				default: idle++; break;
			}
		}

		DrawString(line, GetString(STR_DISPATCH_POOL_MEMBERS, pool->members.size()));
		line.top += GetCharacterHeight(FontSize::Normal);
		DrawString(line, GetString(STR_DISPATCH_POOL_MEMBERS_WORKING, travelling, loading, delivering));
		line.top += GetCharacterHeight(FontSize::Normal);
		DrawString(line, GetString(STR_DISPATCH_POOL_MEMBERS_SPARE, standby, idle));
		line.top += GetCharacterHeight(FontSize::Normal);
		if (no_depot) DrawString(line, STR_DISPATCH_POOL_NO_DEPOT);
	}

	/**
	 * Switch on the pool of a window.
	 * @param w The window.
	 * @param confirmed Whether the player agreed.
	 */
	static void EnableCallback(Window *w, bool confirmed)
	{
		const DispatchPool *pool = static_cast<DispatchPoolWindow *>(w)->GetPool();
		if (confirmed && pool != nullptr) Command<Commands::SetDispatchPoolEnabled>::Post(STR_ERROR_DISPATCH_CAN_T_ENABLE, pool->index, true);
	}

	/**
	 * Delete the pool of a window.
	 * @param w The window.
	 * @param confirmed Whether the player agreed.
	 */
	static void DeleteCallback(Window *w, bool confirmed)
	{
		const DispatchPool *pool = static_cast<DispatchPoolWindow *>(w)->GetPool();
		if (confirmed && pool != nullptr) Command<Commands::DeleteDispatchPool>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index);
	}

	/**
	 * Handle a click on the button to switch the pool on or off.
	 * @param pool The pool.
	 */
	void OnClickEnable(const DispatchPool &pool)
	{
		if (pool.enabled) {
			Command<Commands::SetDispatchPoolEnabled>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool.index, false);
			return;
		}

		bool has_orders = false;
		for (const Train *v : Train::Iterate()) {
			if (v->IsFrontEngine() && v->group_id == pool.group && v->GetNumOrders() != 0) has_orders = true;
		}
		if (has_orders) {
			ShowQuery(GetEncodedString(STR_DISPATCH_QUERY_ENABLE_CAPTION), GetEncodedString(STR_DISPATCH_QUERY_ENABLE_TEXT), this, EnableCallback);
		} else {
			EnableCallback(this, true);
		}
	}

	/**
	 * Start or stop selecting a tile on the map.
	 * @param widget The widget for which the tile is selected.
	 */
	void SelectTile(WidgetID widget)
	{
		if (this->place_widget == widget) {
			ResetObjectToPlace();
			return;
		}
		/* This aborts a selection for another widget. */
		SetObjectToPlaceWnd(ANIMCURSOR_PICKSTATION, PAL_NONE, HT_RECT, this);
		this->place_widget = widget;
		this->LowerWidget(widget);
		this->SetWidgetDirty(widget);
	}

public:
	DispatchPoolWindow(WindowDesc &desc, WindowNumber window_number) : Window(desc)
	{
		this->CreateNestedTree();
		this->vscroll = this->GetScrollbar(WID_DP_SCROLLBAR);
		this->FinishInitNested(window_number);
		this->owner = Group::Get(static_cast<GroupID>(window_number))->owner;
		this->UpdateWidgets();
	}

	void OnInit() override
	{
		const uint64_t max_number = GetParamMaxValue(99999);
		const std::string max_texts[] = {
			{},
			GetString(STR_JUST_COMMA, max_number),
			GetString(STR_JUST_COMMA, max_number),
			GetString(STR_JUST_COMMA, GetParamMaxValue(999)),
			GetString(STR_DISPATCH_DAYS, GetParamMaxValue(9999)),
			{},
			{},
			GetString(STR_DISPATCH_NO_LIMIT),
		};
		static_assert(std::size(max_texts) == to_underlying(Column::End));
		for (size_t i = 0; i < this->column_width.size(); i++) {
			this->column_width[i] = std::max(GetStringBoundingBox(COLUMN_TITLES[i]).width, GetStringBoundingBox(max_texts[i]).width);
		}
		uint &status = this->column_width[to_underlying(Column::Status)];
		for (StringID str : {STR_DISPATCH_STATUS_OK, STR_DISPATCH_STATUS_OVERDUE, STR_DISPATCH_STATUS_UNREACHABLE}) status = std::max(status, GetStringBoundingBox(str).width);
		uint &priority = this->column_width[to_underlying(Column::Priority)];
		for (StringID str : _dispatch_priority_strings) priority = std::max(priority, GetStringBoundingBox(str).width);
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		switch (widget) {
			case WID_DP_HEADER:
			case WID_DP_PICKUPS: {
				uint width = ScaleSpriteTrad(170) + WidgetDimensions::scaled.framerect.Horizontal();
				for (size_t i = 1; i < this->column_width.size(); i++) width += this->column_width[i] + WidgetDimensions::scaled.hsep_wide;
				size.width = std::max(size.width, width);

				const uint line_height = GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.framerect.Vertical();
				if (widget == WID_DP_PICKUPS) {
					fill.height = resize.height = line_height;
					size.height = 5 * line_height;
				} else {
					size.height = line_height;
				}
				break;
			}

			case WID_DP_STATUS:
				size.height = STATUS_LINES * GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.framerect.Vertical();
				break;
		}
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_DP_CAPTION) return GetString(STR_DISPATCH_POOL_CAPTION, static_cast<GroupID>(this->window_number));

		const DispatchPool *pool = this->GetPool();
		static const DispatchPolicy default_policy{};
		const DispatchPolicy &policy = pool == nullptr ? default_policy : pool->policy;

		switch (widget) {
			case WID_DP_ENABLE:
				return GetString(pool != nullptr && pool->enabled ? STR_DISPATCH_POOL_ON : STR_DISPATCH_POOL_OFF);

			case WID_DP_CARGO:
				if (pool == nullptr || !IsValidCargoType(pool->cargo)) return GetString(STR_DISPATCH_POOL_NO_CARGO);
				return GetString(STR_DISPATCH_POOL_CARGO, CargoSpec::Get(pool->cargo)->name);

			case WID_DP_DROPOFF:
				if (pool == nullptr || pool->dropoff == StationID::Invalid()) return GetString(STR_DISPATCH_POOL_NO_DROPOFF);
				return GetString(STR_DISPATCH_POOL_DROPOFF, pool->dropoff);

			case WID_DP_DEPOT:
				if (pool == nullptr || pool->idle_depot == DepotID::Invalid()) return GetString(STR_DISPATCH_POOL_DEPOT_NEAREST);
				return GetString(STR_DISPATCH_POOL_DEPOT, VehicleType::Train, pool->idle_depot);

			case WID_DP_DROPOFF_ACTION: return GetString(STR_DISPATCH_POOL_DROPOFF_ACTION, _dispatch_dropoff_action_strings[to_underlying(policy.dropoff_action)]);
			case WID_DP_SPARE_ACTION: return GetString(STR_DISPATCH_POOL_SPARE_ACTION, _dispatch_spare_action_strings[to_underlying(policy.spare_action)]);
			case WID_DP_MIN_LOAD: return GetString(STR_DISPATCH_POOL_MIN_LOAD, policy.min_load);
			case WID_DP_MAX_WAIT: return GetString(STR_DISPATCH_POOL_MAX_WAIT, policy.max_wait / Ticks::DAY_TICKS);
			case WID_DP_MAX_LOAD_TIME: return GetString(STR_DISPATCH_POOL_MAX_LOAD_TIME, policy.max_load_time / Ticks::DAY_TICKS);
			case WID_DP_CARGO_WEIGHT: return GetString(STR_DISPATCH_POOL_CARGO_WEIGHT, policy.cargo_weight);
			case WID_DP_WAITING_WEIGHT: return GetString(STR_DISPATCH_POOL_WAITING_WEIGHT, policy.waiting_weight);
			case WID_DP_DISTANCE_WEIGHT: return GetString(STR_DISPATCH_POOL_DISTANCE_WEIGHT, policy.distance_weight);
			case WID_DP_PRIORITY_WEIGHT: return GetString(STR_DISPATCH_POOL_PRIORITY_WEIGHT, policy.priority_weight);
			default: return this->Window::GetWidgetString(widget, stringid);
		}
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		switch (widget) {
			case WID_DP_HEADER: {
				std::array<std::string, to_underlying(Column::End)> texts;
				for (size_t i = 0; i < texts.size(); i++) texts[i] = GetString(COLUMN_TITLES[i]);
				/* Leave out the scrollbar next to the list. */
				Rect hr = r.Indent(NWidgetScrollbar::GetVerticalDimension().width, _current_text_dir != TD_RTL);
				this->DrawColumns(hr.Shrink(WidgetDimensions::scaled.framerect), texts, TextColour::Black, TextColour::Black);
				break;
			}

			case WID_DP_PICKUPS: this->DrawPickups(r); break;
			case WID_DP_STATUS: this->DrawStatus(r); break;
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		const DispatchPool *pool = this->GetPool();
		if (pool == nullptr) return;

		switch (widget) {
			case WID_DP_ENABLE:
				this->OnClickEnable(*pool);
				break;

			case WID_DP_DELETE:
				ShowQuery(GetEncodedString(STR_DISPATCH_QUERY_DELETE_CAPTION), GetEncodedString(STR_DISPATCH_QUERY_DELETE_TEXT), this, DeleteCallback);
				break;

			case WID_DP_CARGO: {
				DropDownList list;
				for (const CargoSpec *cs : _sorted_cargo_specs) list.push_back(MakeDropDownListStringItem(cs->name, cs->Index()));
				ShowDropDownList(this, std::move(list), pool->cargo, widget);
				break;
			}

			case WID_DP_DROPOFF:
			case WID_DP_ADD_PICKUP:
				this->SelectTile(widget);
				break;

			case WID_DP_DEPOT:
				ShowDropDownMenu(this, _dispatch_depot_strings, pool->idle_depot == DepotID::Invalid() ? 0 : 1, widget, 0, 0);
				break;

			case WID_DP_DROPOFF_ACTION:
				ShowDropDownMenu(this, _dispatch_dropoff_action_strings, to_underlying(pool->policy.dropoff_action), widget, 0, 0);
				break;

			case WID_DP_SPARE_ACTION:
				ShowDropDownMenu(this, _dispatch_spare_action_strings, to_underlying(pool->policy.spare_action), widget, 0, 0);
				break;

			case WID_DP_PICKUPS: {
				auto it = this->vscroll->GetScrolledItemFromWidget(pool->pickups, pt.y, this, widget);
				const StationID station = it == std::end(pool->pickups) ? StationID::Invalid() : it->station;
				if (station != StationID::Invalid() && (IsCtrlPressed() || (click_count > 1 && station == this->selected))) {
					ScrollMainWindowToTile(Station::Get(station)->xy);
				}
				this->selected = station;
				this->CloseChildWindows();
				this->UpdateWidgets();
				this->SetDirty();
				break;
			}

			case WID_DP_REMOVE_PICKUP:
				Command<Commands::RemoveDispatchPickup>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, this->selected);
				break;

			case WID_DP_PRIORITY:
				ShowDropDownMenu(this, _dispatch_priority_strings, to_underlying(pool->GetPickup(this->selected)->priority), widget, 0, 0);
				break;

			case WID_DP_MAX_TRAINS:
				this->query_widget = widget;
				ShowQueryString(GetString(STR_JUST_INT, pool->GetPickup(this->selected)->max_trains), STR_DISPATCH_QUERY_MAX_TRAINS_CAPTION, 5, this, CS_NUMERAL, {});
				break;

			default: {
				const DispatchSetting setting = GetSetting(widget);
				if (setting == DispatchSetting::End) break;
				const auto [min, max] = GetDispatchSettingRange(setting);
				this->query_widget = widget;
				ShowQueryString(GetString(STR_JUST_INT, GetSettingValue(pool->policy, setting)), min == 0 ? STR_DISPATCH_QUERY_WEIGHT_CAPTION : max == 100 ? STR_DISPATCH_QUERY_PERCENTAGE_CAPTION : STR_DISPATCH_QUERY_DAYS_CAPTION, 5, this, CS_NUMERAL, {});
				break;
			}
		}
	}

	void OnDropdownSelect(WidgetID widget, int index, int) override
	{
		const DispatchPool *pool = this->GetPool();
		if (pool == nullptr) return;

		switch (widget) {
			case WID_DP_CARGO:
				Command<Commands::SetDispatchPoolCargo>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, static_cast<CargoType>(index));
				break;

			case WID_DP_DEPOT:
				if (index != 0) {
					if (this->place_widget != widget) this->SelectTile(widget);
				} else {
					Command<Commands::SetDispatchPoolDepot>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, DepotID::Invalid());
				}
				break;

			case WID_DP_DROPOFF_ACTION:
				Command<Commands::SetDispatchPoolPolicy>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, DispatchSetting::DropoffAction, index);
				break;

			case WID_DP_SPARE_ACTION:
				Command<Commands::SetDispatchPoolPolicy>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, DispatchSetting::SpareAction, index);
				break;

			case WID_DP_PRIORITY:
				if (const DispatchPickup *pickup = pool->GetPickup(this->selected); pickup != nullptr) {
					Command<Commands::ModifyDispatchPickup>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, pickup->station, static_cast<DispatchPriority>(index), pickup->max_trains);
				}
				break;
		}
	}

	void OnQueryTextFinished(std::optional<std::string> str) override
	{
		const DispatchPool *pool = this->GetPool();
		if (pool == nullptr || !str.has_value()) return;
		auto value = ParseInteger(*str, 10, true);
		if (!value.has_value()) return;

		if (this->query_widget == WID_DP_MAX_TRAINS) {
			const DispatchPickup *pickup = pool->GetPickup(this->selected);
			if (pickup == nullptr) return;
			Command<Commands::ModifyDispatchPickup>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, pickup->station, pickup->priority, ClampTo<uint16_t>(*value));
			return;
		}

		const DispatchSetting setting = GetSetting(this->query_widget);
		if (setting == DispatchSetting::End) return;
		const auto [min, max] = GetDispatchSettingRange(setting);
		Command<Commands::SetDispatchPoolPolicy>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, setting, static_cast<uint16_t>(Clamp<uint>(*value, min, max)));
	}

	void OnPlaceObject([[maybe_unused]] Point pt, TileIndex tile) override
	{
		const DispatchPool *pool = this->GetPool();
		if (pool == nullptr) return;

		if (this->place_widget == WID_DP_DEPOT) {
			if (!IsRailDepotTile(tile)) return;
			if (Command<Commands::SetDispatchPoolDepot>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, GetDepotIndex(tile))) ResetObjectToPlace();
			return;
		}

		const Station *st = GetDispatchStationFromTile(tile);
		if (st == nullptr) return;
		if (this->place_widget == WID_DP_DROPOFF) {
			if (Command<Commands::SetDispatchPoolDropoff>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, pool->index, st->index)) ResetObjectToPlace();
		} else {
			/* Usually there are more pickups to add, so keep going. */
			Command<Commands::AddDispatchPickup>::Post(STR_ERROR_DISPATCH_CAN_T_ADD_PICKUP, pool->index, st->index);
		}
	}

	void OnPlaceObjectAbort() override
	{
		if (this->place_widget == INVALID_WIDGET) return;
		this->RaiseWidget(this->place_widget);
		this->SetWidgetDirty(this->place_widget);
		this->place_widget = INVALID_WIDGET;
	}

	void OnResize() override
	{
		this->vscroll->SetCapacityFromWidget(this, WID_DP_PICKUPS);
	}

	/**
	 * Some data on this window has become invalid.
	 * @param data Information about the changed data.
	 * @param gui_scope Whether the call is done from GUI scope. You may not do everything when not in GUI scope. See #InvalidateWindowData() for details.
	 */
	void OnInvalidateData([[maybe_unused]] int data = 0, [[maybe_unused]] bool gui_scope = true) override
	{
		if (gui_scope && this->had_pool && this->GetPool() == nullptr) {
			this->Close();
			return;
		}
		/* Do not wait for GUI scope, as the player might click the list of pickups before that. */
		this->UpdateWidgets();
	}

	/** The amounts of cargo and the times change all the time. */
	const IntervalTimer<TimerWindow> redraw_interval = {std::chrono::seconds(2), [this](auto) {
		this->SetDirty();
	}};
};

static WindowDesc _dispatch_pool_desc(
	WindowPosition::Automatic, "dispatch_pool", 460, 300,
	WindowClass::DispatchPool, WindowClass::None,
	{},
	_nested_dispatch_pool_widgets
);

/**
 * Show the dispatch pool of a group, and create it when the group has none.
 * @param group The group.
 */
void ShowDispatchPoolWindow(GroupID group)
{
	const Group *g = Group::GetIfValid(group);
	if (g == nullptr || g->vehicle_type != VehicleType::Train) return;

	if (DispatchPool::GetByGroup(group) == nullptr) {
		if (g->owner != _local_company) return;
		if (!Command<Commands::CreateDispatchPool>::Post(STR_ERROR_DISPATCH_CAN_T_CHANGE, group)) return;
	}
	AllocateWindowDescFront<DispatchPoolWindow>(_dispatch_pool_desc, group);
}
