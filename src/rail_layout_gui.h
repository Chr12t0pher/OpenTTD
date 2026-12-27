/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file rail_layout_gui.h Functions related to the GUI of the station layout library. */

#ifndef RAIL_LAYOUT_GUI_H
#define RAIL_LAYOUT_GUI_H

#include "rail_type.h"
#include "tile_type.h"
#include "window_type.h"

void ShowRailLayoutPicker(Window *parent);
void PlaceRailLayout(TileIndex tile, RailType railtype);

#endif /* RAIL_LAYOUT_GUI_H */
