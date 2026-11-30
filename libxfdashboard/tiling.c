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

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <libxfdashboard/tiling.h>

#include <glib/gi18n-lib.h>

#define MINIMUM_TILE_SIZE		100		/* Minimum width and height of a tile in pixels */

/* Split area into equally sized parts. Rounding differences are spread over
 * the parts so they always fill the whole area.
 */
static void _xfdashboard_tiling_split(const GdkRectangle *inArea,
										gboolean inHorizontal,
										gint inGap,
										gint inCount,
										gint inIndex,
										GdkRectangle *outArea)
{
	gint		size;
	gint		start, end;

	size=(inHorizontal ? inArea->width : inArea->height)-(inCount-1)*inGap;
	start=(size*inIndex)/inCount;
	end=(size*(inIndex+1))/inCount;

	*outArea=*inArea;
	if(inHorizontal)
	{
		outArea->x=inArea->x+start+inIndex*inGap;
		outArea->width=end-start;
	}
		else
		{
			outArea->y=inArea->y+start+inIndex*inGap;
			outArea->height=end-start;
		}
}

/* Get translated name of layout */
const gchar* _xfdashboard_tiling_get_name(XfdashboardTiling inLayout)
{
	switch(inLayout)
	{
		case XFDASHBOARD_TILING_MASTER:
			return(_("Master and stack"));

		case XFDASHBOARD_TILING_DWINDLE:
			return(_("Dwindle"));

		case XFDASHBOARD_TILING_GRID:
			return(_("Grid"));

		case XFDASHBOARD_TILING_COLUMNS:
			return(_("Columns"));

		default:
			return("");
	}
}

/* Calculate areas of windows for layout */
gboolean _xfdashboard_tiling_calculate(XfdashboardTiling inLayout,
										const GdkRectangle *inArea,
										gint inGap,
										gint inCount,
										GdkRectangle *outAreas)
{
	GdkRectangle		area;
	GdkRectangle		part;
	gint				i;

	g_return_val_if_fail(inArea, FALSE);
	g_return_val_if_fail(inGap>=0, FALSE);
	g_return_val_if_fail(inCount>0, FALSE);
	g_return_val_if_fail(outAreas, FALSE);

	/* Keep gap at screen edges also */
	area.x=inArea->x+inGap;
	area.y=inArea->y+inGap;
	area.width=inArea->width-2*inGap;
	area.height=inArea->height-2*inGap;

	switch(inLayout)
	{
		case XFDASHBOARD_TILING_MASTER:
			if(inCount==1) outAreas[0]=area;
				else
				{
					_xfdashboard_tiling_split(&area, TRUE, inGap, 2, 0, &outAreas[0]);
					_xfdashboard_tiling_split(&area, TRUE, inGap, 2, 1, &part);
					for(i=1; i<inCount; i++)
					{
						_xfdashboard_tiling_split(&part, FALSE, inGap, inCount-1, i-1, &outAreas[i]);
					}
				}
			break;

		case XFDASHBOARD_TILING_DWINDLE:
			part=area;
			for(i=0; i<inCount-1; i++)
			{
				GdkRectangle	rest;
				gboolean		horizontal;

				/* Always split along the longer side */
				horizontal=(part.width>=part.height);
				_xfdashboard_tiling_split(&part, horizontal, inGap, 2, 0, &outAreas[i]);
				_xfdashboard_tiling_split(&part, horizontal, inGap, 2, 1, &rest);
				part=rest;
			}
			outAreas[inCount-1]=part;
			break;

		case XFDASHBOARD_TILING_GRID:
		{
			gint				columns;
			gint				rows;

			for(columns=1; columns*columns<inCount; columns++);
			rows=(inCount+columns-1)/columns;

			for(i=0; i<inCount; i++)
			{
				gint			row=i/columns;
				gint			rowCount=MIN(columns, inCount-row*columns);

				/* The last row may have less windows which fill the whole row */
				_xfdashboard_tiling_split(&area, FALSE, inGap, rows, row, &part);
				_xfdashboard_tiling_split(&part, TRUE, inGap, rowCount, i%columns, &outAreas[i]);
			}
			break;
		}

		case XFDASHBOARD_TILING_COLUMNS:
			for(i=0; i<inCount; i++)
			{
				_xfdashboard_tiling_split(&area, TRUE, inGap, inCount, i, &outAreas[i]);
			}
			break;

		default:
			g_return_val_if_reached(FALSE);
	}

	/* Reject layouts whose windows would be too small to be usable */
	for(i=0; i<inCount; i++)
	{
		if(outAreas[i].width<MINIMUM_TILE_SIZE || outAreas[i].height<MINIMUM_TILE_SIZE) return(FALSE);
	}

	return(TRUE);
}
