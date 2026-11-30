/* Tests for tiling layouts. No display is needed. */
#include <libxfdashboard/tiling.h>

#define MAX_WINDOWS		12

static void check_layout(gconstpointer inData)
{
	const XfdashboardTiling		layout=GPOINTER_TO_INT(inData);
	const GdkRectangle			screens[]={ { 0, 28, 1680, 1022 }, { 1680, 0, 1080, 1920 }, { 0, 0, 2881, 1799 } };
	const gint					gaps[]={ 0, 8 };
	guint						s, g;
	gint						count, i, j;

	for(s=0; s<G_N_ELEMENTS(screens); s++)
	for(g=0; g<G_N_ELEMENTS(gaps); g++)
	for(count=1; count<=MAX_WINDOWS; count++)
	{
		const GdkRectangle		*screen=&screens[s];
		const gint				gap=gaps[g];
		GdkRectangle			tiles[MAX_WINDOWS];
		gint64					covered=0;

		if(!_xfdashboard_tiling_calculate(layout, screen, gap, count, tiles))
		{
			/* Few windows must always fit */
			g_assert_cmpint(count, >, 4);
			continue;
		}

		for(i=0; i<count; i++)
		{
			GdkRectangle		grown=tiles[i];

			/* Inside of screen including outer gap */
			g_assert_cmpint(tiles[i].x, >=, screen->x+gap);
			g_assert_cmpint(tiles[i].y, >=, screen->y+gap);
			g_assert_cmpint(tiles[i].x+tiles[i].width, <=, screen->x+screen->width-gap);
			g_assert_cmpint(tiles[i].y+tiles[i].height, <=, screen->y+screen->height-gap);
			covered+=(gint64)tiles[i].width*tiles[i].height;

			/* At least one gap away from any other window, so never overlapping */
			grown.width+=gap;
			grown.height+=gap;
			for(j=0; j<count; j++)
			{
				GdkRectangle	other=tiles[j];

				if(i==j) continue;
				other.width+=gap;
				other.height+=gap;
				g_assert_false(gdk_rectangle_intersect(&grown, &other, NULL));
			}
		}

		/* Without gaps no pixel may be left unused */
		if(gap==0) g_assert_cmpint(covered, ==, (gint64)screen->width*screen->height);
	}
}

static void check_too_small(void)
{
	const GdkRectangle			screen={ 0, 0, 400, 300 };
	GdkRectangle				tiles[MAX_WINDOWS];

	g_assert_false(_xfdashboard_tiling_calculate(XFDASHBOARD_TILING_COLUMNS, &screen, 8, MAX_WINDOWS, tiles));
}

int main(int argc, char **argv)
{
	gint						i;

	g_test_init(&argc, &argv, NULL);

	for(i=0; i<XFDASHBOARD_TILING_LAST; i++)
	{
		gchar					*path=g_strdup_printf("/tiling/layout/%d", i);

		g_test_add_data_func(path, GINT_TO_POINTER(i), check_layout);
		g_free(path);
	}
	g_test_add_func("/tiling/too-small", check_too_small);

	return(g_test_run());
}
