/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file speed_heatmap_widget.h Types related to the speed heatmap widgets. */

#ifndef WIDGETS_SPEED_HEATMAP_WIDGET_H
#define WIDGETS_SPEED_HEATMAP_WIDGET_H

/** Widgets of the #SpeedHeatmapWindow class. */
enum SpeedHeatmapWidgets : WidgetID {
	WID_SH_LEGEND, ///< Legend of the colours.
	WID_SH_RESET, ///< Button to forget the recorded speeds.
};

#endif /* WIDGETS_SPEED_HEATMAP_WIDGET_H */
