/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file speed_heatmap_gui.cpp Window controlling the heatmap of the speed of trains. */

#include "stdafx.h"
#include "speed_heatmap.h"
#include "gfx_func.h"
#include "palette_func.h"
#include "strings_func.h"
#include "window_func.h"
#include "window_gui.h"
#include "zoom_func.h"

#include "widgets/speed_heatmap_widget.h"

#include "table/strings.h"

#include "safeguards.h"

static bool _speed_heatmap_shown = false; ///< Whether the heatmap is shown in the viewports.

/**
 * Check whether the heatmap is shown in the viewports.
 * @return \c true iff the heatmap window is open.
 */
bool IsSpeedHeatmapShown()
{
	return _speed_heatmap_shown;
}

/** Window with the legend of the heatmap. The heatmap is shown in the viewports while it is open. */
struct SpeedHeatmapWindow : Window {
	SpeedHeatmapWindow(WindowDesc &desc, int window_number) : Window(desc)
	{
		this->InitNested(window_number);
		_speed_heatmap_shown = true;
		MarkWholeScreenDirty();
	}

	void Close([[maybe_unused]] int data = 0) override
	{
		_speed_heatmap_shown = false;
		MarkWholeScreenDirty();
		this->Window::Close();
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		if (widget != WID_SH_LEGEND) return;

		uint labels = GetStringBoundingBox(STR_SPEED_HEATMAP_SLOW).width + GetStringBoundingBox(STR_SPEED_HEATMAP_FAST).width + WidgetDimensions::scaled.hsep_wide;
		size.width = std::max(labels, SPEED_HEATMAP_BANDS * ScaleGUITrad(16));
		size.height = 2 * GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.vsep_normal;
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_SH_LEGEND) return;

		const bool rtl = _current_text_dir == TD_RTL;
		const int row_height = GetCharacterHeight(FontSize::Normal);
		const Rect bar = r.WithHeight(row_height);
		for (uint i = 0; i < SPEED_HEATMAP_BANDS; ++i) {
			Rect cell = bar;
			cell.left = r.left + r.Width() * i / SPEED_HEATMAP_BANDS;
			cell.right = r.left + r.Width() * (i + 1) / SPEED_HEATMAP_BANDS - 1;
			GfxFillRect(cell, PC_BLACK);
			GfxFillRect(cell.Shrink(WidgetDimensions::scaled.bevel), GetSpeedHeatmapBandColour(rtl ? SPEED_HEATMAP_BANDS - 1 - i : i));
		}

		const Rect labels = r.WithHeight(row_height, true);
		DrawString(labels, STR_SPEED_HEATMAP_SLOW, TextColour::FromString, AlignmentH::Start);
		DrawString(labels, STR_SPEED_HEATMAP_FAST, TextColour::FromString, AlignmentH::End);
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (widget != WID_SH_RESET) return;

		ResetVisibleSpeedHeatmap();
		MarkWholeScreenDirty();
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_speed_heatmap_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::DarkGreen),
		NWidget(WWT_CAPTION, Colours::DarkGreen), SetStringTip(STR_SPEED_HEATMAP_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_SHADEBOX, Colours::DarkGreen),
		NWidget(WWT_STICKYBOX, Colours::DarkGreen),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::DarkGreen),
		NWidget(WWT_EMPTY, Colours::Invalid, WID_SH_LEGEND), SetFill(1, 0), SetPadding(WidgetDimensions::unscaled.framerect), SetToolTip(STR_SPEED_HEATMAP_LEGEND_TOOLTIP),
	EndContainer(),
	NWidget(WWT_PUSHTXTBTN, Colours::DarkGreen, WID_SH_RESET), SetFill(1, 0), SetStringTip(STR_SPEED_HEATMAP_RESET, STR_SPEED_HEATMAP_RESET_TOOLTIP),
};

/** Window definition for the speed heatmap window. */
static WindowDesc _speed_heatmap_desc(
	WindowPosition::Automatic, "speed_heatmap", 0, 0,
	WindowClass::SpeedHeatmap, WindowClass::None,
	{},
	_nested_speed_heatmap_widgets
);

/** Open the speed heatmap window, which shows the heatmap in the viewports. */
void ShowSpeedHeatmapWindow()
{
	AllocateWindowDescFront<SpeedHeatmapWindow>(_speed_heatmap_desc, 0);
}
