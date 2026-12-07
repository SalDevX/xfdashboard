/* Tests for XfdashboardModel. No display is needed. */
#define LIBXFDASHBOARD_COMPILATION
#include <libxfdashboard/model.h>

#define ROWS			500

static void on_row_removed(XfdashboardModel *inModel,
							XfdashboardModelIter *inIter,
							gpointer inUserData)
{
	gint					*removed=(gint*)inUserData;

	(*removed)++;
}

/* Emptying a model used to step from a row after freeing it, which crashed
 * once the freed memory was reused. With this many rows it crashed every run.
 */
static void check_remove_all(void)
{
	XfdashboardModel		*model;
	gint					removed=0;
	gint					i;

	model=xfdashboard_model_new();
	for(i=0; i<ROWS; i++)
	{
		xfdashboard_model_append(model, GINT_TO_POINTER(i+1), NULL);
	}
	g_signal_connect(model, "row-removed", G_CALLBACK(on_row_removed), &removed);

	xfdashboard_model_remove_all(model);

	g_assert_cmpint(removed, ==, ROWS);
	g_assert_cmpint(xfdashboard_model_get_rows_count(model), ==, 0);
	g_object_unref(model);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/model/remove-all", check_remove_all);
	return(g_test_run());
}
