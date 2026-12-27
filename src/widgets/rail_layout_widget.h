/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file rail_layout_widget.h Types related to the rail layout widgets. */

#ifndef WIDGETS_RAIL_LAYOUT_WIDGET_H
#define WIDGETS_RAIL_LAYOUT_WIDGET_H

/** Widgets of the #RailLayoutWindow class. */
enum RailLayoutWidgets : WidgetID {
	WID_RL_TYPE_TERMINUS, ///< Select the terminus layout.
	WID_RL_TYPE_RORO, ///< Select the roll-on/roll-off layout.
	WID_RL_TYPE_THROUGH, ///< Select the through station layout.
	WID_RL_PREVIEW, ///< Drawing of the layout.
	WID_RL_SIZE, ///< Text with the size of the layout.
	WID_RL_PLATFORMS, ///< Number of platforms.
	WID_RL_PLATFORMS_DECREASE, ///< Decrease the number of platforms.
	WID_RL_PLATFORMS_INCREASE, ///< Increase the number of platforms.
	WID_RL_LENGTH, ///< Length of the platforms.
	WID_RL_LENGTH_DECREASE, ///< Decrease the length of the platforms.
	WID_RL_LENGTH_INCREASE, ///< Increase the length of the platforms.
	WID_RL_APPROACH, ///< Length of the approach.
	WID_RL_APPROACH_DECREASE, ///< Decrease the length of the approach.
	WID_RL_APPROACH_INCREASE, ///< Increase the length of the approach.
	WID_RL_ROTATE, ///< Rotate the layout.
	WID_RL_LEFT_HAND, ///< Toggle left-hand running.
	WID_RL_FAST, ///< Toggle the fast terminus.
};

#endif /* WIDGETS_RAIL_LAYOUT_WIDGET_H */
