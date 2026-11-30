/*
 * tiling: Calculate tiling layouts for windows
 *
 * 
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 * 
 * 
 */

#ifndef __LIBXFDASHBOARD_TILING__
#define __LIBXFDASHBOARD_TILING__

#include <gdk/gdk.h>

G_BEGIN_DECLS

/* Internal helper, not part of public API */
typedef enum
{
	XFDASHBOARD_TILING_MASTER=0,	/* One large window at left, others stacked at right */
	XFDASHBOARD_TILING_DWINDLE,		/* Each window takes half of the remaining area */
	XFDASHBOARD_TILING_GRID,		/* Rows and columns of similar size */
	XFDASHBOARD_TILING_COLUMNS,		/* Columns of equal width */

	XFDASHBOARD_TILING_LAST
} XfdashboardTiling;

G_GNUC_INTERNAL
const gchar* _xfdashboard_tiling_get_name(XfdashboardTiling inLayout);

/* Calculate areas for inCount windows. outAreas must have inCount elements.
 * Returns FALSE if the windows do not fit into the area.
 */
G_GNUC_INTERNAL
gboolean _xfdashboard_tiling_calculate(XfdashboardTiling inLayout,
										const GdkRectangle *inArea,
										gint inGap,
										gint inCount,
										GdkRectangle *outAreas);

G_END_DECLS

#endif	/* __LIBXFDASHBOARD_TILING__ */
