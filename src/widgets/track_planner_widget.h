/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file track_planner_widget.h Types related to the track planner widgets. */

#ifndef WIDGETS_TRACK_PLANNER_WIDGET_H
#define WIDGETS_TRACK_PLANNER_WIDGET_H

/** Widgets of the #TrackPlannerWindow class. */
enum TrackPlannerWidgets : WidgetID {
	WID_TP_CAPTION, ///< Caption of the window.
	WID_TP_TRACKS_1, ///< Plan a single track.
	WID_TP_TRACKS_2, ///< Plan two tracks.
	WID_TP_TRACKS_3, ///< Plan three tracks.
	WID_TP_TRACKS_4, ///< Plan four tracks.
	WID_TP_PRESET, ///< Dropdown with common combinations of priorities.
	WID_TP_COST, ///< Slider for the importance of the cost.
	WID_TP_TERRAFORM, ///< Slider for the importance of avoiding terraforming.
	WID_TP_SPEED, ///< Slider for the importance of speed.
	WID_TP_FLATNESS, ///< Slider for the importance of avoiding slopes.
	WID_TP_STRAIGHTNESS, ///< Slider for the importance of avoiding curves.
	WID_TP_ALLOW_TERRAFORM, ///< Allow terraforming.
	WID_TP_ALLOW_BRIDGES, ///< Allow bridges.
	WID_TP_ALLOW_TUNNELS, ///< Allow tunnels.
	WID_TP_ALLOW_CROSSINGS, ///< Allow level crossings.
	WID_TP_STATUS, ///< Information about the plan.
	WID_TP_SELECT, ///< Choose the start and end of the route.
	WID_TP_BUILD, ///< Build the plan.
	WID_TP_CLEAR, ///< Forget the plan, or stop building.
};

#endif /* WIDGETS_TRACK_PLANNER_WIDGET_H */
