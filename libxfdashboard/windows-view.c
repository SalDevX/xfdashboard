/*
 * windows-view: A view showing visible windows
 * 
 * Copyright 2012-2021 Stephan Haller <nomad@froevel.de>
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

#include <libxfdashboard/windows-view.h>

#include <glib/gi18n-lib.h>
#include <gtk/gtk.h>
#include <math.h>

#include <libxfdashboard/live-window.h>
#include <libxfdashboard/scaled-table-layout.h>
#include <libxfdashboard/stage.h>
#include <libxfdashboard/core.h>
#include <libxfdashboard/view.h>
#include <libxfdashboard/drop-action.h>
#include <libxfdashboard/quicklaunch.h>
#include <libxfdashboard/application-button.h>
#include <libxfdashboard/window-tracker.h>
#include <libxfdashboard/image-content.h>
#include <libxfdashboard/utils.h>
#include <libxfdashboard/marshal.h>
#include <libxfdashboard/enums.h>
#include <libxfdashboard/stage-interface.h>
#include <libxfdashboard/live-workspace.h>
#include <libxfdashboard/tiling.h>
#include <libxfdashboard/blur-effect.h>
#include <libxfdashboard/stylable.h>
#include <libxfdashboard/settings.h>
#include <libxfdashboard/debug.h>


/* Time in microseconds to confirm closing all windows by repeating the action */
#define CLOSE_ALL_CONFIRM_TIMEOUT	(3*G_USEC_PER_SEC)

/* Tiling */
#define TILING_GAP					8
#define TILING_LAYOUT_DATA			"xfdashboard-tiling-next-layout"	/* At workspace */
#define TILING_RESTORE_DATA			"xfdashboard-tiling-restore"		/* At window */
#define TILING_PENDING_DATA			"xfdashboard-tiling-pending"		/* At window */
#define TILING_PENDING_INTERVAL		100		/* Interval in milliseconds */
#define TILING_PENDING_MAX_TRIES	10

/* Hover preview */
#define HOVER_PREVIEW_BLUR_EFFECT		"xfdashboard-hover-preview-blur"	/* At stage interface */
#define HOVER_PREVIEW_BLUR_TRANSITION	"xfdashboard-hover-preview-blur"	/* At stage interface */
#define HOVER_PREVIEW_DURATION			260		/* Duration in milliseconds */
#define HOVER_PREVIEW_END_DELAY			150		/* Time in milliseconds to wait for pointer to enter another window */
#define HOVER_PREVIEW_SWIPE_DISTANCE	3.0		/* Horizontal scroll distance (in wheel steps) to move to next window */
#define HOVER_PREVIEW_SWIPE_INTERVAL	220		/* Minimum time in milliseconds between two moves by one swipe */
#define HOVER_PREVIEW_SWIPE_RESET		300		/* Time in milliseconds without scrolling which starts a new swipe */

typedef struct _XfdashboardWindowsViewTilingRestore		XfdashboardWindowsViewTilingRestore;
struct _XfdashboardWindowsViewTilingRestore
{
	gint								x, y, width, height;
	gboolean							isMaximized;
	gboolean							hasGeometry;
};

typedef struct _XfdashboardWindowsViewTilingPending		XfdashboardWindowsViewTilingPending;
struct _XfdashboardWindowsViewTilingPending
{
	XfdashboardWindowTrackerWindow		*window;	/* Not referenced as it owns this data */
	GdkRectangle						area;
	guint								tries;
	guint								sourceID;
};

/* Define this class in GObject system */
static void _xfdashboard_windows_view_focusable_iface_init(XfdashboardFocusableInterface *iface);

struct _XfdashboardWindowsViewPrivate
{
	/* Properties related */
	XfdashboardWindowTrackerWorkspace	*workspace;
	gfloat								spacing;
	gboolean							preventUpscaling;
	gboolean							centerWindows;
	gboolean							isScrollEventChangingWorkspace;
	guint								hoverPreviewDelay;
	gfloat								hoverPreviewSize;
	gfloat								hoverPreviewBlur;

	/* Instance related */
	XfdashboardWindowTracker			*windowTracker;
	ClutterLayoutManager				*layout;
	gpointer							selectedItem;

	GBinding							*settingsScrollEventChangingWorkspaceBinding;
	XfdashboardStageInterface			*scrollEventChangingWorkspaceStage;
	guint								scrollEventChangingWorkspaceStageSignalID;

	gboolean							isWindowsNumberShown;

	gboolean							filterMonitorWindows;
	gboolean							filterWorkspaceWindows;
	XfdashboardStageInterface			*currentStage;
	XfdashboardWindowTrackerMonitor		*currentMonitor;
	guint								currentStageMonitorBindingID;

	GList								*closeAllWindows;	/* Windows to close when confirmed */
	gint64								closeAllTime;

	ClutterActor						*hoverPreviewCandidate;	/* Live window waiting for delay */
	guint								hoverPreviewDelayID;
	guint								hoverPreviewEndID;
	ClutterActor						*hoverPreviewSource;	/* Live window shown in preview */
	ClutterActor						*hoverPreviewActor;		/* Preview at stage */
	ClutterActor						*hoverPreviewBlurActor;	/* Stage interface with blur */
	ClutterActor						*hoverPreviewBlurBackground;	/* Desktop background with blur */
	gboolean							hoverPreviewCycled;		/* Preview was moved to another window by swipe */
	gdouble								hoverPreviewSwipeDelta;
	gint64								hoverPreviewSwipeLastEvent;
	gint64								hoverPreviewSwipeLastMove;
};

G_DEFINE_TYPE_WITH_CODE(XfdashboardWindowsView,
						xfdashboard_windows_view,
						XFDASHBOARD_TYPE_VIEW,
						G_ADD_PRIVATE(XfdashboardWindowsView)
						G_IMPLEMENT_INTERFACE(XFDASHBOARD_TYPE_FOCUSABLE, _xfdashboard_windows_view_focusable_iface_init))

/* Properties */
enum
{
	PROP_0,

	PROP_WORKSPACE,
	PROP_SPACING,
	PROP_PREVENT_UPSCALING,
	PROP_CENTER_WINDOWS,
	PROP_HOVER_PREVIEW_DELAY,
	PROP_HOVER_PREVIEW_SIZE,
	PROP_HOVER_PREVIEW_BLUR,
	PROP_SCROLL_EVENT_CHANGES_WORKSPACE,
	PROP_FILTER_MONITOR_WINDOWS,
	PROP_FILTER_WORKSPACE_WINDOWS,

	PROP_LAST
};

static GParamSpec* XfdashboardWindowsViewProperties[PROP_LAST]={ 0, };

/* Signals */
enum
{
	ACTION_WINDOW_CLOSE,
	ACTION_WINDOWS_SHOW_NUMBERS,
	ACTION_WINDOWS_HIDE_NUMBERS,
	ACTION_WINDOWS_ACTIVATE_WINDOW_ONE,
	ACTION_WINDOWS_ACTIVATE_WINDOW_TWO,
	ACTION_WINDOWS_ACTIVATE_WINDOW_THREE,
	ACTION_WINDOWS_ACTIVATE_WINDOW_FOUR,
	ACTION_WINDOWS_ACTIVATE_WINDOW_FIVE,
	ACTION_WINDOWS_ACTIVATE_WINDOW_SIX,
	ACTION_WINDOWS_ACTIVATE_WINDOW_SEVEN,
	ACTION_WINDOWS_ACTIVATE_WINDOW_EIGHT,
	ACTION_WINDOWS_ACTIVATE_WINDOW_NINE,
	ACTION_WINDOWS_ACTIVATE_WINDOW_TEN,
	ACTION_WINDOW_MOVE_TO_PREVIOUS_WORKSPACE,
	ACTION_WINDOW_MOVE_TO_NEXT_WORKSPACE,
	ACTION_WINDOW_TOGGLE_MINIMIZE,
	ACTION_WINDOWS_CLOSE_ALL,
	ACTION_WINDOWS_TILE_NEXT,
	ACTION_WINDOWS_TILE_RESTORE,

	SIGNAL_LAST
};

static guint XfdashboardWindowsViewSignals[SIGNAL_LAST]={ 0, };

/* Forward declaration */
static void _xfdashboard_windows_view_recreate_window_actors(XfdashboardWindowsView *self);
static XfdashboardLiveWindow* _xfdashboard_windows_view_create_actor(XfdashboardWindowsView *self, XfdashboardWindowTrackerWindow *inWindow);
static void _xfdashboard_windows_view_set_active_workspace(XfdashboardWindowsView *self, XfdashboardWindowTrackerWorkspace *inWorkspace);
static void _xfdashboard_windows_view_hover_preview_reset(XfdashboardWindowsView *self);
static void _xfdashboard_windows_view_hover_preview_dismiss(XfdashboardWindowsView *self, gboolean inAnimate, gboolean inEndBlur);

/* IMPLEMENTATION: Private variables and methods */
#define DEFAULT_VIEW_ICON								"view-fullscreen"
#define DEFAULT_DRAG_HANDLE_SIZE						32.0f

/* Stage interface has changed monitor */
static void _xfdashboard_windows_view_update_on_stage_monitor_changed(XfdashboardWindowsView *self,
																		GParamSpec *inSpec,
																		gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Get new reference to new monitor of stage */
	priv->currentMonitor=xfdashboard_stage_interface_get_monitor(priv->currentStage);

	/* Recreate all window actors */
	_xfdashboard_windows_view_recreate_window_actors(self);
}

/* Update reference to stage interface and monitor where this view is on */
static gboolean _xfdashboard_windows_view_update_stage_and_monitor(XfdashboardWindowsView *self)
{
	XfdashboardWindowsViewPrivate		*priv;
	XfdashboardStageInterface			*newStage;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), FALSE);

	priv=self->priv;

	/* Iterate through parent actors until stage interface is reached */
	newStage=xfdashboard_get_stage_of_actor(CLUTTER_ACTOR(self));

	/* If stage did not change return immediately */
	if(newStage==priv->currentStage) return(FALSE);

	/* Release old references to stage and monitor */
	priv->currentMonitor=NULL;

	if(priv->currentStage)
	{
		if(priv->currentStageMonitorBindingID)
		{
			g_signal_handler_disconnect(priv->currentStage, priv->currentStageMonitorBindingID);
			priv->currentStageMonitorBindingID=0;
		}

		priv->currentStage=NULL;
	}

	/* Get new references to new stage and monitor and connect signal to get notified
	 * if stage changes monitor.
	 */
	if(newStage)
	{
		priv->currentStage=newStage;
		priv->currentStageMonitorBindingID=g_signal_connect_swapped(priv->currentStage,
																	"notify::monitor",
																	G_CALLBACK(_xfdashboard_windows_view_update_on_stage_monitor_changed),
																	self);

		/* Get new reference to current monitor of new stage */
		priv->currentMonitor=xfdashboard_stage_interface_get_monitor(priv->currentStage);
	}

	/* Stage and monitor changed and references were renewed and setup */
	return(TRUE);
}

/* Check if window should be shown */
static gboolean _xfdashboard_windows_view_is_visible_window(XfdashboardWindowsView *self,
																XfdashboardWindowTrackerWindow *inWindow)
{
	XfdashboardWindowsViewPrivate			*priv;
	XfdashboardWindowTrackerWindowState		state;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), FALSE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOW_TRACKER_WINDOW(inWindow), FALSE);

	priv=self->priv;

	/* Get state of window */
	state=xfdashboard_window_tracker_window_get_state(inWindow);

	/* Determine if windows should be shown depending on its state, size and position */
	if(state & XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_SKIP_PAGER)
	{
		return(FALSE);
	}

	if(state & XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_SKIP_TASKLIST)
	{
		return(FALSE);
	}

	if(xfdashboard_window_tracker_window_is_stage(inWindow))
	{
		return(FALSE);
	}

	if(!priv->workspace)
	{
		return(FALSE);
	}

	if(!xfdashboard_window_tracker_window_is_visible(inWindow) ||
		(priv->filterWorkspaceWindows && !xfdashboard_window_tracker_window_is_on_workspace(inWindow, priv->workspace)))
	{
		return(FALSE);
	}

	if(priv->filterMonitorWindows &&
		xfdashboard_window_tracker_supports_multiple_monitors(priv->windowTracker) &&
		(!priv->currentMonitor || !xfdashboard_window_tracker_window_is_on_monitor(inWindow, priv->currentMonitor)))
	{
		return(FALSE);
	}

	/* If we get here the window should be shown */
	return(TRUE);
}

/* Find live window actor by window */
static XfdashboardLiveWindow* _xfdashboard_windows_view_find_by_window(XfdashboardWindowsView *self,
																		XfdashboardWindowTrackerWindow *inWindow)
{
	XfdashboardLiveWindow		*liveWindow;
	ClutterActor				*child;
	ClutterActorIter			iter;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), NULL);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOW_TRACKER_WINDOW(inWindow), NULL);

	/* Iterate through list of current actors and find the one for requested window */
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(self));
	while(clutter_actor_iter_next(&iter, &child))
	{
		if(!XFDASHBOARD_IS_LIVE_WINDOW(child)) continue;

		liveWindow=XFDASHBOARD_LIVE_WINDOW(child);
		if(xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(liveWindow))==inWindow)
		{
			return(liveWindow);
		}
	}

	/* If we get here we did not find the window and we return NULL */
	return(NULL);
}

/* Update window number in close button of each window actor */
static void _xfdashboard_windows_view_update_window_number_in_actors(XfdashboardWindowsView *self)
{
	XfdashboardWindowsViewPrivate		*priv;
	ClutterActor						*child;
	ClutterActorIter					iter;
	gint								index;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Iterate through list of current actors and for the first ten actors
	 * change the close button to window number and the rest will still be
	 * close buttons.
	 */
	index=1;
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(self));
	while(clutter_actor_iter_next(&iter, &child))
	{
		/* Only live window actors can be handled */
		if(!XFDASHBOARD_IS_LIVE_WINDOW(child)) continue;

		/* If this is one of the first ten window actors change close button
		 * to window number and set number.
		 */
		if(priv->isWindowsNumberShown && index<=10)
		{
			g_object_set(child, "window-number", index, NULL);
			index++;
		}
			else
			{
				g_object_set(child, "window-number", 0, NULL);
			}
	}
}

/* Recreate all window actors in this view */
static void _xfdashboard_windows_view_recreate_window_actors(XfdashboardWindowsView *self)
{
	XfdashboardWindowsViewPrivate			*priv;
	GList									*windowsList;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Remove weak reference at current selection and unset selection */
	if(priv->selectedItem)
	{
		g_object_remove_weak_pointer(G_OBJECT(priv->selectedItem), &priv->selectedItem);
		priv->selectedItem=NULL;
	}

	/* Remove hover preview at once */
	_xfdashboard_windows_view_hover_preview_reset(self);

	/* Destroy all actors */
	xfdashboard_actor_destroy_all_children(CLUTTER_ACTOR(self));

	/* Create live window actors for new workspace */
	if(priv->workspace!=NULL)
	{
		/* Get list of all windows open */
		windowsList=xfdashboard_window_tracker_get_windows(priv->windowTracker);

		/* Iterate through list of window (from last to first), check if window
		 * is visible and create actor for it if it is.
		 */
		windowsList=g_list_last(windowsList);
		while(windowsList)
		{
			XfdashboardWindowTrackerWindow	*window=XFDASHBOARD_WINDOW_TRACKER_WINDOW(windowsList->data);
			XfdashboardLiveWindow			*liveWindow;

			/* Check if window is visible on this workspace */
			if(_xfdashboard_windows_view_is_visible_window(self, window))
			{
				/* Create actor */
				liveWindow=_xfdashboard_windows_view_create_actor(XFDASHBOARD_WINDOWS_VIEW(self), window);
				if(liveWindow)
				{
					clutter_actor_add_child(CLUTTER_ACTOR(self), CLUTTER_ACTOR(liveWindow));
					_xfdashboard_windows_view_update_window_number_in_actors(self);
				}
			}

			/* Next window */
			windowsList=g_list_previous(windowsList);
		}
	}
}

/* Move window to monitor of this window view */
static void _xfdashboard_windows_view_move_live_to_view(XfdashboardWindowsView *self,
														XfdashboardLiveWindow *inWindowActor)
{
	XfdashboardWindowsViewPrivate			*priv;
	XfdashboardWindowTrackerWindow			*window;
	XfdashboardWindowTrackerWorkspace		*sourceWorkspace;
	XfdashboardWindowTrackerWorkspace		*targetWorkspace;
	XfdashboardWindowTrackerMonitor			*sourceMonitor;
	XfdashboardWindowTrackerMonitor			*targetMonitor;
	gint									oldWindowX, oldWindowY, oldWindowWidth, oldWindowHeight;
	gint									newWindowX, newWindowY;
	gint									oldMonitorX, oldMonitorY, oldMonitorWidth, oldMonitorHeight;
	gint									newMonitorX, newMonitorY, newMonitorWidth, newMonitorHeight;
	gfloat									relativeX, relativeY;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_LIVE_WINDOW(inWindowActor));

	priv=self->priv;

	/* Get window from window actor */
	window=xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(inWindowActor));

	/* Get source and target workspace */
	sourceWorkspace=xfdashboard_window_tracker_window_get_workspace(window);
	targetWorkspace=priv->workspace;

	/* Get source and target monitor */
	sourceMonitor=xfdashboard_window_tracker_window_get_monitor(window);
	targetMonitor=priv->currentMonitor;

	XFDASHBOARD_DEBUG(self, ACTOR,
						"Moving window '%s' from %s-monitor %d to %s-monitor %d and from workspace '%s' (%d) to '%s' (%d)",
						xfdashboard_window_tracker_window_get_name(window),
						xfdashboard_window_tracker_monitor_is_primary(sourceMonitor) ? "primary" : "secondary",
						xfdashboard_window_tracker_monitor_get_number(sourceMonitor),
						xfdashboard_window_tracker_monitor_is_primary(targetMonitor) ? "primary" : "secondary",
						xfdashboard_window_tracker_monitor_get_number(targetMonitor),
						xfdashboard_window_tracker_workspace_get_name(sourceWorkspace),
						xfdashboard_window_tracker_workspace_get_number(sourceWorkspace),
						xfdashboard_window_tracker_workspace_get_name(targetWorkspace),
						xfdashboard_window_tracker_workspace_get_number(targetWorkspace));

	/* Get position and size of window to move */
	xfdashboard_window_tracker_window_get_geometry(window,
													&oldWindowX,
													&oldWindowY,
													&oldWindowWidth,
													&oldWindowHeight);

	/* Calculate source x and y coordinate relative to monitor size in percent */
	xfdashboard_window_tracker_monitor_get_geometry(sourceMonitor,
													&oldMonitorX,
													&oldMonitorY,
													&oldMonitorWidth,
													&oldMonitorHeight);
	relativeX=((gfloat)(oldWindowX-oldMonitorX)) / ((gfloat)oldMonitorWidth);
	relativeY=((gfloat)(oldWindowY-oldMonitorY)) / ((gfloat)oldMonitorHeight);

	/* Calculate target x and y coordinate from relative size in percent to monitor size */
	xfdashboard_window_tracker_monitor_get_geometry(targetMonitor,
													&newMonitorX,
													&newMonitorY,
													&newMonitorWidth,
													&newMonitorHeight);
	newWindowX=newMonitorX+((gint)(relativeX*newMonitorWidth));
	newWindowY=newMonitorY+((gint)(relativeY*newMonitorHeight));

	/* Move window to workspace if they are not the same */
	if(!xfdashboard_window_tracker_workspace_is_equal(sourceWorkspace, targetWorkspace))
	{
		xfdashboard_window_tracker_window_move_to_workspace(window, targetWorkspace);
		XFDASHBOARD_DEBUG(self, ACTOR,
							"Moved window '%s' from workspace '%s' (%d) to '%s' (%d)",
							xfdashboard_window_tracker_window_get_name(window),
							xfdashboard_window_tracker_workspace_get_name(sourceWorkspace),
							xfdashboard_window_tracker_workspace_get_number(sourceWorkspace),
							xfdashboard_window_tracker_workspace_get_name(targetWorkspace),
							xfdashboard_window_tracker_workspace_get_number(targetWorkspace));
	}

	/* Move window to new position */
	xfdashboard_window_tracker_window_move(window, newWindowX, newWindowY);
	XFDASHBOARD_DEBUG(self, ACTOR,
						"Moved window '%s' from [%d,%d] at monitor [%d,%d x %d,%d] to [%d,%d] at monitor [%d,%d x %d,%d] (relative x=%.2f, y=%.2f)",
						xfdashboard_window_tracker_window_get_name(window),
						oldWindowX, oldWindowY,
						oldMonitorX, oldMonitorY, oldMonitorWidth, oldMonitorHeight,
						newWindowX, newWindowY,
						newMonitorX, newMonitorY, newMonitorWidth, newMonitorHeight,
						relativeX, relativeY);
}

/* Drag of an actor to this view as drop target begins */
static gboolean _xfdashboard_windows_view_on_drop_begin(XfdashboardWindowsView *self,
														XfdashboardDragAction *inDragAction,
														gpointer inUserData)
{
	ClutterActor					*dragSource;
	ClutterActor					*draggedActor;
	gboolean						canHandle;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), FALSE);
	g_return_val_if_fail(XFDASHBOARD_IS_DRAG_ACTION(inDragAction), FALSE);
	g_return_val_if_fail(XFDASHBOARD_IS_DROP_ACTION(inUserData), FALSE);

	canHandle=FALSE;

	/* Get source where dragging started and actor being dragged */
	dragSource=xfdashboard_drag_action_get_source(inDragAction);
	draggedActor=xfdashboard_drag_action_get_actor(inDragAction);

	/* We can handle dragged actor if it is an application button and its source
	 * is quicklaunch.
	 */
	if(XFDASHBOARD_IS_QUICKLAUNCH(dragSource) &&
		XFDASHBOARD_IS_APPLICATION_BUTTON(draggedActor))
	{
		canHandle=TRUE;
	}

	/* We can handle dragged actor if it is a live window and its source
	 * is windows view.
	 */
	if(XFDASHBOARD_IS_WINDOWS_VIEW(dragSource) &&
		XFDASHBOARD_IS_LIVE_WINDOW(draggedActor))
	{
		canHandle=TRUE;
	}

	/* We can handle dragged actor if it is a live window and its source
	 * is a live workspace
	 */
	if(XFDASHBOARD_IS_LIVE_WORKSPACE(dragSource) &&
		XFDASHBOARD_IS_LIVE_WINDOW_SIMPLE(draggedActor))
	{
		canHandle=TRUE;
	}

	/* Return TRUE if we can handle dragged actor in this drop target
	 * otherwise FALSE
	 */
	return(canHandle);
}

/* Dragged actor was dropped on this drop target */
static void _xfdashboard_windows_view_on_drop_drop(XfdashboardWindowsView *self,
													XfdashboardDragAction *inDragAction,
													gfloat inX,
													gfloat inY,
													gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;
	ClutterActor						*dragSource;
	ClutterActor						*draggedActor;
	GAppLaunchContext					*context;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_DRAG_ACTION(inDragAction));
	g_return_if_fail(XFDASHBOARD_IS_DROP_ACTION(inUserData));

	priv=self->priv;

	/* Get source where dragging started and actor being dragged */
	dragSource=xfdashboard_drag_action_get_source(inDragAction);
	draggedActor=xfdashboard_drag_action_get_actor(inDragAction);

	/* Handle drop of an application button from quicklaunch */
	if(XFDASHBOARD_IS_QUICKLAUNCH(dragSource) &&
		XFDASHBOARD_IS_APPLICATION_BUTTON(draggedActor))
	{
		/* Launch application being dragged here */
		context=xfdashboard_create_app_context(priv->workspace);
		xfdashboard_application_button_execute(XFDASHBOARD_APPLICATION_BUTTON(draggedActor), context);
		g_object_unref(context);

		/* Drop action handled so return here */
		return;
	}

	/* Handle drop of an window from another windows view */
	if(XFDASHBOARD_IS_WINDOWS_VIEW(dragSource) &&
		XFDASHBOARD_IS_LIVE_WINDOW(draggedActor))
	{
		XfdashboardWindowsView			*sourceWindowsView;
		XfdashboardLiveWindow			*liveWindowActor;

		/* Get source windows view */
		sourceWindowsView=XFDASHBOARD_WINDOWS_VIEW(dragSource);

		/* Do nothing if source windows view is the same as target windows view
		 * that means this one.
		 */
		if(sourceWindowsView==self)
		{
			XFDASHBOARD_DEBUG(self, ACTOR,
						"Will not handle drop of %s at %s because source and target are the same.",
						G_OBJECT_TYPE_NAME(draggedActor),
						G_OBJECT_TYPE_NAME(dragSource));
			return;
		}

		/* Get dragged window */
		liveWindowActor=XFDASHBOARD_LIVE_WINDOW(draggedActor);

		/* Move dragged window to monitor of this window view */
		_xfdashboard_windows_view_move_live_to_view(self, liveWindowActor);

		/* Drop action handled so return here */
		return;
	}

	/* Handle drop of an window from a live workspace */
	if(XFDASHBOARD_IS_LIVE_WORKSPACE(dragSource) &&
		XFDASHBOARD_IS_LIVE_WINDOW_SIMPLE(draggedActor))
	{
		XfdashboardLiveWorkspace			*sourceLiveWorkspace;
		XfdashboardWindowTrackerWorkspace*	sourceWorkspace;
		XfdashboardLiveWindowSimple			*liveWindowActor;
		XfdashboardWindowTrackerWindow		*window;

		/* Get source live workspace and its workspace */
		sourceLiveWorkspace=XFDASHBOARD_LIVE_WORKSPACE(dragSource);
		sourceWorkspace=xfdashboard_live_workspace_get_workspace(sourceLiveWorkspace);

		/* Do nothing if source and destination workspaces are the same as nothing
		 * is to do in this case.
		 */
		if(xfdashboard_window_tracker_workspace_is_equal(sourceWorkspace, priv->workspace))
		{
			XFDASHBOARD_DEBUG(self, ACTOR,
						"Will not handle drop of %s at %s because source and target workspaces are the same.",
						G_OBJECT_TYPE_NAME(draggedActor),
						G_OBJECT_TYPE_NAME(dragSource));
			return;
		}

		/* Get dragged window */
		liveWindowActor=XFDASHBOARD_LIVE_WINDOW_SIMPLE(draggedActor);
		window=xfdashboard_live_window_simple_get_window(liveWindowActor);

		/* Move dragged window to workspace of this window view */
		xfdashboard_window_tracker_window_move_to_workspace(window, priv->workspace);

		/* Drop action handled so return here */
		return;
	}

	/* If we get here we did not handle drop action properly
	 * and this should never happen.
	 */
	g_critical("Did not handle drop action for dragged actor %s of source %s at target %s",
				G_OBJECT_TYPE_NAME(draggedActor),
				G_OBJECT_TYPE_NAME(dragSource),
				G_OBJECT_TYPE_NAME(self));
}

/* A child actor was added to view */
static void _xfdashboard_windows_view_on_child_added(ClutterContainer *inContainer,
														ClutterActor *inChild,
														gpointer inUserData)
{
	ClutterActorIter			iter;
	ClutterActor				*child;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inContainer));

	/* Iterate through list of current actors and enable allocation animation */
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(inContainer));
	while(clutter_actor_iter_next(&iter, &child))
	{
		if(XFDASHBOARD_IS_ACTOR(child))
		{
			xfdashboard_actor_enable_allocation_animation_once(XFDASHBOARD_ACTOR(child));
		}
	}
}

/* A child actor was removed from view */
static void _xfdashboard_windows_view_on_child_removed(ClutterContainer *inContainer,
														ClutterActor *inChild,
														gpointer inUserData)
{
	ClutterActorIter			iter;
	ClutterActor				*child;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inContainer));

	/* Iterate through list of current actors and enable allocation animation */
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(inContainer));
	while(clutter_actor_iter_next(&iter, &child))
	{
		if(XFDASHBOARD_IS_ACTOR(child))
		{
			xfdashboard_actor_enable_allocation_animation_once(XFDASHBOARD_ACTOR(child));
		}
	}
}

/* Active workspace was changed */
static void _xfdashboard_windows_view_on_active_workspace_changed(XfdashboardWindowsView *self,
																	XfdashboardWindowTrackerWorkspace *inPrevWorkspace,
																	XfdashboardWindowTrackerWorkspace *inNewWorkspace,
																	gpointer inUserData)
{
	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	/* Update window list */
	_xfdashboard_windows_view_set_active_workspace(self, inNewWorkspace);
}

/* A window was opened */
static void _xfdashboard_windows_view_on_window_opened(XfdashboardWindowsView *self,
														XfdashboardWindowTrackerWindow *inWindow,
														gpointer inUserData)
{
	XfdashboardLiveWindow				*liveWindow;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_WINDOW_TRACKER_WINDOW(inWindow));

	/* Check if parent stage interface changed. If not just add window actor.
	 * Otherwise recreate all window actors for changed stage interface and
	 * monitor.
	 */
	if(!_xfdashboard_windows_view_update_stage_and_monitor(self))
	{
		/* Check if window is visible on this workspace */
		if(!_xfdashboard_windows_view_is_visible_window(self, inWindow)) return;

		/* Create actor if it does not exist already */
		liveWindow=_xfdashboard_windows_view_find_by_window(self, inWindow);
		if(G_LIKELY(!liveWindow))
		{
			liveWindow=_xfdashboard_windows_view_create_actor(self, inWindow);
			if(liveWindow)
			{
				clutter_actor_insert_child_below(CLUTTER_ACTOR(self), CLUTTER_ACTOR(liveWindow), NULL);
				_xfdashboard_windows_view_update_window_number_in_actors(self);
			}
		}
	}
		else
		{
			/* Recreate all window actors because parent stage interface changed */
			_xfdashboard_windows_view_recreate_window_actors(self);
		}
}

/* A window has changed monitor */
static void _xfdashboard_windows_view_on_window_monitor_changed(XfdashboardWindowsView *self,
																XfdashboardWindowTrackerWindow *inWindow,
																XfdashboardWindowTrackerMonitor *inOldMonitor,
																XfdashboardWindowTrackerMonitor *inNewMonitor,
																gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;
	XfdashboardLiveWindow				*liveWindow;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_WINDOW_TRACKER_WINDOW(inWindow));
	g_return_if_fail(inOldMonitor==NULL || XFDASHBOARD_IS_WINDOW_TRACKER_MONITOR(inOldMonitor));
	g_return_if_fail(inNewMonitor==NULL || XFDASHBOARD_IS_WINDOW_TRACKER_MONITOR(inNewMonitor));

	priv=self->priv;

	/* Check if parent stage interface changed. If not check if window has
	 * moved away from this view and destroy it or it has moved to this view
	 * and create it. Otherwise recreate all window actors for changed stage
	 * interface and monitor.
	 */
	if(!_xfdashboard_windows_view_update_stage_and_monitor(self) &&
		G_LIKELY(!inOldMonitor) &&
		G_LIKELY(!inNewMonitor))
	{
		/* Check if window moved away from this view */
		if(priv->currentMonitor==inOldMonitor &&
			!_xfdashboard_windows_view_is_visible_window(self, inWindow))
		{
			/* Find live window for window to destroy it */
			liveWindow=_xfdashboard_windows_view_find_by_window(self, inWindow);
			if(G_LIKELY(liveWindow))
			{
				/* Destroy actor */
				xfdashboard_actor_destroy(CLUTTER_ACTOR(liveWindow));
			}
		}

		/* Check if window moved to this view */
		if(priv->currentMonitor==inNewMonitor &&
			_xfdashboard_windows_view_is_visible_window(self, inWindow))
		{
			/* Create actor if it does not exist already */
			liveWindow=_xfdashboard_windows_view_find_by_window(self, inWindow);
			if(G_LIKELY(!liveWindow))
			{
				liveWindow=_xfdashboard_windows_view_create_actor(self, inWindow);
				if(liveWindow)
				{
					clutter_actor_insert_child_below(CLUTTER_ACTOR(self), CLUTTER_ACTOR(liveWindow), NULL);
					_xfdashboard_windows_view_update_window_number_in_actors(self);
				}
			}
		}
	}
		else
		{
			/* Recreate all window actors because parent stage interface changed */
			_xfdashboard_windows_view_recreate_window_actors(self);
		}
}

/* A live window was clicked */
static void _xfdashboard_windows_view_on_window_clicked(XfdashboardWindowsView *self,
														gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;
	XfdashboardLiveWindowSimple			*liveWindow;
	XfdashboardWindowTrackerWindow		*window;
	XfdashboardWindowTrackerWorkspace	*activeWorkspace;
	XfdashboardWindowTrackerWorkspace	*windowWorkspace;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_LIVE_WINDOW_SIMPLE(inUserData));

	priv=self->priv;
	liveWindow=XFDASHBOARD_LIVE_WINDOW_SIMPLE(inUserData);

	/* After a swipe the preview shows another window than the one at pointer */
	if(priv->hoverPreviewCycled && priv->hoverPreviewSource)
	{
		liveWindow=XFDASHBOARD_LIVE_WINDOW_SIMPLE(priv->hoverPreviewSource);
	}

	/* Get window to activate */
	window=xfdashboard_live_window_simple_get_window(liveWindow);

	/* Move to workspace if window to active is on a different one than the active one */
	activeWorkspace=xfdashboard_window_tracker_get_active_workspace(priv->windowTracker);
	if(!xfdashboard_window_tracker_window_is_on_workspace(window, activeWorkspace))
	{
		windowWorkspace=xfdashboard_window_tracker_window_get_workspace(window);
		xfdashboard_window_tracker_workspace_activate(windowWorkspace);
	}

	/* Activate window */
	xfdashboard_window_tracker_window_activate(window);

	/* Request core to quit */
	xfdashboard_core_quit(NULL);
}

/* The close button of a live window was clicked */
static void _xfdashboard_windows_view_on_window_close_clicked(XfdashboardWindowsView *self,
																gpointer inUserData)
{
	XfdashboardLiveWindowSimple			*liveWindow;
	XfdashboardWindowTrackerWindow		*window;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_LIVE_WINDOW_SIMPLE(inUserData));

	liveWindow=XFDASHBOARD_LIVE_WINDOW_SIMPLE(inUserData);

	/* Close clicked window */
	window=XFDASHBOARD_WINDOW_TRACKER_WINDOW(xfdashboard_live_window_simple_get_window(liveWindow));
	xfdashboard_window_tracker_window_close(window);
}

/* A window was moved or resized */
static void _xfdashboard_windows_view_on_window_geometry_changed(XfdashboardWindowsView *self,
																	gpointer inUserData)
{
	XfdashboardLiveWindow				*liveWindow;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_LIVE_WINDOW(inUserData));

	liveWindow=XFDASHBOARD_LIVE_WINDOW(inUserData);

	/* Force a relayout to reflect new size of window */
	clutter_actor_queue_relayout(CLUTTER_ACTOR(liveWindow));
}

/* A window was hidden or shown */
static void _xfdashboard_windows_view_on_window_visibility_changed(XfdashboardWindowsView *self,
																	gboolean inIsVisible,
																	gpointer inUserData)
{
	XfdashboardLiveWindow				*liveWindow;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_LIVE_WINDOW(inUserData));

	liveWindow=XFDASHBOARD_LIVE_WINDOW(inUserData);

	/* If window is shown, show it in window list - otherwise hide it.
	 * We should not destroy the live window actor as the window might
	 * get visible again.
	 */
	if(inIsVisible) clutter_actor_show(CLUTTER_ACTOR(liveWindow));
		else
		{
			/* Hide actor */
			clutter_actor_hide(CLUTTER_ACTOR(liveWindow));
		}
}

/* A window changed workspace or was pinned to all workspaces */
static void _xfdashboard_windows_view_on_window_workspace_changed(XfdashboardWindowsView *self,
																	XfdashboardWindowTrackerWindow *inWindow,
																	XfdashboardWindowTrackerWorkspace *inWorkspace,
																	gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;
	XfdashboardLiveWindow				*liveWindow;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_WINDOW_TRACKER_WINDOW(inWindow));
	g_return_if_fail(!inWorkspace || XFDASHBOARD_IS_WINDOW_TRACKER_WORKSPACE(inWorkspace));

	priv=self->priv;

	/* Check if parent stage interface changed. If not check if window has
	 * moved away from this view and destroy it or it has moved to this view
	 * and create it. Otherwise recreate all window actors for changed stage
	 * interface and monitor.
	 */
	if(!_xfdashboard_windows_view_update_stage_and_monitor(self))
	{
		/* Check if window moved away from this view*/
		if(priv->workspace!=inWorkspace &&
			!_xfdashboard_windows_view_is_visible_window(self, inWindow))
		{
			/* Find live window for window to destroy it */
			liveWindow=_xfdashboard_windows_view_find_by_window(self, inWindow);
			if(G_LIKELY(liveWindow))
			{
				/* Destroy actor */
				xfdashboard_actor_destroy(CLUTTER_ACTOR(liveWindow));
			}
		}

		/* Check if window moved to this view */
		if(priv->workspace==inWorkspace &&
			_xfdashboard_windows_view_is_visible_window(self, inWindow))
		{
			/* Create actor if it does not exist already */
			liveWindow=_xfdashboard_windows_view_find_by_window(self, inWindow);
			if(G_LIKELY(!liveWindow))
			{
				liveWindow=_xfdashboard_windows_view_create_actor(self, inWindow);
				if(liveWindow)
				{
					clutter_actor_insert_child_below(CLUTTER_ACTOR(self), CLUTTER_ACTOR(liveWindow), NULL);
					_xfdashboard_windows_view_update_window_number_in_actors(self);
				}
			}
		}
	}
		else
		{
			/* Recreate all window actors because parent stage interface changed */
			_xfdashboard_windows_view_recreate_window_actors(self);
		}
}

/* Drag of a live window begins */
static void _xfdashboard_windows_view_on_drag_begin(ClutterDragAction *inAction,
													ClutterActor *inActor,
													gfloat inStageX,
													gfloat inStageY,
													ClutterModifierType inModifiers,
													gpointer inUserData)
{
	ClutterActor					*dragHandle;
	ClutterStage					*stage;
	GdkPixbuf						*windowIcon;
	ClutterContent					*image;
	XfdashboardLiveWindowSimple		*liveWindow;

	g_return_if_fail(CLUTTER_IS_DRAG_ACTION(inAction));
	g_return_if_fail(XFDASHBOARD_IS_LIVE_WINDOW_SIMPLE(inActor));
	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inUserData));

	liveWindow=XFDASHBOARD_LIVE_WINDOW_SIMPLE(inActor);

	/* Prevent signal "clicked" from being emitted on dragged icon */
	g_signal_handlers_block_by_func(inActor, _xfdashboard_windows_view_on_window_clicked, inUserData);

	/* Move hover preview back */
	_xfdashboard_windows_view_hover_preview_dismiss(XFDASHBOARD_WINDOWS_VIEW(inUserData), TRUE, TRUE);

	/* Get stage */
	stage=CLUTTER_STAGE(clutter_actor_get_stage(inActor));

	/* Create a application icon for drag handle */
	windowIcon=xfdashboard_window_tracker_window_get_icon(xfdashboard_live_window_simple_get_window(liveWindow));
	image=xfdashboard_image_content_new_for_pixbuf(windowIcon);

	dragHandle=xfdashboard_background_new();
	clutter_actor_set_position(dragHandle, inStageX, inStageY);
	clutter_actor_set_size(dragHandle, DEFAULT_DRAG_HANDLE_SIZE, DEFAULT_DRAG_HANDLE_SIZE);
	xfdashboard_background_set_image(XFDASHBOARD_BACKGROUND(dragHandle), CLUTTER_IMAGE(image));
	clutter_actor_add_child(CLUTTER_ACTOR(stage), dragHandle);

	clutter_drag_action_set_drag_handle(inAction, dragHandle);

	g_object_unref(image);
}

/* Drag of a live window ends */
static void _xfdashboard_windows_view_on_drag_end(ClutterDragAction *inAction,
													ClutterActor *inActor,
													gfloat inStageX,
													gfloat inStageY,
													ClutterModifierType inModifiers,
													gpointer inUserData)
{
	ClutterActor					*dragHandle;

	g_return_if_fail(CLUTTER_IS_DRAG_ACTION(inAction));
	g_return_if_fail(XFDASHBOARD_IS_LIVE_WINDOW(inActor));
	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inUserData));

	/* Destroy clone of application icon used as drag handle */
	dragHandle=clutter_drag_action_get_drag_handle(inAction);
	if(dragHandle)
	{
		clutter_drag_action_set_drag_handle(inAction, NULL);
		xfdashboard_actor_destroy(dragHandle);
	}

	/* Allow signal "clicked" from being emitted again */
	g_signal_handlers_unblock_by_func(inActor, _xfdashboard_windows_view_on_window_clicked, inUserData);
}

/* Hover preview: a window under the pointer moves to the center of the view
 * and grows, while everything else behind it is blurred and dimmed.
 */
typedef struct _XfdashboardWindowsViewHoverPreviewEnd		XfdashboardWindowsViewHoverPreviewEnd;
struct _XfdashboardWindowsViewHoverPreviewEnd
{
	GWeakRef							view;
	GWeakRef							source;
};

static gboolean _xfdashboard_windows_view_hover_preview_is_animated(void)
{
	return(xfdashboard_settings_get_enable_animations(xfdashboard_core_get_settings(NULL)));
}

/* Get blur effect at an actor, and create it if needed */
static XfdashboardBlurEffect* _xfdashboard_windows_view_hover_preview_get_blur(XfdashboardWindowsView *self,
																				ClutterActor *inActor,
																				gboolean inCreate)
{
	ClutterEffect						*effect;

	effect=clutter_actor_get_effect(inActor, HOVER_PREVIEW_BLUR_EFFECT);
	if(!effect && inCreate)
	{
		effect=xfdashboard_blur_effect_new();
		xfdashboard_blur_effect_set_strength(XFDASHBOARD_BLUR_EFFECT(effect), 0.0f);
		clutter_actor_add_effect_with_name(inActor, HOVER_PREVIEW_BLUR_EFFECT, effect);
	}

	if(effect && self->priv->hoverPreviewBlur!=xfdashboard_blur_effect_get_radius(XFDASHBOARD_BLUR_EFFECT(effect)))
	{
		xfdashboard_blur_effect_set_radius(XFDASHBOARD_BLUR_EFFECT(effect), self->priv->hoverPreviewBlur);
	}

	return(effect ? XFDASHBOARD_BLUR_EFFECT(effect) : NULL);
}

/* Fade blur of an actor in or out */
static void _xfdashboard_windows_view_hover_preview_set_actor_blur(XfdashboardWindowsView *self,
																	ClutterActor *inActor,
																	gfloat inStrength,
																	gboolean inAnimate)
{
	XfdashboardBlurEffect				*effect;
	ClutterTransition					*transition;
	gfloat								strength;

	effect=_xfdashboard_windows_view_hover_preview_get_blur(self, inActor, inStrength>0.0f);
	if(!effect) return;

	clutter_actor_remove_transition(inActor, HOVER_PREVIEW_BLUR_TRANSITION);

	strength=xfdashboard_blur_effect_get_strength(effect);
	if(!inAnimate || strength==inStrength || !_xfdashboard_windows_view_hover_preview_is_animated())
	{
		xfdashboard_blur_effect_set_strength(effect, inStrength);
		return;
	}

	transition=clutter_property_transition_new("@effects." HOVER_PREVIEW_BLUR_EFFECT ".strength");
	clutter_transition_set_from(transition, G_TYPE_FLOAT, strength);
	clutter_transition_set_to(transition, G_TYPE_FLOAT, inStrength);
	clutter_timeline_set_duration(CLUTTER_TIMELINE(transition), HOVER_PREVIEW_DURATION);
	clutter_timeline_set_progress_mode(CLUTTER_TIMELINE(transition), CLUTTER_EASE_OUT_CUBIC);
	clutter_actor_add_transition(inActor, HOVER_PREVIEW_BLUR_TRANSITION, transition);
	g_object_unref(transition);
}

/* Find the stage interface of this view and the desktop background behind
 * it. The background is drawn by a layer of the stage below all stage
 * interfaces, so it needs its own blur.
 */
static void _xfdashboard_windows_view_hover_preview_find_blur_actors(XfdashboardWindowsView *self)
{
	XfdashboardWindowsViewPrivate		*priv;
	XfdashboardStageInterface			*stageInterface;
	ClutterActor						*stage;
	ClutterActor						*child;

	priv=self->priv;

	if(!priv->hoverPreviewBlurActor)
	{
		stageInterface=xfdashboard_get_stage_of_actor(CLUTTER_ACTOR(self));
		if(stageInterface)
		{
			priv->hoverPreviewBlurActor=CLUTTER_ACTOR(stageInterface);
			g_object_add_weak_pointer(G_OBJECT(priv->hoverPreviewBlurActor), (gpointer*)&priv->hoverPreviewBlurActor);
		}
	}

	if(!priv->hoverPreviewBlurBackground && priv->hoverPreviewBlurActor)
	{
		stage=clutter_actor_get_parent(priv->hoverPreviewBlurActor);
		for(child=stage ? clutter_actor_get_first_child(stage) : NULL;
			child && child!=priv->hoverPreviewBlurActor && !XFDASHBOARD_IS_STAGE_INTERFACE(child);
			child=clutter_actor_get_next_sibling(child))
		{
			/* The image layer has content, the color layer has none */
			if(clutter_actor_get_content(child))
			{
				priv->hoverPreviewBlurBackground=child;
				g_object_add_weak_pointer(G_OBJECT(priv->hoverPreviewBlurBackground), (gpointer*)&priv->hoverPreviewBlurBackground);
				break;
			}
		}
	}
}

/* Fade blur behind preview in or out */
static void _xfdashboard_windows_view_hover_preview_set_blur(XfdashboardWindowsView *self,
																gfloat inStrength,
																gboolean inAnimate)
{
	XfdashboardWindowsViewPrivate		*priv;

	priv=self->priv;

	if(inStrength>0.0f) _xfdashboard_windows_view_hover_preview_find_blur_actors(self);

	if(priv->hoverPreviewBlurBackground)
	{
		_xfdashboard_windows_view_hover_preview_set_actor_blur(self, priv->hoverPreviewBlurBackground, inStrength, inAnimate);
	}

	if(priv->hoverPreviewBlurActor)
	{
		_xfdashboard_windows_view_hover_preview_set_actor_blur(self, priv->hoverPreviewBlurActor, inStrength, inAnimate);
	}
}

/* Preview has moved back to its window and can be removed */
static void _xfdashboard_windows_view_hover_preview_end_free(gpointer inData, GClosure *inClosure)
{
	XfdashboardWindowsViewHoverPreviewEnd	*data=(XfdashboardWindowsViewHoverPreviewEnd*)inData;

	g_weak_ref_clear(&data->view);
	g_weak_ref_clear(&data->source);
	g_free(data);
}

static void _xfdashboard_windows_view_hover_preview_on_end(ClutterActor *inPreview,
															gpointer inUserData)
{
	XfdashboardWindowsViewHoverPreviewEnd	*data=(XfdashboardWindowsViewHoverPreviewEnd*)inUserData;
	XfdashboardWindowsView					*view;
	ClutterActor							*source;

	/* Show window again unless it is shown in a new preview now */
	view=g_weak_ref_get(&data->view);
	source=g_weak_ref_get(&data->source);
	if(source &&
		(!view || view->priv->hoverPreviewSource!=source))
	{
		clutter_actor_set_opacity(source, 255);
	}
	if(source) g_object_unref(source);
	if(view) g_object_unref(view);

	/* Handlers are freed when the actor is destroyed */
	clutter_actor_destroy(inPreview);
}

/* Move current preview back to its window */
static void _xfdashboard_windows_view_hover_preview_dismiss(XfdashboardWindowsView *self,
																gboolean inAnimate,
																gboolean inEndBlur)
{
	XfdashboardWindowsViewPrivate			*priv;
	ClutterActor							*preview;
	ClutterActor							*source;
	XfdashboardWindowsViewHoverPreviewEnd	*data;
	gboolean								isAnimated;

	priv=self->priv;

	/* Stop any pending timer */
	if(priv->hoverPreviewEndID)
	{
		g_source_remove(priv->hoverPreviewEndID);
		priv->hoverPreviewEndID=0;
	}

	if(inEndBlur) _xfdashboard_windows_view_hover_preview_set_blur(self, 0.0f, inAnimate);

	priv->hoverPreviewCycled=FALSE;

	preview=priv->hoverPreviewActor;
	source=priv->hoverPreviewSource;
	if(priv->hoverPreviewActor)
	{
		g_object_remove_weak_pointer(G_OBJECT(priv->hoverPreviewActor), (gpointer*)&priv->hoverPreviewActor);
		priv->hoverPreviewActor=NULL;
	}
	priv->hoverPreviewSource=NULL;

	if(!preview)
	{
		if(source) clutter_actor_set_opacity(source, 255);
		return;
	}

	/* Let preview move back and remove it when done */
	data=g_new0(XfdashboardWindowsViewHoverPreviewEnd, 1);
	g_weak_ref_init(&data->view, self);
	g_weak_ref_init(&data->source, source);
	g_signal_connect_data(preview,
							"transitions-completed",
							G_CALLBACK(_xfdashboard_windows_view_hover_preview_on_end),
							data,
							_xfdashboard_windows_view_hover_preview_end_free,
							0);

	isAnimated=inAnimate && _xfdashboard_windows_view_hover_preview_is_animated();
	clutter_actor_save_easing_state(preview);
	clutter_actor_set_easing_duration(preview, isAnimated ? HOVER_PREVIEW_DURATION : 0);
	clutter_actor_set_easing_mode(preview, CLUTTER_EASE_OUT_CUBIC);
	if(source && clutter_actor_is_mapped(source))
	{
		gfloat								x, y, width, height;

		clutter_actor_get_transformed_position(source, &x, &y);
		clutter_actor_get_transformed_size(source, &width, &height);
		clutter_actor_set_position(preview, x, y);
		clutter_actor_set_size(preview, width, height);
	}
		else clutter_actor_set_opacity(preview, 0);
	clutter_actor_restore_easing_state(preview);

	/* Nothing to wait for if nothing is animated */
	if(!clutter_actor_get_transition(preview, "x") &&
		!clutter_actor_get_transition(preview, "y") &&
		!clutter_actor_get_transition(preview, "width") &&
		!clutter_actor_get_transition(preview, "height") &&
		!clutter_actor_get_transition(preview, "opacity"))
	{
		_xfdashboard_windows_view_hover_preview_on_end(preview, data);
	}
}

/* Show preview of a live window */
static void _xfdashboard_windows_view_hover_preview_show(XfdashboardWindowsView *self,
															ClutterActor *inLiveWindow)
{
	XfdashboardWindowsViewPrivate		*priv;
	XfdashboardWindowTrackerWindow		*window;
	ClutterActor						*stage;
	ClutterActor						*preview;
	gfloat								sourceX, sourceY, sourceWidth, sourceHeight;
	gfloat								areaX, areaY, areaWidth, areaHeight;
	gint								windowWidth, windowHeight;
	gfloat								scale, width, height;

	priv=self->priv;

	if(priv->hoverPreviewEndID)
	{
		g_source_remove(priv->hoverPreviewEndID);
		priv->hoverPreviewEndID=0;
	}

	/* Do nothing if this window is shown already */
	if(priv->hoverPreviewActor && priv->hoverPreviewSource==inLiveWindow) return;

	stage=clutter_actor_get_stage(CLUTTER_ACTOR(self));
	window=xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(inLiveWindow));
	if(!stage || !window || !clutter_actor_is_mapped(inLiveWindow)) return;

	xfdashboard_window_tracker_window_get_geometry(window, NULL, NULL, &windowWidth, &windowHeight);
	if(windowWidth<=0 || windowHeight<=0) return;

	/* Move any other preview back but keep the blur */
	_xfdashboard_windows_view_hover_preview_dismiss(self, TRUE, FALSE);

	/* Get size of the window in view and of the view on the screen */
	clutter_actor_get_transformed_position(inLiveWindow, &sourceX, &sourceY);
	clutter_actor_get_transformed_size(inLiveWindow, &sourceWidth, &sourceHeight);
	clutter_actor_get_transformed_position(CLUTTER_ACTOR(self), &areaX, &areaY);
	clutter_actor_get_transformed_size(CLUTTER_ACTOR(self), &areaWidth, &areaHeight);

	/* Make it as large as allowed, but not larger than the window, and
	 * never smaller than it is in the view.
	 */
	scale=MIN((areaWidth*priv->hoverPreviewSize)/windowWidth, (areaHeight*priv->hoverPreviewSize)/windowHeight);
	scale=MIN(scale, 1.0f);
	width=MAX(windowWidth*scale, sourceWidth);
	height=MAX(windowHeight*scale, sourceHeight);

	/* Create preview at the place of the window in view */
	preview=xfdashboard_live_window_simple_new_for_window(window);
	clutter_actor_set_reactive(preview, FALSE);
	xfdashboard_stylable_add_class(XFDASHBOARD_STYLABLE(preview), "hover-preview");
	clutter_actor_set_position(preview, sourceX, sourceY);
	clutter_actor_set_size(preview, sourceWidth, sourceHeight);
	clutter_actor_add_child(stage, preview);

	priv->hoverPreviewActor=preview;
	g_object_add_weak_pointer(G_OBJECT(priv->hoverPreviewActor), (gpointer*)&priv->hoverPreviewActor);
	priv->hoverPreviewSource=inLiveWindow;

	/* Hide the window in view so that it looks like it moves out */
	clutter_actor_set_opacity(inLiveWindow, 0);

	/* Move it to the center */
	clutter_actor_save_easing_state(preview);
	clutter_actor_set_easing_duration(preview, _xfdashboard_windows_view_hover_preview_is_animated() ? HOVER_PREVIEW_DURATION : 0);
	clutter_actor_set_easing_mode(preview, CLUTTER_EASE_OUT_CUBIC);
	clutter_actor_set_position(preview,
								floorf(areaX+((areaWidth-width)/2.0f)),
								floorf(areaY+((areaHeight-height)/2.0f)));
	clutter_actor_set_size(preview, floorf(width), floorf(height));
	clutter_actor_restore_easing_state(preview);

	/* Blur everything behind */
	_xfdashboard_windows_view_hover_preview_set_blur(self, 1.0f, TRUE);
}

/* Move preview to next or previous window in this view (inDirection 1 or -1) */
static void _xfdashboard_windows_view_hover_preview_cycle(XfdashboardWindowsView *self, gint inDirection)
{
	XfdashboardWindowsViewPrivate		*priv;
	ClutterActorIter					iter;
	ClutterActor						*child;
	GPtrArray							*windows;
	guint								index;
	ClutterActor						*next;

	priv=self->priv;

	if(!priv->hoverPreviewActor || !priv->hoverPreviewSource) return;

	/* Get windows in the order they are shown */
	windows=g_ptr_array_new();
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(self));
	while(clutter_actor_iter_next(&iter, &child))
	{
		if(XFDASHBOARD_IS_LIVE_WINDOW_SIMPLE(child) && clutter_actor_is_mapped(child))
		{
			g_ptr_array_add(windows, child);
		}
	}

	if(windows->len>1 && g_ptr_array_find(windows, priv->hoverPreviewSource, &index))
	{
		next=CLUTTER_ACTOR(g_ptr_array_index(windows, (index+windows->len+inDirection)%windows->len));

		_xfdashboard_windows_view_hover_preview_show(self, next);
		if(priv->hoverPreviewSource==next)
		{
			/* Pointer may still rest on another window, so clicks and leaving
			 * must now refer to the previewed window.
			 */
			priv->hoverPreviewCycled=TRUE;
			xfdashboard_focusable_set_selection(XFDASHBOARD_FOCUSABLE(self), next);
		}
	}

	g_ptr_array_free(windows, TRUE);
}

/* Handle horizontal scroll (e.g. two finger swipe) while a window is previewed */
static gboolean _xfdashboard_windows_view_hover_preview_on_scroll(XfdashboardWindowsView *self,
																	ClutterEvent *inEvent)
{
	XfdashboardWindowsViewPrivate		*priv;
	gdouble								deltaX, deltaY;
	gint64								now;

	priv=self->priv;

	if(!priv->hoverPreviewActor) return(CLUTTER_EVENT_PROPAGATE);

	switch(clutter_event_get_scroll_direction(inEvent))
	{
		case CLUTTER_SCROLL_LEFT:
			_xfdashboard_windows_view_hover_preview_cycle(self, -1);
			return(CLUTTER_EVENT_STOP);

		case CLUTTER_SCROLL_RIGHT:
			_xfdashboard_windows_view_hover_preview_cycle(self, 1);
			return(CLUTTER_EVENT_STOP);

		case CLUTTER_SCROLL_SMOOTH:
			clutter_event_get_scroll_delta(inEvent, &deltaX, &deltaY);
			if(fabs(deltaX)<=fabs(deltaY)) return(CLUTTER_EVENT_PROPAGATE);

			/* Sum up a swipe and move one window each time it went far enough */
			now=g_get_monotonic_time();
			if(now-priv->hoverPreviewSwipeLastEvent>HOVER_PREVIEW_SWIPE_RESET*1000) priv->hoverPreviewSwipeDelta=0.0;
			priv->hoverPreviewSwipeLastEvent=now;
			priv->hoverPreviewSwipeDelta+=deltaX;

			if(fabs(priv->hoverPreviewSwipeDelta)>=HOVER_PREVIEW_SWIPE_DISTANCE &&
				now-priv->hoverPreviewSwipeLastMove>=HOVER_PREVIEW_SWIPE_INTERVAL*1000)
			{
				_xfdashboard_windows_view_hover_preview_cycle(self, priv->hoverPreviewSwipeDelta>0.0 ? 1 : -1);
				priv->hoverPreviewSwipeDelta=0.0;
				priv->hoverPreviewSwipeLastMove=now;
			}
			return(CLUTTER_EVENT_STOP);

		default:
			break;
	}

	return(CLUTTER_EVENT_PROPAGATE);
}

/* Remove preview, timers and blur at once */
static void _xfdashboard_windows_view_hover_preview_reset(XfdashboardWindowsView *self)
{
	XfdashboardWindowsViewPrivate		*priv;

	priv=self->priv;

	if(priv->hoverPreviewDelayID)
	{
		g_source_remove(priv->hoverPreviewDelayID);
		priv->hoverPreviewDelayID=0;
	}
	priv->hoverPreviewCandidate=NULL;

	_xfdashboard_windows_view_hover_preview_dismiss(self, FALSE, TRUE);

	if(priv->hoverPreviewBlurActor)
	{
		g_object_remove_weak_pointer(G_OBJECT(priv->hoverPreviewBlurActor), (gpointer*)&priv->hoverPreviewBlurActor);
		priv->hoverPreviewBlurActor=NULL;
	}

	if(priv->hoverPreviewBlurBackground)
	{
		g_object_remove_weak_pointer(G_OBJECT(priv->hoverPreviewBlurBackground), (gpointer*)&priv->hoverPreviewBlurBackground);
		priv->hoverPreviewBlurBackground=NULL;
	}
}

/* Pointer rested long enough on a window */
static gboolean _xfdashboard_windows_view_hover_preview_on_delay(gpointer inUserData)
{
	XfdashboardWindowsView				*self;
	XfdashboardWindowsViewPrivate		*priv;

	self=XFDASHBOARD_WINDOWS_VIEW(inUserData);
	priv=self->priv;

	priv->hoverPreviewDelayID=0;
	if(priv->hoverPreviewCandidate)
	{
		_xfdashboard_windows_view_hover_preview_show(self, priv->hoverPreviewCandidate);
		priv->hoverPreviewCandidate=NULL;
	}

	return(G_SOURCE_REMOVE);
}

/* Pointer left the previewed window and did not enter another one */
static gboolean _xfdashboard_windows_view_hover_preview_on_end_delay(gpointer inUserData)
{
	XfdashboardWindowsView				*self;

	self=XFDASHBOARD_WINDOWS_VIEW(inUserData);

	self->priv->hoverPreviewEndID=0;
	_xfdashboard_windows_view_hover_preview_dismiss(self, TRUE, TRUE);

	return(G_SOURCE_REMOVE);
}

/* Pointer entered a live window */
static gboolean _xfdashboard_windows_view_on_window_enter(XfdashboardWindowsView *self,
															ClutterEvent *inEvent,
															gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;
	ClutterActor						*liveWindow;
	ClutterActor						*related;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(CLUTTER_IS_ACTOR(inUserData), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;
	liveWindow=CLUTTER_ACTOR(inUserData);

	if(priv->hoverPreviewDelay==0) return(CLUTTER_EVENT_PROPAGATE);

	/* Ignore moves between the window and its buttons */
	related=clutter_event_get_related(inEvent);
	if(related && clutter_actor_contains(liveWindow, related)) return(CLUTTER_EVENT_PROPAGATE);

	/* Show at once if pointer moved here from another preview */
	if(priv->hoverPreviewActor)
	{
		_xfdashboard_windows_view_hover_preview_show(self, liveWindow);
		return(CLUTTER_EVENT_PROPAGATE);
	}

	/* Otherwise wait until pointer rests on window */
	if(priv->hoverPreviewDelayID) g_source_remove(priv->hoverPreviewDelayID);
	priv->hoverPreviewCandidate=liveWindow;
	priv->hoverPreviewDelayID=g_timeout_add(priv->hoverPreviewDelay, _xfdashboard_windows_view_hover_preview_on_delay, self);

	return(CLUTTER_EVENT_PROPAGATE);
}

/* Pointer left a live window */
static gboolean _xfdashboard_windows_view_on_window_leave(XfdashboardWindowsView *self,
															ClutterEvent *inEvent,
															gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;
	ClutterActor						*liveWindow;
	ClutterActor						*related;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(CLUTTER_IS_ACTOR(inUserData), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;
	liveWindow=CLUTTER_ACTOR(inUserData);

	related=clutter_event_get_related(inEvent);
	if(related && clutter_actor_contains(liveWindow, related)) return(CLUTTER_EVENT_PROPAGATE);

	if(priv->hoverPreviewCandidate==liveWindow)
	{
		if(priv->hoverPreviewDelayID)
		{
			g_source_remove(priv->hoverPreviewDelayID);
			priv->hoverPreviewDelayID=0;
		}
		priv->hoverPreviewCandidate=NULL;
	}

	/* Wait a moment, as the pointer may enter another window */
	if((priv->hoverPreviewSource==liveWindow || priv->hoverPreviewCycled) && !priv->hoverPreviewEndID)
	{
		priv->hoverPreviewEndID=g_timeout_add(HOVER_PREVIEW_END_DELAY, _xfdashboard_windows_view_hover_preview_on_end_delay, self);
	}

	return(CLUTTER_EVENT_PROPAGATE);
}

/* A live window is destroyed */
static void _xfdashboard_windows_view_on_window_destroy(XfdashboardWindowsView *self,
														gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;
	ClutterActor						*liveWindow;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;
	liveWindow=CLUTTER_ACTOR(inUserData);

	if(priv->hoverPreviewCandidate==liveWindow)
	{
		if(priv->hoverPreviewDelayID)
		{
			g_source_remove(priv->hoverPreviewDelayID);
			priv->hoverPreviewDelayID=0;
		}
		priv->hoverPreviewCandidate=NULL;
	}

	if(priv->hoverPreviewSource==liveWindow)
	{
		priv->hoverPreviewSource=NULL;
		_xfdashboard_windows_view_hover_preview_dismiss(self, TRUE, TRUE);
	}
}

/* A window was closed */
static void _xfdashboard_windows_view_on_window_closed(XfdashboardWindowsView *self,
														XfdashboardWindowTrackerWindow *inWindow,
														gpointer inUserData)
{
	XfdashboardWindowsViewPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(XFDASHBOARD_IS_WINDOW_TRACKER_WINDOW(inWindow));

	priv=self->priv;

	/* Remove its preview at once, as it has nothing left to show */
	if(priv->hoverPreviewActor &&
		xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(priv->hoverPreviewActor))==inWindow)
	{
		_xfdashboard_windows_view_hover_preview_set_blur(self, 0.0f, TRUE);
		_xfdashboard_windows_view_hover_preview_dismiss(self, FALSE, FALSE);
	}
}

/* Create actor for wnck-window and connect signals */
static XfdashboardLiveWindow* _xfdashboard_windows_view_create_actor(XfdashboardWindowsView *self,
																		XfdashboardWindowTrackerWindow *inWindow)
{
	ClutterActor	*actor;
	ClutterAction	*dragAction;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), NULL);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOW_TRACKER_WINDOW(inWindow), NULL);

	/* Check if window opened is a stage window */
	if(xfdashboard_window_tracker_window_is_stage(inWindow))
	{
		XFDASHBOARD_DEBUG(self, ACTOR, "Will not create live-window actor for stage window.");
		return(NULL);
	}

	/* Create actor and connect signals */
	actor=xfdashboard_live_window_new();
	g_signal_connect_swapped(actor, "clicked", G_CALLBACK(_xfdashboard_windows_view_on_window_clicked), self);
	g_signal_connect_swapped(actor, "close", G_CALLBACK(_xfdashboard_windows_view_on_window_close_clicked), self);
	g_signal_connect_swapped(actor, "geometry-changed", G_CALLBACK(_xfdashboard_windows_view_on_window_geometry_changed), self);
	g_signal_connect_swapped(actor, "visibility-changed", G_CALLBACK(_xfdashboard_windows_view_on_window_visibility_changed), self);
	g_signal_connect_swapped(actor, "enter-event", G_CALLBACK(_xfdashboard_windows_view_on_window_enter), self);
	g_signal_connect_swapped(actor, "leave-event", G_CALLBACK(_xfdashboard_windows_view_on_window_leave), self);
	g_signal_connect_swapped(actor, "destroy", G_CALLBACK(_xfdashboard_windows_view_on_window_destroy), self);
	xfdashboard_live_window_simple_set_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(actor), inWindow);

	dragAction=xfdashboard_drag_action_new_with_source(CLUTTER_ACTOR(self));
	clutter_drag_action_set_drag_threshold(CLUTTER_DRAG_ACTION(dragAction), -1, -1);
	clutter_actor_add_action(actor, dragAction);
	g_signal_connect(dragAction, "drag-begin", G_CALLBACK(_xfdashboard_windows_view_on_drag_begin), self);
	g_signal_connect(dragAction, "drag-end", G_CALLBACK(_xfdashboard_windows_view_on_drag_end), self);

	return(XFDASHBOARD_LIVE_WINDOW(actor));
}

/* Set active screen */
static void _xfdashboard_windows_view_set_active_workspace(XfdashboardWindowsView *self,
															XfdashboardWindowTrackerWorkspace *inWorkspace)
{
	XfdashboardWindowsViewPrivate			*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(inWorkspace==NULL || XFDASHBOARD_IS_WINDOW_TRACKER_WORKSPACE(inWorkspace));

	priv=XFDASHBOARD_WINDOWS_VIEW(self)->priv;

	/* Check if parent stage interface or workspace changed. If both have not
	 * changed do nothing and return immediately.
	 */
	if(!_xfdashboard_windows_view_update_stage_and_monitor(self) &&
		inWorkspace==priv->workspace)
	{
		return;
	}

	/* Freeze notification */
	g_object_freeze_notify(G_OBJECT(self));

	/* Set new workspace if changed */
	if(priv->workspace!=inWorkspace)
	{
		/* Set new workspace */
		priv->workspace=inWorkspace;

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_WORKSPACE]);
	}

	/* Recreate all window actors */
	_xfdashboard_windows_view_recreate_window_actors(self);

	/* Thaw notification */
	g_object_thaw_notify(G_OBJECT(self));
}

/* A scroll event occured in workspace selector (e.g. by mouse-wheel) */
static gboolean _xfdashboard_windows_view_on_scroll_event(ClutterActor *inActor,
															ClutterEvent *inEvent,
															gpointer inUserData)
{
	XfdashboardWindowsView					*self;
	XfdashboardWindowsViewPrivate			*priv;
	gint									direction;
	gint									workspace;
	gint									maxWorkspace;
	XfdashboardWindowTrackerWorkspace		*activeWorkspace;
	XfdashboardWindowTrackerWorkspace		*newWorkspace;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inActor), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(inEvent, CLUTTER_EVENT_PROPAGATE);

	self=XFDASHBOARD_WINDOWS_VIEW(inActor);
	priv=self->priv;

	/* Horizontal scroll moves preview through windows */
	if(_xfdashboard_windows_view_hover_preview_on_scroll(self, inEvent)==CLUTTER_EVENT_STOP) return(CLUTTER_EVENT_STOP);

	/* Do not handle event if scroll event of mouse-wheel should not
	 * change workspace. In this case propagate event to get it handled
	 * by next actor in chain.
	 */
	if(!priv->isScrollEventChangingWorkspace) return(CLUTTER_EVENT_PROPAGATE);

	/* Get direction of scroll event */
	switch(clutter_event_get_scroll_direction(inEvent))
	{
		case CLUTTER_SCROLL_UP:
		case CLUTTER_SCROLL_LEFT:
			direction=-1;
			break;

		case CLUTTER_SCROLL_DOWN:
		case CLUTTER_SCROLL_RIGHT:
			direction=1;
			break;

		/* Unhandled directions */
		default:
			XFDASHBOARD_DEBUG(self, ACTOR,
								"Cannot handle scroll direction %d in %s",
								clutter_event_get_scroll_direction(inEvent),
								G_OBJECT_TYPE_NAME(self));
			return(CLUTTER_EVENT_PROPAGATE);
	}

	/* Get next workspace in scroll direction */
	activeWorkspace=xfdashboard_window_tracker_get_active_workspace(priv->windowTracker);
	maxWorkspace=xfdashboard_window_tracker_get_workspaces_count(priv->windowTracker);

	workspace=xfdashboard_window_tracker_workspace_get_number(activeWorkspace)+direction;
	if(workspace<0 || workspace>=maxWorkspace) return(CLUTTER_EVENT_STOP);

	/* Activate new workspace */
	newWorkspace=xfdashboard_window_tracker_get_workspace_by_number(priv->windowTracker, workspace);
	xfdashboard_window_tracker_workspace_activate(newWorkspace);

	return(CLUTTER_EVENT_STOP);
}

/* Set flag if scroll events (e.g. mouse-wheel up or down) should change active workspace
 * and set up scroll event listener or remove an existing one.
 */
static void _xfdashboard_windows_view_set_scroll_event_changes_workspace(XfdashboardWindowsView *self, gboolean inMouseWheelChangingWorkspace)
{
	XfdashboardWindowsViewPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Set value if changed */
	if(priv->isScrollEventChangingWorkspace!=inMouseWheelChangingWorkspace)
	{
		/* Set value */
		priv->isScrollEventChangingWorkspace=inMouseWheelChangingWorkspace;

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_SCROLL_EVENT_CHANGES_WORKSPACE]);
	}
}

/* Set flag if this view should show all windows of all monitors or only the windows
 * which are at the monitor where this view is placed at.
 */
static void _xfdashboard_windows_view_set_filter_monitor_windows(XfdashboardWindowsView *self, gboolean inFilterMonitorWindows)
{
	XfdashboardWindowsViewPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Set value if changed */
	if(priv->filterMonitorWindows!=inFilterMonitorWindows)
	{
		/* Set value */
		priv->filterMonitorWindows=inFilterMonitorWindows;

		/* Recreate all window actors */
		_xfdashboard_windows_view_recreate_window_actors(self);

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_FILTER_MONITOR_WINDOWS]);
	}
}

/* Set flag if this view should show all windows of all workspaces or only the windows
 * which are at current workspace.
 */
static void _xfdashboard_windows_view_set_filter_workspace_windows(XfdashboardWindowsView *self, gboolean inFilterWorkspaceWindows)
{
	XfdashboardWindowsViewPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Set value if changed */
	if(priv->filterWorkspaceWindows!=inFilterWorkspaceWindows)
	{
		/* Set value */
		priv->filterWorkspaceWindows=inFilterWorkspaceWindows;

		/* Recreate all window actors */
		_xfdashboard_windows_view_recreate_window_actors(self);

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_FILTER_WORKSPACE_WINDOWS]);
	}
}

/* Action signal to close currently selected window was emitted */
static gboolean _xfdashboard_windows_view_window_close(XfdashboardWindowsView *self,
														XfdashboardFocusable *inSource,
														const gchar *inAction,
														ClutterEvent *inEvent)
{
	XfdashboardWindowsViewPrivate			*priv;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	/* Check if a window is currenly selected */
	if(!priv->selectedItem)
	{
		XFDASHBOARD_DEBUG(self, ACTOR, "No window to close is selected.");
		return(CLUTTER_EVENT_STOP);
	}

	/* Close selected window */
	_xfdashboard_windows_view_on_window_close_clicked(self, XFDASHBOARD_LIVE_WINDOW(priv->selectedItem));

	/* We handled this event */
	return(CLUTTER_EVENT_STOP);
}

/* Move currently selected window to workspace relative to its current one */
static gboolean _xfdashboard_windows_view_move_selected_to_workspace(XfdashboardWindowsView *self,
																		gint inOffset)
{
	XfdashboardWindowsViewPrivate			*priv;
	XfdashboardWindowTrackerWindow			*window;
	XfdashboardWindowTrackerWorkspace		*workspace;
	gint									target;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	/* Check if a window is currently selected */
	if(!priv->selectedItem) return(CLUTTER_EVENT_STOP);

	window=xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(priv->selectedItem));
	if(!window) return(CLUTTER_EVENT_STOP);

	/* Pinned windows are on all workspaces and cannot be moved to a single one */
	if(xfdashboard_window_tracker_window_get_state(window) & XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_PINNED)
	{
		return(CLUTTER_EVENT_STOP);
	}

	workspace=xfdashboard_window_tracker_window_get_workspace(window);
	if(!workspace) return(CLUTTER_EVENT_STOP);

	/* Do not wrap around at first or last workspace */
	target=xfdashboard_window_tracker_workspace_get_number(workspace)+inOffset;
	if(target<0 ||
		target>=xfdashboard_window_tracker_get_workspaces_count(priv->windowTracker))
	{
		return(CLUTTER_EVENT_STOP);
	}

	workspace=xfdashboard_window_tracker_get_workspace_by_number(priv->windowTracker, target);
	if(workspace) xfdashboard_window_tracker_window_move_to_workspace(window, workspace);

	return(CLUTTER_EVENT_STOP);
}

/* Action signals to move selected window to previous or next workspace were emitted */
static gboolean _xfdashboard_windows_view_window_move_to_previous_workspace(XfdashboardWindowsView *self,
								XfdashboardFocusable *inSource,
								const gchar *inAction,
								ClutterEvent *inEvent)
{
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	return(_xfdashboard_windows_view_move_selected_to_workspace(self, -1));
}

static gboolean _xfdashboard_windows_view_window_move_to_next_workspace(XfdashboardWindowsView *self,
								XfdashboardFocusable *inSource,
								const gchar *inAction,
								ClutterEvent *inEvent)
{
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	return(_xfdashboard_windows_view_move_selected_to_workspace(self, 1));
}

/* Action signal to minimize or restore currently selected window was emitted */
static gboolean _xfdashboard_windows_view_window_toggle_minimize(XfdashboardWindowsView *self,
								XfdashboardFocusable *inSource,
								const gchar *inAction,
								ClutterEvent *inEvent)
{
	XfdashboardWindowsViewPrivate			*priv;
	XfdashboardWindowTrackerWindow			*window;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	/* Check if a window is currently selected */
	if(!priv->selectedItem) return(CLUTTER_EVENT_STOP);

	window=xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(priv->selectedItem));
	if(!window) return(CLUTTER_EVENT_STOP);

	/* Minimized windows are still shown in this view so allow to restore them */
	if(xfdashboard_window_tracker_window_get_state(window) & XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_MINIMIZED)
	{
		xfdashboard_window_tracker_window_show(window);
	}
		else xfdashboard_window_tracker_window_hide(window);

	return(CLUTTER_EVENT_STOP);
}

/* Action signal to close all windows shown in this view was emitted */
static gboolean _xfdashboard_windows_view_windows_close_all(XfdashboardWindowsView *self,
								XfdashboardFocusable *inSource,
								const gchar *inAction,
								ClutterEvent *inEvent)
{
	XfdashboardWindowsViewPrivate			*priv;
	ClutterActor							*child;
	ClutterActorIter						iter;
	XfdashboardWindowTrackerWindow			*window;
	GList									*windows;
	GList									*entry;
	gboolean								isConfirmed;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	/* Collect windows first because closing them modifies the list of actors */
	windows=NULL;
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(self));
	while(clutter_actor_iter_next(&iter, &child))
	{
		if(!XFDASHBOARD_IS_LIVE_WINDOW(child) || !clutter_actor_is_visible(child)) continue;

		window=xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(child));
		if(window &&
			(xfdashboard_window_tracker_window_get_actions(window) & XFDASHBOARD_WINDOW_TRACKER_WINDOW_ACTION_CLOSE))
		{
			windows=g_list_prepend(windows, g_object_ref(window));
		}
	}

	/* The action must be repeated in time to confirm it. Also ask again if any
	 * window was added or removed, so only windows the user was asked for are
	 * closed.
	 */
	isConfirmed=(windows &&
					priv->closeAllWindows &&
					(g_get_monotonic_time()-priv->closeAllTime)<=CLOSE_ALL_CONFIRM_TIMEOUT &&
					g_list_length(windows)==g_list_length(priv->closeAllWindows));
	for(entry=windows; isConfirmed && entry; entry=g_list_next(entry))
	{
		if(!g_list_find(priv->closeAllWindows, entry->data)) isConfirmed=FALSE;
	}

	g_list_free_full(priv->closeAllWindows, g_object_unref);
	priv->closeAllWindows=NULL;

	if(!isConfirmed)
	{
		if(windows)
		{
			xfdashboard_notify(CLUTTER_ACTOR(self),
								"dialog-warning",
								_("Repeat shortcut to close all windows in view (%u)"),
								g_list_length(windows));
		}

		/* Take over list of windows to check it when action is repeated */
		priv->closeAllWindows=windows;
		priv->closeAllTime=g_get_monotonic_time();

		return(CLUTTER_EVENT_STOP);
	}

	/* Politely request each window to close. Applications may still ask
	 * the user, e.g. because of unsaved changes.
	 */
	for(entry=windows; entry; entry=g_list_next(entry))
	{
		xfdashboard_window_tracker_window_close(XFDASHBOARD_WINDOW_TRACKER_WINDOW(entry->data));
	}

	g_list_free_full(windows, g_object_unref);

	return(CLUTTER_EVENT_STOP);
}

/* Get area of monitor which is not covered by panels or docks */
static gboolean _xfdashboard_windows_view_get_workarea(XfdashboardWindowTrackerMonitor *inMonitor,
														GdkRectangle *outArea)
{
	GdkMonitor								*monitor;
	gint									x, y, width, height;
	gint									scale;

	xfdashboard_window_tracker_monitor_get_geometry(inMonitor, &x, &y, &width, &height);

	/* GDK uses scaled coordinates but windows are placed in real pixels. On X11
	 * the scale factor is the same for all monitors.
	 */
	monitor=gdk_display_get_monitor(gdk_display_get_default(), 0);
	if(!monitor) return(FALSE);
	scale=gdk_monitor_get_scale_factor(monitor);

	monitor=gdk_display_get_monitor_at_point(gdk_display_get_default(),
												(x+width/2)/scale,
												(y+height/2)/scale);
	if(!monitor) return(FALSE);

	gdk_monitor_get_workarea(monitor, outArea);
	outArea->x*=scale;
	outArea->y*=scale;
	outArea->width*=scale;
	outArea->height*=scale;

	return(TRUE);
}

/* Check if window can be tiled at monitor */
static gboolean _xfdashboard_windows_view_can_tile_window(XfdashboardWindowsView *self,
															XfdashboardWindowTrackerWindow *inWindow,
															XfdashboardWindowTrackerMonitor *inMonitor)
{
	XfdashboardWindowsViewPrivate			*priv;
	XfdashboardWindowTrackerWindowState		state;

	priv=self->priv;
	state=xfdashboard_window_tracker_window_get_state(inWindow);

	/* Leave hidden, fullscreen and pinned windows as well as dialogs alone */
	if(state & (XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_HIDDEN |
				XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_MINIMIZED |
				XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_FULLSCREEN |
				XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_PINNED))
	{
		return(FALSE);
	}

	if(xfdashboard_window_tracker_window_get_parent(inWindow)) return(FALSE);

	/* The view may show windows of other workspaces or monitors */
	if(!xfdashboard_window_tracker_window_is_on_workspace(inWindow, priv->workspace)) return(FALSE);

	if(xfdashboard_window_tracker_supports_multiple_monitors(priv->windowTracker) &&
		!xfdashboard_window_tracker_window_is_on_monitor(inWindow, inMonitor))
	{
		return(FALSE);
	}

	return(TRUE);
}

/* Free data of window waiting to be tiled and stop waiting */
static void _xfdashboard_windows_view_tiling_pending_free(gpointer inData)
{
	XfdashboardWindowsViewTilingPending		*pending=(XfdashboardWindowsViewTilingPending*)inData;

	if(pending->sourceID) g_source_remove(pending->sourceID);
	g_free(pending);
}

/* Tile window as soon as it is not maximized anymore */
static gboolean _xfdashboard_windows_view_on_tiling_pending(gpointer inUserData)
{
	XfdashboardWindowsViewTilingPending		*pending=(XfdashboardWindowsViewTilingPending*)inUserData;
	XfdashboardWindowsViewTilingRestore		*restore;
	XfdashboardWindowTrackerWindow			*window=pending->window;

	if(xfdashboard_window_tracker_window_get_state(window) & XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_MAXIMIZED)
	{
		/* Window manager has not handled the request yet so keep on waiting */
		pending->tries++;
		if(pending->tries<TILING_PENDING_MAX_TRIES) return(G_SOURCE_CONTINUE);
	}
		else
		{
			/* Window has its normal geometry now, so remember it for restore */
			restore=g_object_get_data(G_OBJECT(window), TILING_RESTORE_DATA);
			if(restore && !restore->hasGeometry)
			{
				xfdashboard_window_tracker_window_get_geometry(window,
																&restore->x,
																&restore->y,
																&restore->width,
																&restore->height);
				restore->hasGeometry=TRUE;
			}

			xfdashboard_window_tracker_window_set_frame_geometry(window,
																	pending->area.x,
																	pending->area.y,
																	pending->area.width,
																	pending->area.height);
		}

	/* This source is removed by its return value, so only release data */
	pending->sourceID=0;
	g_object_set_data(G_OBJECT(window), TILING_PENDING_DATA, NULL);

	return(G_SOURCE_REMOVE);
}

/* Action signal to arrange windows with next tiling layout was emitted */
static gboolean _xfdashboard_windows_view_windows_tile_next(XfdashboardWindowsView *self,
								XfdashboardFocusable *inSource,
								const gchar *inAction,
								ClutterEvent *inEvent)
{
	XfdashboardWindowsViewPrivate			*priv;
	XfdashboardWindowTrackerMonitor			*monitor;
	XfdashboardWindowTrackerWindow			*window;
	XfdashboardWindowTrackerWindowState		state;
	XfdashboardTiling						layout;
	ClutterActor							*child;
	ClutterActorIter						iter;
	GdkRectangle							workarea;
	GdkRectangle							*areas;
	GPtrArray								*windows;
	guint									i;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	if(!priv->workspace) return(CLUTTER_EVENT_STOP);

	monitor=priv->currentMonitor;
	if(!monitor) monitor=xfdashboard_window_tracker_get_primary_monitor(priv->windowTracker);
	if(!monitor || !_xfdashboard_windows_view_get_workarea(monitor, &workarea)) return(CLUTTER_EVENT_STOP);

	/* Collect windows to tile. The selected window is always the first one
	 * as it gets the largest area at some layouts.
	 */
	windows=g_ptr_array_new();
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(self));
	while(clutter_actor_iter_next(&iter, &child))
	{
		if(!XFDASHBOARD_IS_LIVE_WINDOW(child)) continue;

		window=xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(child));
		if(!window || !_xfdashboard_windows_view_can_tile_window(self, window, monitor)) continue;

		if((gpointer)child==priv->selectedItem) g_ptr_array_insert(windows, 0, window);
			else g_ptr_array_add(windows, window);
	}

	if(windows->len==0)
	{
		g_ptr_array_unref(windows);
		return(CLUTTER_EVENT_STOP);
	}

	/* Each workspace remembers its own layout */
	layout=GPOINTER_TO_INT(g_object_get_data(G_OBJECT(priv->workspace), TILING_LAYOUT_DATA));
	g_object_set_data(G_OBJECT(priv->workspace),
						TILING_LAYOUT_DATA,
						GINT_TO_POINTER((layout+1) % XFDASHBOARD_TILING_LAST));

	areas=g_new0(GdkRectangle, windows->len);
	if(!_xfdashboard_tiling_calculate(layout, &workarea, TILING_GAP, windows->len, areas))
	{
		xfdashboard_notify(CLUTTER_ACTOR(self),
							"dialog-warning",
							_("Too many windows for layout '%s'"),
							_xfdashboard_tiling_get_name(layout));
		g_free(areas);
		g_ptr_array_unref(windows);
		return(CLUTTER_EVENT_STOP);
	}

	for(i=0; i<windows->len; i++)
	{
		window=XFDASHBOARD_WINDOW_TRACKER_WINDOW(g_ptr_array_index(windows, i));
		state=xfdashboard_window_tracker_window_get_state(window);

		/* Remember geometry before window was tiled the first time */
		if(!g_object_get_data(G_OBJECT(window), TILING_RESTORE_DATA))
		{
			XfdashboardWindowsViewTilingRestore	*restore;

			restore=g_new0(XfdashboardWindowsViewTilingRestore, 1);
			restore->isMaximized=!!(state & XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_MAXIMIZED);

			/* The normal geometry of a maximized window is not known yet */
			if(!restore->isMaximized)
			{
				xfdashboard_window_tracker_window_get_geometry(window,
																&restore->x,
																&restore->y,
																&restore->width,
																&restore->height);
				restore->hasGeometry=TRUE;
			}
			g_object_set_data_full(G_OBJECT(window), TILING_RESTORE_DATA, restore, g_free);
		}

		/* Stop waiting to tile this window with a previous layout */
		g_object_set_data(G_OBJECT(window), TILING_PENDING_DATA, NULL);

		/* Maximized windows cannot be resized. The size of the window frame also
		 * differs when it is maximized, so wait until it is not anymore.
		 */
		if(state & XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_MAXIMIZED)
		{
			XfdashboardWindowsViewTilingPending	*pending;

			pending=g_new0(XfdashboardWindowsViewTilingPending, 1);
			pending->window=window;
			pending->area=areas[i];
			pending->sourceID=g_timeout_add(TILING_PENDING_INTERVAL,
											_xfdashboard_windows_view_on_tiling_pending,
											pending);
			g_object_set_data_full(G_OBJECT(window),
									TILING_PENDING_DATA,
									pending,
									_xfdashboard_windows_view_tiling_pending_free);

			xfdashboard_window_tracker_window_set_state(window,
														state & ~XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_MAXIMIZED);
			continue;
		}

		xfdashboard_window_tracker_window_set_frame_geometry(window,
																areas[i].x,
																areas[i].y,
																areas[i].width,
																areas[i].height);
	}

	xfdashboard_notify(CLUTTER_ACTOR(self),
						"view-grid-symbolic",
						_("Layout: %s"),
						_xfdashboard_tiling_get_name(layout));

	g_free(areas);
	g_ptr_array_unref(windows);

	return(CLUTTER_EVENT_STOP);
}

/* Action signal to restore windows to their geometry before tiling was emitted */
static gboolean _xfdashboard_windows_view_windows_tile_restore(XfdashboardWindowsView *self,
								XfdashboardFocusable *inSource,
								const gchar *inAction,
								ClutterEvent *inEvent)
{
	XfdashboardWindowsViewPrivate			*priv;
	XfdashboardWindowsViewTilingRestore		*restore;
	XfdashboardWindowTrackerWindow			*window;
	ClutterActor							*child;
	ClutterActorIter						iter;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(self));
	while(clutter_actor_iter_next(&iter, &child))
	{
		if(!XFDASHBOARD_IS_LIVE_WINDOW(child)) continue;

		window=xfdashboard_live_window_simple_get_window(XFDASHBOARD_LIVE_WINDOW_SIMPLE(child));
		if(!window) continue;

		/* Stop waiting to tile this window */
		g_object_set_data(G_OBJECT(window), TILING_PENDING_DATA, NULL);

		restore=g_object_get_data(G_OBJECT(window), TILING_RESTORE_DATA);
		if(!restore) continue;

		/* Also restore normal geometry of maximized windows, so they get it back
		 * when they are unmaximized later.
		 */
		if(restore->hasGeometry)
		{
			xfdashboard_window_tracker_window_set_geometry(window,
															restore->x,
															restore->y,
															restore->width,
															restore->height);
		}

		if(restore->isMaximized)
		{
			xfdashboard_window_tracker_window_set_state(window,
														xfdashboard_window_tracker_window_get_state(window) |
														XFDASHBOARD_WINDOW_TRACKER_WINDOW_STATE_MAXIMIZED);
		}

		/* This also releases the remembered geometry */
		g_object_set_data(G_OBJECT(window), TILING_RESTORE_DATA, NULL);
	}

	/* Begin with first layout again */
	if(priv->workspace) g_object_set_data(G_OBJECT(priv->workspace), TILING_LAYOUT_DATA, NULL);

	return(CLUTTER_EVENT_STOP);
}

/* Action signal to show window numbers was emitted */
static gboolean _xfdashboard_windows_view_windows_show_numbers(XfdashboardWindowsView *self,
																XfdashboardFocusable *inSource,
																const gchar *inAction,
																ClutterEvent *inEvent)
{
	XfdashboardWindowsViewPrivate			*priv;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	/* If window numbers are already shown do nothing */
	if(priv->isWindowsNumberShown) return(CLUTTER_EVENT_PROPAGATE);

	/* Set flag that window numbers are shown already
	 * to prevent do it twice concurrently.
	 */
	priv->isWindowsNumberShown=TRUE;

	/* Show window numbers */
	_xfdashboard_windows_view_update_window_number_in_actors(self);

	/* Action handled but do not prevent further processing */
	return(CLUTTER_EVENT_PROPAGATE);
}

/* Action signal to hide window numbers was emitted */
static gboolean _xfdashboard_windows_view_windows_hide_numbers(XfdashboardWindowsView *self,
																XfdashboardFocusable *inSource,
																const gchar *inAction,
																ClutterEvent *inEvent)
{
	XfdashboardWindowsViewPrivate			*priv;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inSource), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	/* If no window numbers are shown do nothing */
	if(!priv->isWindowsNumberShown) return(CLUTTER_EVENT_PROPAGATE);

	/* Set flag that window numbers are hidden already
	 * to prevent do it twice concurrently.
	 */
	priv->isWindowsNumberShown=FALSE;

	/* Hide window numbers */
	_xfdashboard_windows_view_update_window_number_in_actors(self);

	/* Action handled but do not prevent further processing */
	return(CLUTTER_EVENT_PROPAGATE);
}

/* Action signal to hide window numbers was emitted */
static gboolean _xfdashboard_windows_view_windows_activate_window_by_number(XfdashboardWindowsView *self,
																				guint inWindowNumber)
{
	ClutterActor						*child;
	ClutterActorIter					iter;

	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), CLUTTER_EVENT_PROPAGATE);

	/* Iterate through list of current actors and at each live window actor
	 * check if its window number matches the requested one. If it does
	 * activate this window.
	 */
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(self));
	while(clutter_actor_iter_next(&iter, &child))
	{
		guint							windowNumber;

		/* Only live window actors can be handled */
		if(!XFDASHBOARD_IS_LIVE_WINDOW(child)) continue;

		/* Get window number set at live window actor */
		windowNumber=0;
		g_object_get(child, "window-number", &windowNumber, NULL);

		/* If window number at live window actor matches requested one
		 * activate this window.
		 */
		if(windowNumber==inWindowNumber)
		{
			/* Activate window */
			_xfdashboard_windows_view_on_window_clicked(self, XFDASHBOARD_LIVE_WINDOW(child));

			/* Action was handled */
			return(CLUTTER_EVENT_STOP);
		}
	}

	/* If we get here the requested window was not found
	 * so this action could not be handled by this actor.
	 */
	return(CLUTTER_EVENT_PROPAGATE);
}

static gboolean _xfdashboard_windows_view_windows_activate_window_one(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 1));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_two(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 2));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_three(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 3));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_four(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 4));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_five(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 5));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_six(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 6));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_seven(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 7));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_eight(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 8));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_nine(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 9));
}

static gboolean _xfdashboard_windows_view_windows_activate_window_ten(XfdashboardWindowsView *self,
																		XfdashboardFocusable *inSource,
																		const gchar *inAction,
																		ClutterEvent *inEvent)
{
	return(_xfdashboard_windows_view_windows_activate_window_by_number(self, 10));
}

/* IMPLEMENTATION: Interface XfdashboardFocusable */

/* Determine if actor can get the focus */
static gboolean _xfdashboard_windows_view_focusable_can_focus(XfdashboardFocusable *inFocusable)
{
	XfdashboardWindowsView			*self;
	XfdashboardFocusableInterface	*selfIface;
	XfdashboardFocusableInterface	*parentIface;

	g_return_val_if_fail(XFDASHBOARD_IS_FOCUSABLE(inFocusable), FALSE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inFocusable), FALSE);

	self=XFDASHBOARD_WINDOWS_VIEW(inFocusable);

	/* Call parent class interface function */
	selfIface=XFDASHBOARD_FOCUSABLE_GET_IFACE(inFocusable);
	parentIface=g_type_interface_peek_parent(selfIface);

	if(parentIface && parentIface->can_focus)
	{
		if(!parentIface->can_focus(inFocusable)) return(FALSE);
	}

	/* If this view is not enabled it is not focusable */
	if(!xfdashboard_view_get_enabled(XFDASHBOARD_VIEW(self))) return(FALSE);

	/* If we get here this actor can be focused */
	return(TRUE);
}

/* Actor lost focus */
static void _xfdashboard_windows_view_focusable_unset_focus(XfdashboardFocusable *inFocusable)
{
	XfdashboardWindowsView			*self;
	XfdashboardFocusableInterface	*selfIface;
	XfdashboardFocusableInterface	*parentIface;

	g_return_if_fail(XFDASHBOARD_IS_FOCUSABLE(inFocusable));
	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inFocusable));

	self=XFDASHBOARD_WINDOWS_VIEW(inFocusable);

	/* Call parent class interface function */
	selfIface=XFDASHBOARD_FOCUSABLE_GET_IFACE(inFocusable);
	parentIface=g_type_interface_peek_parent(selfIface);

	if(parentIface && parentIface->unset_focus)
	{
		parentIface->unset_focus(inFocusable);
	}

	/* Actor lost focus so ensure window numbers are hiding again */
	_xfdashboard_windows_view_windows_hide_numbers(self, XFDASHBOARD_FOCUSABLE(self), NULL, NULL);
}

/* Determine if this actor supports selection */
static gboolean _xfdashboard_windows_view_focusable_supports_selection(XfdashboardFocusable *inFocusable)
{
	g_return_val_if_fail(XFDASHBOARD_IS_FOCUSABLE(inFocusable), FALSE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inFocusable), FALSE);

	/* This actor supports selection */
	return(TRUE);
}

/* Get current selection */
static ClutterActor* _xfdashboard_windows_view_focusable_get_selection(XfdashboardFocusable *inFocusable)
{
	XfdashboardWindowsView					*self;
	XfdashboardWindowsViewPrivate			*priv;

	g_return_val_if_fail(XFDASHBOARD_IS_FOCUSABLE(inFocusable), NULL);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inFocusable), NULL);

	self=XFDASHBOARD_WINDOWS_VIEW(inFocusable);
	priv=self->priv;

	/* Return current selection */
	return(priv->selectedItem);
}

/* Set new selection */
static gboolean _xfdashboard_windows_view_focusable_set_selection(XfdashboardFocusable *inFocusable,
																	ClutterActor *inSelection)
{
	XfdashboardWindowsView					*self;
	XfdashboardWindowsViewPrivate			*priv;

	g_return_val_if_fail(XFDASHBOARD_IS_FOCUSABLE(inFocusable), FALSE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inFocusable), FALSE);
	g_return_val_if_fail(!inSelection || CLUTTER_IS_ACTOR(inSelection), FALSE);

	self=XFDASHBOARD_WINDOWS_VIEW(inFocusable);
	priv=self->priv;

	/* Check that selection is a child of this actor */
	if(inSelection &&
		!clutter_actor_contains(CLUTTER_ACTOR(self), inSelection))
	{
		g_warning("%s is not a child of %s and cannot be selected",
					G_OBJECT_TYPE_NAME(inSelection),
					G_OBJECT_TYPE_NAME(self));

		return(FALSE);
	}

	/* Remove weak reference at current selection */
	if(priv->selectedItem)
	{
		g_object_remove_weak_pointer(G_OBJECT(priv->selectedItem), &priv->selectedItem);
	}

	/* Set new selection */
	priv->selectedItem=inSelection;

	/* Add weak reference at new selection */
	if(priv->selectedItem) g_object_add_weak_pointer(G_OBJECT(priv->selectedItem), &priv->selectedItem);

	/* New selection was set successfully */
	return(TRUE);
}

/* Find requested selection target depending of current selection */
static ClutterActor* _xfdashboard_windows_view_focusable_find_selection(XfdashboardFocusable *inFocusable,
																			ClutterActor *inSelection,
																			XfdashboardSelectionTarget inDirection)
{
	XfdashboardWindowsView					*self;
	XfdashboardWindowsViewPrivate			*priv;
	ClutterActor							*selection;
	ClutterActor							*newSelection;
	gint									numberChildren;
	gint									rows;
	gint									columns;
	gint									currentSelectionIndex;
	gint									currentSelectionRow;
	gint									currentSelectionColumn;
	gint									newSelectionIndex;
	ClutterActorIter						iter;
	ClutterActor							*child;
	gchar									*valueName;

	g_return_val_if_fail(XFDASHBOARD_IS_FOCUSABLE(inFocusable), NULL);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inFocusable), NULL);
	g_return_val_if_fail(!inSelection || CLUTTER_IS_ACTOR(inSelection), NULL);
	g_return_val_if_fail(inDirection>=0 && inDirection<=XFDASHBOARD_SELECTION_TARGET_NEXT, NULL);

	self=XFDASHBOARD_WINDOWS_VIEW(inFocusable);
	priv=self->priv;
	selection=inSelection;
	newSelection=NULL;

	/* If there is nothing selected, select first actor and return */
	if(!inSelection)
	{
		newSelection=clutter_actor_get_first_child(CLUTTER_ACTOR(self));

		valueName=xfdashboard_get_enum_value_name(XFDASHBOARD_TYPE_SELECTION_TARGET, inDirection);
		XFDASHBOARD_DEBUG(self, ACTOR,
							"No selection at %s, so select first child %s for direction %s",
							G_OBJECT_TYPE_NAME(self),
							newSelection ? G_OBJECT_TYPE_NAME(newSelection) : "<nil>",
							valueName);
		g_free(valueName);

		return(newSelection);
	}

	/* Check that selection is a child of this actor otherwise return NULL */
	if(!clutter_actor_contains(CLUTTER_ACTOR(self), inSelection))
	{
		ClutterActor						*parent;

		parent=clutter_actor_get_parent(inSelection);
		g_warning("Cannot lookup selection target at %s because %s is a child of %s",
					G_OBJECT_TYPE_NAME(self),
					G_OBJECT_TYPE_NAME(inSelection),
					parent ? G_OBJECT_TYPE_NAME(parent) : "<nil>");

		return(NULL);
	}

	/* Get number of rows and columns and also get number of children
	 * of layout manager.
	 */
	numberChildren=xfdashboard_scaled_table_layout_get_number_children(XFDASHBOARD_SCALED_TABLE_LAYOUT(priv->layout));
	rows=xfdashboard_scaled_table_layout_get_rows(XFDASHBOARD_SCALED_TABLE_LAYOUT(priv->layout));
	columns=xfdashboard_scaled_table_layout_get_columns(XFDASHBOARD_SCALED_TABLE_LAYOUT(priv->layout));

	/* Get index of current selection */
	currentSelectionIndex=0;
	clutter_actor_iter_init(&iter, CLUTTER_ACTOR(self));
	while(clutter_actor_iter_next(&iter, &child) &&
			child!=inSelection)
	{
		currentSelectionIndex++;
	}

	currentSelectionRow=(currentSelectionIndex / columns);
	currentSelectionColumn=(currentSelectionIndex % columns);

	/* Find target selection */
	switch(inDirection)
	{
		case XFDASHBOARD_SELECTION_TARGET_LEFT:
			currentSelectionColumn--;
			if(currentSelectionColumn<0)
			{
				currentSelectionRow++;
				newSelectionIndex=(currentSelectionRow*columns)-1;
			}
				else newSelectionIndex=currentSelectionIndex-1;

			newSelectionIndex=MIN(newSelectionIndex, numberChildren-1);
			newSelection=clutter_actor_get_child_at_index(CLUTTER_ACTOR(self), newSelectionIndex);
			break;

		case XFDASHBOARD_SELECTION_TARGET_RIGHT:
			currentSelectionColumn++;
			if(currentSelectionColumn==columns ||
				currentSelectionIndex==numberChildren)
			{
				newSelectionIndex=(currentSelectionRow*columns);
			}
				else newSelectionIndex=currentSelectionIndex+1;

			newSelectionIndex=MIN(newSelectionIndex, numberChildren-1);
			newSelection=clutter_actor_get_child_at_index(CLUTTER_ACTOR(self), newSelectionIndex);
			break;

		case XFDASHBOARD_SELECTION_TARGET_UP:
			currentSelectionRow--;
			if(currentSelectionRow<0) currentSelectionRow=rows-1;
			newSelectionIndex=(currentSelectionRow*columns)+currentSelectionColumn;

			newSelectionIndex=MIN(newSelectionIndex, numberChildren-1);
			newSelection=clutter_actor_get_child_at_index(CLUTTER_ACTOR(self), newSelectionIndex);
			break;

		case XFDASHBOARD_SELECTION_TARGET_DOWN:
			currentSelectionRow++;
			if(currentSelectionRow>=rows) currentSelectionRow=0;
			newSelectionIndex=(currentSelectionRow*columns)+currentSelectionColumn;

			newSelectionIndex=MIN(newSelectionIndex, numberChildren-1);
			newSelection=clutter_actor_get_child_at_index(CLUTTER_ACTOR(self), newSelectionIndex);
			break;

		case XFDASHBOARD_SELECTION_TARGET_FIRST:
			newSelection=clutter_actor_get_first_child(CLUTTER_ACTOR(self));
			break;

		case XFDASHBOARD_SELECTION_TARGET_LAST:
			newSelection=clutter_actor_get_last_child(CLUTTER_ACTOR(self));
			break;

		case XFDASHBOARD_SELECTION_TARGET_NEXT:
			newSelection=clutter_actor_get_next_sibling(inSelection);
			if(!newSelection) newSelection=clutter_actor_get_previous_sibling(inSelection);
			break;

		case XFDASHBOARD_SELECTION_TARGET_PAGE_LEFT:
			newSelectionIndex=(currentSelectionRow*columns);
			newSelectionIndex=MIN(newSelectionIndex, numberChildren-1);
			newSelection=clutter_actor_get_child_at_index(CLUTTER_ACTOR(self), newSelectionIndex);
			break;

		case XFDASHBOARD_SELECTION_TARGET_PAGE_RIGHT:
			newSelectionIndex=((currentSelectionRow+1)*columns)-1;
			newSelectionIndex=MIN(newSelectionIndex, numberChildren-1);
			newSelection=clutter_actor_get_child_at_index(CLUTTER_ACTOR(self), newSelectionIndex);
			break;

		case XFDASHBOARD_SELECTION_TARGET_PAGE_UP:
			newSelectionIndex=currentSelectionColumn;
			newSelectionIndex=MIN(newSelectionIndex, numberChildren-1);
			newSelection=clutter_actor_get_child_at_index(CLUTTER_ACTOR(self), newSelectionIndex);
			break;

		case XFDASHBOARD_SELECTION_TARGET_PAGE_DOWN:
			newSelectionIndex=((rows-1)*columns)+currentSelectionColumn;
			newSelectionIndex=MIN(newSelectionIndex, numberChildren-1);
			newSelection=clutter_actor_get_child_at_index(CLUTTER_ACTOR(self), newSelectionIndex);
			break;

		default:
			{
				valueName=xfdashboard_get_enum_value_name(XFDASHBOARD_TYPE_SELECTION_TARGET, inDirection);
				g_critical("Focusable object %s does not handle selection direction of type %s.",
							G_OBJECT_TYPE_NAME(self),
							valueName);
				g_free(valueName);
			}
			break;
	}

	/* If new selection could be found override current selection with it */
	if(newSelection) selection=newSelection;

	/* Return new selection found */
	XFDASHBOARD_DEBUG(self, ACTOR,
						"Selecting %s at %s for current selection %s in direction %u",
						selection ? G_OBJECT_TYPE_NAME(selection) : "<nil>",
						G_OBJECT_TYPE_NAME(self),
						inSelection ? G_OBJECT_TYPE_NAME(inSelection) : "<nil>",
						inDirection);

	return(selection);
}

/* Activate selection */
static gboolean _xfdashboard_windows_view_focusable_activate_selection(XfdashboardFocusable *inFocusable,
																		ClutterActor *inSelection)
{
	XfdashboardWindowsView					*self;

	g_return_val_if_fail(XFDASHBOARD_IS_FOCUSABLE(inFocusable), FALSE);
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inFocusable), FALSE);
	g_return_val_if_fail(CLUTTER_IS_ACTOR(inSelection), FALSE);

	self=XFDASHBOARD_WINDOWS_VIEW(inFocusable);

	/* Check that selection is a child of this actor */
	if(!clutter_actor_contains(CLUTTER_ACTOR(self), inSelection))
	{
		ClutterActor						*parent;

		parent=clutter_actor_get_parent(inSelection);
		g_warning("%s is a child of %s and cannot be activated at %s",
					G_OBJECT_TYPE_NAME(inSelection),
					parent ? G_OBJECT_TYPE_NAME(parent) : "<nil>",
					G_OBJECT_TYPE_NAME(self));

		return(FALSE);
	}

	/* Check that child is a live window */
	if(!XFDASHBOARD_IS_LIVE_WINDOW(inSelection))
	{
		g_warning("Cannot activate selection of type %s at %s because expecting type %s",
					G_OBJECT_TYPE_NAME(inSelection),
					G_OBJECT_TYPE_NAME(self),
					g_type_name(XFDASHBOARD_TYPE_LIVE_WINDOW));

		return(FALSE);
	}

	/* Activate selection means clicking on window */
	_xfdashboard_windows_view_on_window_clicked(self, XFDASHBOARD_LIVE_WINDOW(inSelection));

	return(TRUE);
}

/* Interface initialization
 * Set up default functions
 */
void _xfdashboard_windows_view_focusable_iface_init(XfdashboardFocusableInterface *iface)
{
	iface->can_focus=_xfdashboard_windows_view_focusable_can_focus;
	iface->unset_focus=_xfdashboard_windows_view_focusable_unset_focus;

	iface->supports_selection=_xfdashboard_windows_view_focusable_supports_selection;
	iface->get_selection=_xfdashboard_windows_view_focusable_get_selection;
	iface->set_selection=_xfdashboard_windows_view_focusable_set_selection;
	iface->find_selection=_xfdashboard_windows_view_focusable_find_selection;
	iface->activate_selection=_xfdashboard_windows_view_focusable_activate_selection;
}

/* IMPLEMENTATION: ClutterActor */

/* Actor will be mapped */
static void _xfdashboard_windows_view_map(ClutterActor *inActor)
{
	XfdashboardWindowsView			*self;
	XfdashboardWindowsViewPrivate	*priv;
	ClutterActorClass				*clutterActorClass;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inActor));

	self=XFDASHBOARD_WINDOWS_VIEW(inActor);
	priv=self->priv;

	/* Call parent's virtual function */
	clutterActorClass=CLUTTER_ACTOR_CLASS(xfdashboard_windows_view_parent_class);
	if(clutterActorClass->map) clutterActorClass->map(inActor);

	/* Disconnect signal handler if available */
	if(priv->scrollEventChangingWorkspaceStage)
	{
		if(priv->scrollEventChangingWorkspaceStageSignalID)
		{
			g_signal_handler_disconnect(priv->scrollEventChangingWorkspaceStage, priv->scrollEventChangingWorkspaceStageSignalID);
			priv->scrollEventChangingWorkspaceStageSignalID=0;
		}

		priv->scrollEventChangingWorkspaceStage=NULL;
	}

	/* Get stage interface where this actor belongs to and connect
	 * signal handler if found.
	 */
	priv->scrollEventChangingWorkspaceStage=xfdashboard_get_stage_of_actor(CLUTTER_ACTOR(self));
	if(priv->scrollEventChangingWorkspaceStage)
	{
		priv->scrollEventChangingWorkspaceStageSignalID=g_signal_connect_swapped(priv->scrollEventChangingWorkspaceStage,
																					"scroll-event",
																					G_CALLBACK(_xfdashboard_windows_view_on_scroll_event),
																					self);
	}
}

/* Actor will be unmapped */
static void _xfdashboard_windows_view_unmap(ClutterActor *inActor)
{
	XfdashboardWindowsView			*self;
	XfdashboardWindowsViewPrivate	*priv;
	ClutterActorClass				*clutterActorClass;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(inActor));

	self=XFDASHBOARD_WINDOWS_VIEW(inActor);
	priv=self->priv;

	/* Remove hover preview at once */
	_xfdashboard_windows_view_hover_preview_reset(self);

	/* Call parent's virtual function */
	clutterActorClass=CLUTTER_ACTOR_CLASS(xfdashboard_windows_view_parent_class);
	if(clutterActorClass->unmap) clutterActorClass->unmap(inActor);

	/* Disconnect signal handler if available */
	if(priv->scrollEventChangingWorkspaceStage)
	{
		if(priv->scrollEventChangingWorkspaceStageSignalID)
		{
			g_signal_handler_disconnect(priv->scrollEventChangingWorkspaceStage, priv->scrollEventChangingWorkspaceStageSignalID);
			priv->scrollEventChangingWorkspaceStageSignalID=0;
		}

		priv->scrollEventChangingWorkspaceStage=NULL;
	}
}

/* IMPLEMENTATION: GObject */

/* Dispose this object */
static void _xfdashboard_windows_view_dispose(GObject *inObject)
{
	XfdashboardWindowsView			*self=XFDASHBOARD_WINDOWS_VIEW(inObject);
	XfdashboardWindowsViewPrivate	*priv=XFDASHBOARD_WINDOWS_VIEW(self)->priv;

	/* Release allocated resources */
	_xfdashboard_windows_view_hover_preview_reset(self);

	if(priv->closeAllWindows)
	{
		g_list_free_full(priv->closeAllWindows, g_object_unref);
		priv->closeAllWindows=NULL;
	}

	if(priv->selectedItem)
	{
		g_object_remove_weak_pointer(G_OBJECT(priv->selectedItem), &priv->selectedItem);
		priv->selectedItem=NULL;
	}

	if(priv->scrollEventChangingWorkspaceStage)
	{
		if(priv->scrollEventChangingWorkspaceStageSignalID)
		{
			g_signal_handler_disconnect(priv->scrollEventChangingWorkspaceStage, priv->scrollEventChangingWorkspaceStageSignalID);
			priv->scrollEventChangingWorkspaceStageSignalID=0;
		}

		priv->scrollEventChangingWorkspaceStage=NULL;
	}


	if(priv->settingsScrollEventChangingWorkspaceBinding)
	{
		g_object_unref(priv->settingsScrollEventChangingWorkspaceBinding);
		priv->settingsScrollEventChangingWorkspaceBinding=NULL;
	}

	if(priv->workspace)
	{
		_xfdashboard_windows_view_set_active_workspace(self, NULL);
	}

	if(priv->layout)
	{
		priv->layout=NULL;
	}

	if(priv->currentMonitor)
	{
		priv->currentMonitor=NULL;
	}

	if(priv->currentStage)
	{
		if(priv->currentStageMonitorBindingID)
		{
			g_signal_handler_disconnect(priv->currentStage, priv->currentStageMonitorBindingID);
			priv->currentStageMonitorBindingID=0;
		}

		priv->currentStage=NULL;
	}

	if(priv->windowTracker)
	{
		g_signal_handlers_disconnect_by_data(priv->windowTracker, self);
		g_object_unref(priv->windowTracker);
		priv->windowTracker=NULL;
	}

	/* Call parent's class dispose method */
	G_OBJECT_CLASS(xfdashboard_windows_view_parent_class)->dispose(inObject);
}

/* Set/get properties */
static void _xfdashboard_windows_view_set_property(GObject *inObject,
													guint inPropID,
													const GValue *inValue,
													GParamSpec *inSpec)
{
	XfdashboardWindowsView		*self=XFDASHBOARD_WINDOWS_VIEW(inObject);
	
	switch(inPropID)
	{
		case PROP_WORKSPACE:
			_xfdashboard_windows_view_set_active_workspace(self, g_value_get_object(inValue));
			break;

		case PROP_SPACING:
			xfdashboard_windows_view_set_spacing(self, g_value_get_float(inValue));
			break;

		case PROP_PREVENT_UPSCALING:
			xfdashboard_windows_view_set_prevent_upscaling(self, g_value_get_boolean(inValue));
			break;

		case PROP_CENTER_WINDOWS:
			xfdashboard_windows_view_set_center_windows(self, g_value_get_boolean(inValue));
			break;

		case PROP_HOVER_PREVIEW_DELAY:
			xfdashboard_windows_view_set_hover_preview_delay(self, g_value_get_uint(inValue));
			break;

		case PROP_HOVER_PREVIEW_SIZE:
			xfdashboard_windows_view_set_hover_preview_size(self, g_value_get_float(inValue));
			break;

		case PROP_HOVER_PREVIEW_BLUR:
			xfdashboard_windows_view_set_hover_preview_blur(self, g_value_get_float(inValue));
			break;

		case PROP_SCROLL_EVENT_CHANGES_WORKSPACE:
			_xfdashboard_windows_view_set_scroll_event_changes_workspace(self, g_value_get_boolean(inValue));
			break;

		case PROP_FILTER_MONITOR_WINDOWS:
			_xfdashboard_windows_view_set_filter_monitor_windows(self, g_value_get_boolean(inValue));
			break;

		case PROP_FILTER_WORKSPACE_WINDOWS:
			_xfdashboard_windows_view_set_filter_workspace_windows(self, g_value_get_boolean(inValue));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID(inObject, inPropID, inSpec);
			break;
	}
}

static void _xfdashboard_windows_view_get_property(GObject *inObject,
													guint inPropID,
													GValue *outValue,
													GParamSpec *inSpec)
{
	XfdashboardWindowsView			*self=XFDASHBOARD_WINDOWS_VIEW(inObject);
	XfdashboardWindowsViewPrivate	*priv=self->priv;

	switch(inPropID)
	{
		case PROP_WORKSPACE:
			g_value_set_object(outValue, priv->workspace);
			break;

		case PROP_SPACING:
			g_value_set_float(outValue, priv->spacing);
			break;

		case PROP_PREVENT_UPSCALING:
			g_value_set_boolean(outValue, self->priv->preventUpscaling);
			break;

		case PROP_CENTER_WINDOWS:
			g_value_set_boolean(outValue, self->priv->centerWindows);
			break;

		case PROP_HOVER_PREVIEW_DELAY:
			g_value_set_uint(outValue, self->priv->hoverPreviewDelay);
			break;

		case PROP_HOVER_PREVIEW_SIZE:
			g_value_set_float(outValue, self->priv->hoverPreviewSize);
			break;

		case PROP_HOVER_PREVIEW_BLUR:
			g_value_set_float(outValue, self->priv->hoverPreviewBlur);
			break;

		case PROP_SCROLL_EVENT_CHANGES_WORKSPACE:
			g_value_set_boolean(outValue, self->priv->isScrollEventChangingWorkspace);
			break;

		case PROP_FILTER_MONITOR_WINDOWS:
			g_value_set_boolean(outValue, self->priv->filterMonitorWindows);
			break;

		case PROP_FILTER_WORKSPACE_WINDOWS:
			g_value_set_boolean(outValue, self->priv->filterWorkspaceWindows);
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID(inObject, inPropID, inSpec);
			break;
	}
}

/* Class initialization
 * Override functions in parent classes and define properties
 * and signals
 */
static void xfdashboard_windows_view_class_init(XfdashboardWindowsViewClass *klass)
{
	XfdashboardActorClass	*actorClass=XFDASHBOARD_ACTOR_CLASS(klass);
	ClutterActorClass		*clutterActorClass=CLUTTER_ACTOR_CLASS(klass);
	GObjectClass			*gobjectClass=G_OBJECT_CLASS(klass);

	/* Override functions */
	gobjectClass->dispose=_xfdashboard_windows_view_dispose;
	gobjectClass->set_property=_xfdashboard_windows_view_set_property;
	gobjectClass->get_property=_xfdashboard_windows_view_get_property;

	clutterActorClass->map=_xfdashboard_windows_view_map;
	clutterActorClass->unmap=_xfdashboard_windows_view_unmap;

	klass->window_close=_xfdashboard_windows_view_window_close;
	klass->windows_show_numbers=_xfdashboard_windows_view_windows_show_numbers;
	klass->windows_hide_numbers=_xfdashboard_windows_view_windows_hide_numbers;
	klass->windows_activate_window_one=_xfdashboard_windows_view_windows_activate_window_one;
	klass->windows_activate_window_two=_xfdashboard_windows_view_windows_activate_window_two;
	klass->windows_activate_window_three=_xfdashboard_windows_view_windows_activate_window_three;
	klass->windows_activate_window_four=_xfdashboard_windows_view_windows_activate_window_four;
	klass->windows_activate_window_five=_xfdashboard_windows_view_windows_activate_window_five;
	klass->windows_activate_window_six=_xfdashboard_windows_view_windows_activate_window_six;
	klass->windows_activate_window_seven=_xfdashboard_windows_view_windows_activate_window_seven;
	klass->windows_activate_window_eight=_xfdashboard_windows_view_windows_activate_window_eight;
	klass->windows_activate_window_nine=_xfdashboard_windows_view_windows_activate_window_nine;
	klass->windows_activate_window_ten=_xfdashboard_windows_view_windows_activate_window_ten;
	klass->window_move_to_previous_workspace=_xfdashboard_windows_view_window_move_to_previous_workspace;
	klass->window_move_to_next_workspace=_xfdashboard_windows_view_window_move_to_next_workspace;
	klass->window_toggle_minimize=_xfdashboard_windows_view_window_toggle_minimize;
	klass->windows_close_all=_xfdashboard_windows_view_windows_close_all;
	klass->windows_tile_next=_xfdashboard_windows_view_windows_tile_next;
	klass->windows_tile_restore=_xfdashboard_windows_view_windows_tile_restore;

	/* Define properties */
	XfdashboardWindowsViewProperties[PROP_WORKSPACE]=
		g_param_spec_object("workspace",
							"Current workspace",
							"The current workspace whose windows are shown",
							XFDASHBOARD_TYPE_WINDOW_TRACKER_WORKSPACE,
							G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_SPACING]=
		g_param_spec_float("spacing",
							"Spacing",
							"Spacing between each element in view",
							0.0f, G_MAXFLOAT,
							0.0f,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_CENTER_WINDOWS]=
		g_param_spec_boolean("center-windows",
								"Center windows",
								"Whether windows should be packed around the center and be as large as possible",
								FALSE,
								G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_DELAY]=
		g_param_spec_uint("hover-preview-delay",
							"Hover preview delay",
							"Time in milliseconds the pointer must rest on a window before it is shown large in the center. 0 turns this off.",
							0, 10000,
							0,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_SIZE]=
		g_param_spec_float("hover-preview-size",
							"Hover preview size",
							"Largest size of hover preview, as a fraction of the size of this view",
							0.1f, 1.0f,
							0.8f,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_BLUR]=
		g_param_spec_float("hover-preview-blur",
							"Hover preview blur",
							"Radius in pixels of the blur behind the hover preview",
							0.0f, 64.0f,
							14.0f,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_PREVENT_UPSCALING]=
		g_param_spec_boolean("prevent-upscaling",
								"Prevent upscaling",
								"Whether this view should prevent upsclaing any window beyond its real size",
								FALSE,
								G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_SCROLL_EVENT_CHANGES_WORKSPACE]=
		g_param_spec_boolean("scroll-event-changes-workspace",
								"Scroll event changes workspace",
								"Whether this view should change active workspace on scroll events",
								FALSE,
								G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_FILTER_MONITOR_WINDOWS]=
		g_param_spec_boolean("filter-monitor-windows",
								"Filter monitor windows",
								"Whether this view should only show windows of monitor where it placed at",
								FALSE,
								G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardWindowsViewProperties[PROP_FILTER_WORKSPACE_WINDOWS]=
		g_param_spec_boolean("filter-workspace-windows",
								"Filter workspace windows",
								"Whether this view should only show windows of active workspace",
								TRUE,
								G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties(gobjectClass, PROP_LAST, XfdashboardWindowsViewProperties);

	/* Define stylable properties */
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardWindowsViewProperties[PROP_SPACING]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardWindowsViewProperties[PROP_PREVENT_UPSCALING]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardWindowsViewProperties[PROP_CENTER_WINDOWS]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_DELAY]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_SIZE]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_BLUR]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardWindowsViewProperties[PROP_FILTER_MONITOR_WINDOWS]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardWindowsViewProperties[PROP_FILTER_WORKSPACE_WINDOWS]);

	/* Define actions */
	XfdashboardWindowsViewSignals[ACTION_WINDOW_CLOSE]=
		g_signal_new("window-close",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, window_close),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_SHOW_NUMBERS]=
		g_signal_new("windows-show-numbers",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_show_numbers),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_HIDE_NUMBERS]=
		g_signal_new("windows-hide-numbers",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_hide_numbers),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_ONE]=
		g_signal_new("windows-activate-window-one",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_one),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_TWO]=
		g_signal_new("windows-activate-window-two",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_two),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_THREE]=
		g_signal_new("windows-activate-window-three",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_three),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_FOUR]=
		g_signal_new("windows-activate-window-four",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_four),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_FIVE]=
		g_signal_new("windows-activate-window-five",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_five),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_SIX]=
		g_signal_new("windows-activate-window-six",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_six),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_SEVEN]=
		g_signal_new("windows-activate-window-seven",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_seven),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_EIGHT]=
		g_signal_new("windows-activate-window-eight",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_eight),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_NINE]=
		g_signal_new("windows-activate-window-nine",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_nine),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_ACTIVATE_WINDOW_TEN]=
		g_signal_new("windows-activate-window-ten",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_activate_window_ten),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOW_MOVE_TO_PREVIOUS_WORKSPACE]=
		g_signal_new("window-move-to-previous-workspace",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, window_move_to_previous_workspace),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOW_MOVE_TO_NEXT_WORKSPACE]=
		g_signal_new("window-move-to-next-workspace",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, window_move_to_next_workspace),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOW_TOGGLE_MINIMIZE]=
		g_signal_new("window-toggle-minimize",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, window_toggle_minimize),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_CLOSE_ALL]=
		g_signal_new("windows-close-all",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_close_all),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_TILE_NEXT]=
		g_signal_new("windows-tile-next",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_tile_next),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);

	XfdashboardWindowsViewSignals[ACTION_WINDOWS_TILE_RESTORE]=
		g_signal_new("windows-tile-restore",
						G_TYPE_FROM_CLASS(klass),
						G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
						G_STRUCT_OFFSET(XfdashboardWindowsViewClass, windows_tile_restore),
						g_signal_accumulator_true_handled,
						NULL,
						_xfdashboard_marshal_BOOLEAN__OBJECT_STRING_BOXED,
						G_TYPE_BOOLEAN,
						3,
						XFDASHBOARD_TYPE_FOCUSABLE,
						G_TYPE_STRING,
						CLUTTER_TYPE_EVENT);
}

/* Object initialization
 * Create private structure and set up default values
 */
static void xfdashboard_windows_view_init(XfdashboardWindowsView *self)
{
	XfdashboardWindowsViewPrivate		*priv;
	ClutterAction						*action;
	XfdashboardWindowTrackerWorkspace	*activeWorkspace;
	XfdashboardSettings					*settings;

	self->priv=priv=xfdashboard_windows_view_get_instance_private(self);

	/* Set up default values */
	priv->windowTracker=xfdashboard_core_get_window_tracker(NULL);
	priv->workspace=NULL;
	priv->spacing=0.0f;
	priv->preventUpscaling=FALSE;
	priv->centerWindows=FALSE;
	priv->hoverPreviewDelay=0;
	priv->hoverPreviewSize=0.8f;
	priv->hoverPreviewBlur=14.0f;
	priv->hoverPreviewCandidate=NULL;
	priv->hoverPreviewDelayID=0;
	priv->hoverPreviewEndID=0;
	priv->hoverPreviewSource=NULL;
	priv->hoverPreviewActor=NULL;
	priv->hoverPreviewCycled=FALSE;
	priv->hoverPreviewSwipeDelta=0.0;
	priv->hoverPreviewSwipeLastEvent=0;
	priv->hoverPreviewSwipeLastMove=0;
	priv->hoverPreviewBlurActor=NULL;
	priv->hoverPreviewBlurBackground=NULL;
	priv->selectedItem=NULL;
	priv->isWindowsNumberShown=FALSE;
	priv->isScrollEventChangingWorkspace=FALSE;
	priv->scrollEventChangingWorkspaceStage=NULL;
	priv->scrollEventChangingWorkspaceStageSignalID=0;
	priv->filterMonitorWindows=FALSE;
	priv->filterWorkspaceWindows=TRUE;
	priv->currentStage=NULL;
	priv->currentMonitor=NULL;
	priv->currentStageMonitorBindingID=0;
	priv->closeAllWindows=NULL;
	priv->closeAllTime=0;

	/* Set up view */
	xfdashboard_view_set_name(XFDASHBOARD_VIEW(self), _("Windows"));
	xfdashboard_view_set_icon(XFDASHBOARD_VIEW(self), DEFAULT_VIEW_ICON);
	xfdashboard_view_set_view_fit_mode(XFDASHBOARD_VIEW(self), XFDASHBOARD_VIEW_FIT_MODE_BOTH);

	/* Setup actor */
	xfdashboard_actor_set_can_focus(XFDASHBOARD_ACTOR(self), TRUE);

	priv->layout=xfdashboard_scaled_table_layout_new();
	xfdashboard_scaled_table_layout_set_relative_scale(XFDASHBOARD_SCALED_TABLE_LAYOUT(priv->layout), TRUE);
	xfdashboard_scaled_table_layout_set_prevent_upscaling(XFDASHBOARD_SCALED_TABLE_LAYOUT(priv->layout), priv->preventUpscaling);
	clutter_actor_set_layout_manager(CLUTTER_ACTOR(self), priv->layout);

	action=xfdashboard_drop_action_new();
	clutter_actor_add_action(CLUTTER_ACTOR(self), action);
	g_signal_connect_swapped(action, "begin", G_CALLBACK(_xfdashboard_windows_view_on_drop_begin), self);
	g_signal_connect_swapped(action, "drop", G_CALLBACK(_xfdashboard_windows_view_on_drop_drop), self);

	/* Bind to settings to react on changes */
	settings=xfdashboard_core_get_settings(NULL);
	priv->settingsScrollEventChangingWorkspaceBinding=
		g_object_bind_property(settings,
								"scroll-event-changes-workspace",
								self,
								"scroll-event-changes-workspace",
								G_BINDING_SYNC_CREATE);

	/* Connect signals */
	g_signal_connect(self,
						"actor-added",
						G_CALLBACK(_xfdashboard_windows_view_on_child_added),
						NULL);

	g_signal_connect(self,
						"actor-removed",
						G_CALLBACK(_xfdashboard_windows_view_on_child_removed),
						NULL);

	g_signal_connect_swapped(priv->windowTracker,
								"active-workspace-changed",
								G_CALLBACK(_xfdashboard_windows_view_on_active_workspace_changed),
								self);

	g_signal_connect_swapped(priv->windowTracker,
								"window-workspace-changed",
								G_CALLBACK(_xfdashboard_windows_view_on_window_workspace_changed),
								self);

	g_signal_connect_swapped(priv->windowTracker,
								"window-opened",
								G_CALLBACK(_xfdashboard_windows_view_on_window_opened),
								self);

	g_signal_connect_swapped(priv->windowTracker,
								"window-monitor-changed",
								G_CALLBACK(_xfdashboard_windows_view_on_window_monitor_changed),
								self);

	g_signal_connect_swapped(priv->windowTracker,
								"window-closed",
								G_CALLBACK(_xfdashboard_windows_view_on_window_closed),
								self);

	/* If active workspace is already available then set up this view */
	activeWorkspace=xfdashboard_window_tracker_get_active_workspace(priv->windowTracker);
	if(activeWorkspace)
	{
		_xfdashboard_windows_view_set_active_workspace(self, activeWorkspace);
	}
}

/* IMPLEMENTATION: Public API */

/* Get/set spacing between elements */
gfloat xfdashboard_windows_view_get_spacing(XfdashboardWindowsView *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), 0.0f);

	return(self->priv->spacing);
}

void xfdashboard_windows_view_set_spacing(XfdashboardWindowsView *self, const gfloat inSpacing)
{
	XfdashboardWindowsViewPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(inSpacing>=0.0f);

	priv=self->priv;

	/* Set value if changed */
	if(priv->spacing!=inSpacing)
	{
		/* Set value */
		priv->spacing=inSpacing;

		/* Update layout manager */
		if(priv->layout)
		{
			xfdashboard_scaled_table_layout_set_spacing(XFDASHBOARD_SCALED_TABLE_LAYOUT(priv->layout), priv->spacing);
		}

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_SPACING]);
	}
}

/* Get/set if windows should be centered */
gboolean xfdashboard_windows_view_get_center_windows(XfdashboardWindowsView *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), FALSE);

	return(self->priv->centerWindows);
}

void xfdashboard_windows_view_set_center_windows(XfdashboardWindowsView *self, gboolean inCenterWindows)
{
	XfdashboardWindowsViewPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Set value if changed */
	if(priv->centerWindows!=inCenterWindows)
	{
		/* Set value */
		priv->centerWindows=inCenterWindows;

		/* Update layout manager */
		if(priv->layout)
		{
			xfdashboard_scaled_table_layout_set_center_children(XFDASHBOARD_SCALED_TABLE_LAYOUT(priv->layout), priv->centerWindows);
		}

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_CENTER_WINDOWS]);
	}
}

/* Get/set if layout manager should prevent to size any child larger than its real size */
gboolean xfdashboard_windows_view_get_prevent_upscaling(XfdashboardWindowsView *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), FALSE);

	return(self->priv->preventUpscaling);
}

void xfdashboard_windows_view_set_prevent_upscaling(XfdashboardWindowsView *self, gboolean inPreventUpscaling)
{
	XfdashboardWindowsViewPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Set value if changed */
	if(priv->preventUpscaling!=inPreventUpscaling)
	{
		/* Set value */
		priv->preventUpscaling=inPreventUpscaling;

		/* Update layout manager */
		if(priv->layout)
		{
			xfdashboard_scaled_table_layout_set_prevent_upscaling(XFDASHBOARD_SCALED_TABLE_LAYOUT(priv->layout), priv->preventUpscaling);
		}

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_PREVENT_UPSCALING]);
	}
}

/* Get/set delay before a hovered window is previewed */
guint xfdashboard_windows_view_get_hover_preview_delay(XfdashboardWindowsView *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), 0);

	return(self->priv->hoverPreviewDelay);
}

void xfdashboard_windows_view_set_hover_preview_delay(XfdashboardWindowsView *self, guint inDelay)
{
	XfdashboardWindowsViewPrivate	*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));

	priv=self->priv;

	/* Set value if changed */
	if(priv->hoverPreviewDelay!=inDelay)
	{
		/* Set value */
		priv->hoverPreviewDelay=inDelay;
		if(priv->hoverPreviewDelay==0) _xfdashboard_windows_view_hover_preview_reset(self);

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_DELAY]);
	}
}

/* Get/set largest size of hover preview */
gfloat xfdashboard_windows_view_get_hover_preview_size(XfdashboardWindowsView *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), 0.0f);

	return(self->priv->hoverPreviewSize);
}

void xfdashboard_windows_view_set_hover_preview_size(XfdashboardWindowsView *self, const gfloat inSize)
{
	XfdashboardWindowsViewPrivate	*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(inSize>=0.1f && inSize<=1.0f);

	priv=self->priv;

	/* Set value if changed */
	if(priv->hoverPreviewSize!=inSize)
	{
		/* Set value */
		priv->hoverPreviewSize=inSize;

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_SIZE]);
	}
}

/* Get/set blur radius behind hover preview */
gfloat xfdashboard_windows_view_get_hover_preview_blur(XfdashboardWindowsView *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self), 0.0f);

	return(self->priv->hoverPreviewBlur);
}

void xfdashboard_windows_view_set_hover_preview_blur(XfdashboardWindowsView *self, const gfloat inRadius)
{
	XfdashboardWindowsViewPrivate	*priv;

	g_return_if_fail(XFDASHBOARD_IS_WINDOWS_VIEW(self));
	g_return_if_fail(inRadius>=0.0f && inRadius<=64.0f);

	priv=self->priv;

	/* Set value if changed */
	if(priv->hoverPreviewBlur!=inRadius)
	{
		/* Set value */
		priv->hoverPreviewBlur=inRadius;

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardWindowsViewProperties[PROP_HOVER_PREVIEW_BLUR]);
	}
}
