/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file dispatch_widget.h Types related to the dispatch pool widgets. */

#ifndef WIDGETS_DISPATCH_WIDGET_H
#define WIDGETS_DISPATCH_WIDGET_H

/** Widgets of the #DispatchPoolWindow class. */
enum DispatchPoolWidgets : WidgetID {
	WID_DP_CAPTION, ///< Caption of the window.
	WID_DP_ENABLE, ///< Button to switch the pool on or off.
	WID_DP_DELETE, ///< Button to delete the pool.
	WID_DP_CARGO, ///< Dropdown to choose the cargo.
	WID_DP_DROPOFF, ///< Button to choose the drop-off on the map.
	WID_DP_DEPOT, ///< Dropdown to choose where idle trains wait.
	WID_DP_MIN_LOAD, ///< Button to change the minimum load.
	WID_DP_MAX_WAIT, ///< Button to change the maximum wait.
	WID_DP_MAX_LOAD_TIME, ///< Button to change the maximum loading time.
	WID_DP_CARGO_WEIGHT, ///< Button to change the weight of the cargo.
	WID_DP_WAITING_WEIGHT, ///< Button to change the weight of the waiting time.
	WID_DP_DISTANCE_WEIGHT, ///< Button to change the weight of the distance.
	WID_DP_PRIORITY_WEIGHT, ///< Button to change the weight of the priority.
	WID_DP_DROPOFF_ACTION, ///< Dropdown to choose what happens to cargo at the drop-off.
	WID_DP_SPARE_ACTION, ///< Dropdown to choose what trains without a job do.
	WID_DP_HEADER, ///< Titles of the columns of the pickup list.
	WID_DP_PICKUPS, ///< List of pickups.
	WID_DP_SCROLLBAR, ///< Scrollbar of the pickup list.
	WID_DP_ADD_PICKUP, ///< Button to add pickups by clicking them on the map.
	WID_DP_REMOVE_PICKUP, ///< Button to remove the selected pickup.
	WID_DP_PRIORITY, ///< Dropdown to choose the priority of the selected pickup.
	WID_DP_MAX_TRAINS, ///< Button to change the maximum number of trains of the selected pickup.
	WID_DP_STATUS, ///< Summary of the trains in the pool.
};

#endif /* WIDGETS_DISPATCH_WIDGET_H */
