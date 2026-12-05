/*
 * edge-panel: A container that slides out of view and is revealed when
 *             the pointer touches its edge of the monitor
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

#include <libxfdashboard/edge-panel.h>

#include <glib/gi18n-lib.h>
#include <math.h>

#include <libxfdashboard/core.h>
#include <libxfdashboard/enums.h>
#include <libxfdashboard/focus-manager.h>
#include <libxfdashboard/settings.h>
#include <libxfdashboard/utils.h>


/* Define this class in GObject system */
struct _XfdashboardEdgePanelPrivate
{
	/* Properties related */
	XfdashboardOrientation		edge;
	gboolean					autoHide;
	gfloat						triggerSize;
	guint						hideDelay;
	gboolean					isRevealed;
	ClutterActor				*pushActor;
	gfloat						pushGap;

	/* Instance related */
	gfloat						pushOriginalMargin;
	ClutterActor				*stage;
	guint						stageEventSignalID;
	XfdashboardFocusManager		*focusManager;
	guint						focusChangedSignalID;
	guint						hideTimeoutID;
};

G_DEFINE_TYPE_WITH_PRIVATE(XfdashboardEdgePanel,
							xfdashboard_edge_panel,
							XFDASHBOARD_TYPE_BACKGROUND)

/* Properties */
enum
{
	PROP_0,

	PROP_EDGE,
	PROP_AUTO_HIDE,
	PROP_TRIGGER_SIZE,
	PROP_HIDE_DELAY,
	PROP_REVEALED,
	PROP_PUSH_ACTOR,
	PROP_PUSH_GAP,

	PROP_LAST
};

static GParamSpec* XfdashboardEdgePanelProperties[PROP_LAST]={ 0, };


/* IMPLEMENTATION: Private variables and methods */
#define DEFAULT_TRIGGER_SIZE	2.0f
#define DEFAULT_HIDE_DELAY		400		/* Time in milliseconds */
#define REVEAL_DURATION			220		/* Time in milliseconds */
#define HIDE_DURATION			180		/* Time in milliseconds */
#define INSIDE_MARGIN			8.0f	/* Pointer this close to panel keeps it revealed */
#define DEFAULT_PUSH_GAP		8.0f

/* Get/set margin of push actor at the side of the panel's edge */
static gfloat _xfdashboard_edge_panel_get_push_margin(XfdashboardEdgePanel *self)
{
	XfdashboardEdgePanelPrivate		*priv;

	priv=self->priv;

	switch(priv->edge)
	{
		case XFDASHBOARD_ORIENTATION_TOP:
			return(clutter_actor_get_margin_top(priv->pushActor));

		case XFDASHBOARD_ORIENTATION_BOTTOM:
			return(clutter_actor_get_margin_bottom(priv->pushActor));

		case XFDASHBOARD_ORIENTATION_LEFT:
			return(clutter_actor_get_margin_left(priv->pushActor));

		case XFDASHBOARD_ORIENTATION_RIGHT:
			return(clutter_actor_get_margin_right(priv->pushActor));
	}

	return(0.0f);
}

static void _xfdashboard_edge_panel_set_push_margin(XfdashboardEdgePanel *self, gfloat inMargin)
{
	XfdashboardEdgePanelPrivate		*priv;

	priv=self->priv;

	switch(priv->edge)
	{
		case XFDASHBOARD_ORIENTATION_TOP:
			clutter_actor_set_margin_top(priv->pushActor, inMargin);
			break;

		case XFDASHBOARD_ORIENTATION_BOTTOM:
			clutter_actor_set_margin_bottom(priv->pushActor, inMargin);
			break;

		case XFDASHBOARD_ORIENTATION_LEFT:
			clutter_actor_set_margin_left(priv->pushActor, inMargin);
			break;

		case XFDASHBOARD_ORIENTATION_RIGHT:
			clutter_actor_set_margin_right(priv->pushActor, inMargin);
			break;
	}
}

/* Get margin the push actor needs so that the shown panel does not cover it */
static gfloat _xfdashboard_edge_panel_get_needed_push_margin(XfdashboardEdgePanel *self)
{
	XfdashboardEdgePanelPrivate		*priv;
	ClutterActor					*parent;
	ClutterActorBox					box;
	gfloat							parentX, parentY;
	gfloat							pushX, pushY, pushWidth, pushHeight;
	gfloat							margin, needed;

	priv=self->priv;

	parent=clutter_actor_get_parent(CLUTTER_ACTOR(self));
	if(!parent || !priv->pushActor) return(priv->pushOriginalMargin);

	/* Place of panel when shown and of push actor without its margin */
	clutter_actor_get_transformed_position(parent, &parentX, &parentY);
	clutter_actor_get_allocation_box(CLUTTER_ACTOR(self), &box);
	clutter_actor_get_transformed_position(priv->pushActor, &pushX, &pushY);
	clutter_actor_get_transformed_size(priv->pushActor, &pushWidth, &pushHeight);
	margin=_xfdashboard_edge_panel_get_push_margin(self);

	needed=0.0f;
	switch(priv->edge)
	{
		case XFDASHBOARD_ORIENTATION_TOP:
			needed=(parentY+box.y2+priv->pushGap)-(pushY-margin);
			break;

		case XFDASHBOARD_ORIENTATION_BOTTOM:
			needed=(pushY+pushHeight+margin)-(parentY+box.y1-priv->pushGap);
			break;

		case XFDASHBOARD_ORIENTATION_LEFT:
			needed=(parentX+box.x2+priv->pushGap)-(pushX-margin);
			break;

		case XFDASHBOARD_ORIENTATION_RIGHT:
			needed=(pushX+pushWidth+margin)-(parentX+box.x1-priv->pushGap);
			break;
	}

	return(MAX(priv->pushOriginalMargin, ceilf(needed)));
}

/* Get translation which moves panel just out of view */
static void _xfdashboard_edge_panel_get_hidden_translation(XfdashboardEdgePanel *self,
															gfloat *outX,
															gfloat *outY)
{
	XfdashboardEdgePanelPrivate		*priv;
	ClutterActorBox					box;
	ClutterActor					*parent;
	gfloat							parentWidth, parentHeight;

	priv=self->priv;

	*outX=0.0f;
	*outY=0.0f;

	parent=clutter_actor_get_parent(CLUTTER_ACTOR(self));
	if(!parent) return;

	clutter_actor_get_allocation_box(CLUTTER_ACTOR(self), &box);
	clutter_actor_get_size(parent, &parentWidth, &parentHeight);

	switch(priv->edge)
	{
		case XFDASHBOARD_ORIENTATION_TOP:
			*outY=-box.y2-1.0f;
			break;

		case XFDASHBOARD_ORIENTATION_BOTTOM:
			*outY=parentHeight-box.y1+1.0f;
			break;

		case XFDASHBOARD_ORIENTATION_LEFT:
			*outX=-box.x2-1.0f;
			break;

		case XFDASHBOARD_ORIENTATION_RIGHT:
			*outX=parentWidth-box.x1+1.0f;
			break;
	}
}

/* Move panel in or out of view */
static void _xfdashboard_edge_panel_update(XfdashboardEdgePanel *self, gboolean inAnimate)
{
	XfdashboardEdgePanelPrivate		*priv;
	gboolean						isShown;
	gfloat							x, y;
	guint							duration;

	priv=self->priv;

	/* Positions are only known when shown. Mapping updates the panel. */
	if(!clutter_actor_is_mapped(CLUTTER_ACTOR(self))) return;

	isShown=(priv->isRevealed || !priv->autoHide);
	if(isShown) x=y=0.0f;
		else _xfdashboard_edge_panel_get_hidden_translation(self, &x, &y);

	duration=0;
	if(inAnimate &&
		clutter_actor_is_mapped(CLUTTER_ACTOR(self)) &&
		xfdashboard_settings_get_enable_animations(xfdashboard_core_get_settings(NULL)))
	{
		duration=(isShown ? REVEAL_DURATION : HIDE_DURATION);
	}

	clutter_actor_save_easing_state(CLUTTER_ACTOR(self));
	clutter_actor_set_easing_duration(CLUTTER_ACTOR(self), duration);
	clutter_actor_set_easing_mode(CLUTTER_ACTOR(self), isShown ? CLUTTER_EASE_OUT_CUBIC : CLUTTER_EASE_IN_CUBIC);
	clutter_actor_set_translation(CLUTTER_ACTOR(self), x, y, 0.0f);
	clutter_actor_set_opacity(CLUTTER_ACTOR(self), isShown ? 255 : 0);
	clutter_actor_restore_easing_state(CLUTTER_ACTOR(self));

	/* Make room at push actor while shown, so the panel never covers it */
	if(priv->pushActor)
	{
		gfloat						margin;

		margin=(isShown ? _xfdashboard_edge_panel_get_needed_push_margin(self) : priv->pushOriginalMargin);
		if(margin!=_xfdashboard_edge_panel_get_push_margin(self) ||
			clutter_actor_get_transition(priv->pushActor, "margin-top") ||
			clutter_actor_get_transition(priv->pushActor, "margin-bottom") ||
			clutter_actor_get_transition(priv->pushActor, "margin-left") ||
			clutter_actor_get_transition(priv->pushActor, "margin-right"))
		{
			clutter_actor_save_easing_state(priv->pushActor);
			clutter_actor_set_easing_duration(priv->pushActor, duration);
			clutter_actor_set_easing_mode(priv->pushActor, CLUTTER_EASE_OUT_CUBIC);
			_xfdashboard_edge_panel_set_push_margin(self, margin);
			clutter_actor_restore_easing_state(priv->pushActor);
		}
	}
}

/* Stop timer to hide panel */
static void _xfdashboard_edge_panel_cancel_hide(XfdashboardEdgePanel *self)
{
	XfdashboardEdgePanelPrivate		*priv;

	priv=self->priv;

	if(priv->hideTimeoutID)
	{
		g_source_remove(priv->hideTimeoutID);
		priv->hideTimeoutID=0;
	}
}

/* Check if keyboard focus is at an actor in this panel */
static gboolean _xfdashboard_edge_panel_has_focus(XfdashboardEdgePanel *self)
{
	XfdashboardEdgePanelPrivate		*priv;
	XfdashboardFocusable			*focus;

	priv=self->priv;

	if(!priv->focusManager) return(FALSE);

	focus=xfdashboard_focus_manager_get_focus(priv->focusManager);
	return(focus &&
			CLUTTER_IS_ACTOR(focus) &&
			clutter_actor_contains(CLUTTER_ACTOR(self), CLUTTER_ACTOR(focus)));
}

/* Time to hide panel is reached */
static gboolean _xfdashboard_edge_panel_on_hide_timeout(gpointer inUserData)
{
	XfdashboardEdgePanel			*self;

	self=XFDASHBOARD_EDGE_PANEL(inUserData);

	self->priv->hideTimeoutID=0;
	if(!_xfdashboard_edge_panel_has_focus(self))
	{
		xfdashboard_edge_panel_set_revealed(self, FALSE);
	}

	return(G_SOURCE_REMOVE);
}

/* Start timer to hide panel if not started yet */
static void _xfdashboard_edge_panel_schedule_hide(XfdashboardEdgePanel *self)
{
	XfdashboardEdgePanelPrivate		*priv;

	priv=self->priv;

	if(!priv->isRevealed || priv->hideTimeoutID) return;

	priv->hideTimeoutID=g_timeout_add(priv->hideDelay, _xfdashboard_edge_panel_on_hide_timeout, self);
}

/* Check pointer position at stage for each motion */
static gboolean _xfdashboard_edge_panel_on_stage_event(XfdashboardEdgePanel *self,
														ClutterEvent *inEvent,
														gpointer inUserData)
{
	XfdashboardEdgePanelPrivate		*priv;
	ClutterActor					*area;
	ClutterActor					*parent;
	gfloat							pointerX, pointerY;
	gfloat							areaX, areaY, areaWidth, areaHeight;
	gfloat							parentX, parentY;
	ClutterActorBox					box;
	gboolean						isAtEdge;
	gboolean						isInside;

	g_return_val_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self), CLUTTER_EVENT_PROPAGATE);

	priv=self->priv;

	if(!priv->autoHide || clutter_event_type(inEvent)!=CLUTTER_MOTION) return(CLUTTER_EVENT_PROPAGATE);

	clutter_event_get_coords(inEvent, &pointerX, &pointerY);

	/* Edges are those of the monitor this panel is on */
	area=CLUTTER_ACTOR(xfdashboard_get_stage_of_actor(CLUTTER_ACTOR(self)));
	if(!area) area=priv->stage;
	clutter_actor_get_transformed_position(area, &areaX, &areaY);
	clutter_actor_get_transformed_size(area, &areaWidth, &areaHeight);

	/* Transformed values are not exact, e.g. 0.00006 instead of 0 */
	areaX=roundf(areaX);
	areaY=roundf(areaY);
	areaWidth=roundf(areaWidth);
	areaHeight=roundf(areaHeight);

	isAtEdge=FALSE;
	if(pointerX>=areaX && pointerX<areaX+areaWidth &&
		pointerY>=areaY && pointerY<areaY+areaHeight)
	{
		switch(priv->edge)
		{
			case XFDASHBOARD_ORIENTATION_TOP:
				isAtEdge=(pointerY<areaY+priv->triggerSize);
				break;

			case XFDASHBOARD_ORIENTATION_BOTTOM:
				isAtEdge=(pointerY>=areaY+areaHeight-priv->triggerSize);
				break;

			case XFDASHBOARD_ORIENTATION_LEFT:
				isAtEdge=(pointerX<areaX+priv->triggerSize);
				break;

			case XFDASHBOARD_ORIENTATION_RIGHT:
				isAtEdge=(pointerX>=areaX+areaWidth-priv->triggerSize);
				break;
		}
	}

	if(isAtEdge)
	{
		_xfdashboard_edge_panel_cancel_hide(self);
		if(!priv->isRevealed) xfdashboard_edge_panel_set_revealed(self, TRUE);
		return(CLUTTER_EVENT_PROPAGATE);
	}

	if(!priv->isRevealed) return(CLUTTER_EVENT_PROPAGATE);

	/* Check pointer against place of panel when shown, not where it is
	 * while it slides in.
	 */
	parent=clutter_actor_get_parent(CLUTTER_ACTOR(self));
	if(!parent) return(CLUTTER_EVENT_PROPAGATE);

	clutter_actor_get_transformed_position(parent, &parentX, &parentY);
	clutter_actor_get_allocation_box(CLUTTER_ACTOR(self), &box);
	isInside=(pointerX>=parentX+box.x1-INSIDE_MARGIN &&
				pointerX<parentX+box.x2+INSIDE_MARGIN &&
				pointerY>=parentY+box.y1-INSIDE_MARGIN &&
				pointerY<parentY+box.y2+INSIDE_MARGIN);

	/* Keep panel while a button is held, e.g. to drag a window onto it */
	if(isInside ||
		(clutter_event_get_state(inEvent) & (CLUTTER_BUTTON1_MASK | CLUTTER_BUTTON2_MASK | CLUTTER_BUTTON3_MASK)))
	{
		_xfdashboard_edge_panel_cancel_hide(self);
	}
		else _xfdashboard_edge_panel_schedule_hide(self);

	return(CLUTTER_EVENT_PROPAGATE);
}

/* Keyboard focus changed */
static void _xfdashboard_edge_panel_on_focus_changed(XfdashboardEdgePanel *self,
														XfdashboardFocusable *inOldFocus,
														XfdashboardFocusable *inNewFocus,
														gpointer inUserData)
{
	XfdashboardEdgePanelPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self));

	priv=self->priv;

	if(!priv->autoHide) return;

	if(inNewFocus &&
		CLUTTER_IS_ACTOR(inNewFocus) &&
		clutter_actor_contains(CLUTTER_ACTOR(self), CLUTTER_ACTOR(inNewFocus)))
	{
		_xfdashboard_edge_panel_cancel_hide(self);
		xfdashboard_edge_panel_set_revealed(self, TRUE);
	}
		else if(inOldFocus &&
				CLUTTER_IS_ACTOR(inOldFocus) &&
				clutter_actor_contains(CLUTTER_ACTOR(self), CLUTTER_ACTOR(inOldFocus)))
		{
			_xfdashboard_edge_panel_schedule_hide(self);
		}
}

/* Disconnect from stage and focus manager */
static void _xfdashboard_edge_panel_disconnect(XfdashboardEdgePanel *self)
{
	XfdashboardEdgePanelPrivate		*priv;

	priv=self->priv;

	_xfdashboard_edge_panel_cancel_hide(self);

	if(priv->stage)
	{
		if(priv->stageEventSignalID) g_signal_handler_disconnect(priv->stage, priv->stageEventSignalID);
		priv->stageEventSignalID=0;
		priv->stage=NULL;
	}

	if(priv->focusManager)
	{
		if(priv->focusChangedSignalID) g_signal_handler_disconnect(priv->focusManager, priv->focusChangedSignalID);
		priv->focusChangedSignalID=0;
		g_object_unref(priv->focusManager);
		priv->focusManager=NULL;
	}
}

/* IMPLEMENTATION: ClutterActor */

/* Get preferred width. A panel at the top or bottom edge asks its
 * children for the width at its natural height, as some (like the
 * workspace selector) are as wide as the monitor for each item otherwise.
 * It is never wider than its parent.
 */
static void _xfdashboard_edge_panel_get_preferred_width(ClutterActor *inActor,
														gfloat inForHeight,
														gfloat *outMinWidth,
														gfloat *outNaturalWidth)
{
	XfdashboardEdgePanel			*self;
	XfdashboardEdgePanelPrivate		*priv;
	ClutterActor					*parent;
	gfloat							height;
	gfloat							minWidth, naturalWidth;

	self=XFDASHBOARD_EDGE_PANEL(inActor);
	priv=self->priv;

	if(inForHeight<0.0f &&
		(priv->edge==XFDASHBOARD_ORIENTATION_TOP || priv->edge==XFDASHBOARD_ORIENTATION_BOTTOM))
	{
		clutter_actor_get_preferred_height(inActor, -1.0f, NULL, &height);
		inForHeight=height;
	}

	CLUTTER_ACTOR_CLASS(xfdashboard_edge_panel_parent_class)->get_preferred_width(inActor, inForHeight, &minWidth, &naturalWidth);

	parent=clutter_actor_get_parent(inActor);
	if(parent && clutter_actor_get_width(parent)>0.0f)
	{
		minWidth=MIN(minWidth, clutter_actor_get_width(parent));
		naturalWidth=MIN(naturalWidth, clutter_actor_get_width(parent));
	}

	if(outMinWidth) *outMinWidth=minWidth;
	if(outNaturalWidth) *outNaturalWidth=naturalWidth;
}

/* Get preferred height, see _xfdashboard_edge_panel_get_preferred_width() */
static void _xfdashboard_edge_panel_get_preferred_height(ClutterActor *inActor,
															gfloat inForWidth,
															gfloat *outMinHeight,
															gfloat *outNaturalHeight)
{
	XfdashboardEdgePanel			*self;
	XfdashboardEdgePanelPrivate		*priv;
	ClutterActor					*parent;
	gfloat							width;
	gfloat							minHeight, naturalHeight;

	self=XFDASHBOARD_EDGE_PANEL(inActor);
	priv=self->priv;

	if(inForWidth<0.0f &&
		(priv->edge==XFDASHBOARD_ORIENTATION_LEFT || priv->edge==XFDASHBOARD_ORIENTATION_RIGHT))
	{
		clutter_actor_get_preferred_width(inActor, -1.0f, NULL, &width);
		inForWidth=width;
	}

	CLUTTER_ACTOR_CLASS(xfdashboard_edge_panel_parent_class)->get_preferred_height(inActor, inForWidth, &minHeight, &naturalHeight);

	parent=clutter_actor_get_parent(inActor);
	if(parent && clutter_actor_get_height(parent)>0.0f)
	{
		minHeight=MIN(minHeight, clutter_actor_get_height(parent));
		naturalHeight=MIN(naturalHeight, clutter_actor_get_height(parent));
	}

	if(outMinHeight) *outMinHeight=minHeight;
	if(outNaturalHeight) *outNaturalHeight=naturalHeight;
}


/* Allocate actor. The parent class has its own allocate function, so
 * Clutter only lets the layout manager place the children if asked to.
 */
static void _xfdashboard_edge_panel_allocate(ClutterActor *inActor,
												const ClutterActorBox *inBox,
												ClutterAllocationFlags inFlags)
{
	CLUTTER_ACTOR_CLASS(xfdashboard_edge_panel_parent_class)->allocate(inActor, inBox, inFlags | CLUTTER_DELEGATE_LAYOUT);
}

/* Actor will be mapped */
static void _xfdashboard_edge_panel_map(ClutterActor *inActor)
{
	XfdashboardEdgePanel			*self;
	XfdashboardEdgePanelPrivate		*priv;

	self=XFDASHBOARD_EDGE_PANEL(inActor);
	priv=self->priv;

	CLUTTER_ACTOR_CLASS(xfdashboard_edge_panel_parent_class)->map(inActor);

	_xfdashboard_edge_panel_disconnect(self);

	priv->stage=clutter_actor_get_stage(inActor);
	if(priv->stage)
	{
		priv->stageEventSignalID=g_signal_connect_swapped(priv->stage,
															"captured-event",
															G_CALLBACK(_xfdashboard_edge_panel_on_stage_event),
															self);
	}

	priv->focusManager=xfdashboard_core_get_focus_manager(NULL);
	if(priv->focusManager)
	{
		g_object_ref(priv->focusManager);
		priv->focusChangedSignalID=g_signal_connect_swapped(priv->focusManager,
															"changed",
															G_CALLBACK(_xfdashboard_edge_panel_on_focus_changed),
															self);
	}

	/* Start hidden each time the dashboard is shown */
	priv->isRevealed=_xfdashboard_edge_panel_has_focus(self);
	_xfdashboard_edge_panel_update(self, FALSE);
}

/* Actor will be unmapped */
static void _xfdashboard_edge_panel_unmap(ClutterActor *inActor)
{
	_xfdashboard_edge_panel_disconnect(XFDASHBOARD_EDGE_PANEL(inActor));

	CLUTTER_ACTOR_CLASS(xfdashboard_edge_panel_parent_class)->unmap(inActor);
}

/* Allocation changed, keep a hidden panel just out of view */
static void _xfdashboard_edge_panel_on_allocation_changed(XfdashboardEdgePanel *self,
															ClutterActorBox *inBox,
															ClutterAllocationFlags inFlags,
															gpointer inUserData)
{
	XfdashboardEdgePanelPrivate		*priv;

	priv=self->priv;


	if(priv->autoHide &&
		!priv->isRevealed &&
		!clutter_actor_get_transition(CLUTTER_ACTOR(self), "translation-x") &&
		!clutter_actor_get_transition(CLUTTER_ACTOR(self), "translation-y"))
	{
		_xfdashboard_edge_panel_update(self, FALSE);
	}
}

/* IMPLEMENTATION: GObject */

/* Dispose this object */
static void _xfdashboard_edge_panel_dispose(GObject *inObject)
{
	XfdashboardEdgePanel			*self=XFDASHBOARD_EDGE_PANEL(inObject);

	_xfdashboard_edge_panel_disconnect(self);

	if(self->priv->pushActor)
	{
		g_object_remove_weak_pointer(G_OBJECT(self->priv->pushActor), (gpointer*)&self->priv->pushActor);
		self->priv->pushActor=NULL;
	}

	/* Call parent's class dispose method */
	G_OBJECT_CLASS(xfdashboard_edge_panel_parent_class)->dispose(inObject);
}

/* Set/get properties */
static void _xfdashboard_edge_panel_set_property(GObject *inObject,
													guint inPropID,
													const GValue *inValue,
													GParamSpec *inSpec)
{
	XfdashboardEdgePanel			*self=XFDASHBOARD_EDGE_PANEL(inObject);

	switch(inPropID)
	{
		case PROP_EDGE:
			xfdashboard_edge_panel_set_edge(self, g_value_get_enum(inValue));
			break;

		case PROP_AUTO_HIDE:
			xfdashboard_edge_panel_set_auto_hide(self, g_value_get_boolean(inValue));
			break;

		case PROP_TRIGGER_SIZE:
			xfdashboard_edge_panel_set_trigger_size(self, g_value_get_float(inValue));
			break;

		case PROP_HIDE_DELAY:
			xfdashboard_edge_panel_set_hide_delay(self, g_value_get_uint(inValue));
			break;

		case PROP_REVEALED:
			xfdashboard_edge_panel_set_revealed(self, g_value_get_boolean(inValue));
			break;

		case PROP_PUSH_ACTOR:
			xfdashboard_edge_panel_set_push_actor(self, CLUTTER_ACTOR(g_value_get_object(inValue)));
			break;

		case PROP_PUSH_GAP:
			xfdashboard_edge_panel_set_push_gap(self, g_value_get_float(inValue));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID(inObject, inPropID, inSpec);
			break;
	}
}

static void _xfdashboard_edge_panel_get_property(GObject *inObject,
													guint inPropID,
													GValue *outValue,
													GParamSpec *inSpec)
{
	XfdashboardEdgePanelPrivate		*priv=XFDASHBOARD_EDGE_PANEL(inObject)->priv;

	switch(inPropID)
	{
		case PROP_EDGE:
			g_value_set_enum(outValue, priv->edge);
			break;

		case PROP_AUTO_HIDE:
			g_value_set_boolean(outValue, priv->autoHide);
			break;

		case PROP_TRIGGER_SIZE:
			g_value_set_float(outValue, priv->triggerSize);
			break;

		case PROP_HIDE_DELAY:
			g_value_set_uint(outValue, priv->hideDelay);
			break;

		case PROP_REVEALED:
			g_value_set_boolean(outValue, priv->isRevealed);
			break;

		case PROP_PUSH_ACTOR:
			g_value_set_object(outValue, priv->pushActor);
			break;

		case PROP_PUSH_GAP:
			g_value_set_float(outValue, priv->pushGap);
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
static void xfdashboard_edge_panel_class_init(XfdashboardEdgePanelClass *klass)
{
	XfdashboardActorClass		*actorClass=XFDASHBOARD_ACTOR_CLASS(klass);
	ClutterActorClass			*clutterActorClass=CLUTTER_ACTOR_CLASS(klass);
	GObjectClass				*gobjectClass=G_OBJECT_CLASS(klass);

	/* Override functions */
	gobjectClass->dispose=_xfdashboard_edge_panel_dispose;
	gobjectClass->set_property=_xfdashboard_edge_panel_set_property;
	gobjectClass->get_property=_xfdashboard_edge_panel_get_property;

	clutterActorClass->get_preferred_width=_xfdashboard_edge_panel_get_preferred_width;
	clutterActorClass->get_preferred_height=_xfdashboard_edge_panel_get_preferred_height;
	clutterActorClass->allocate=_xfdashboard_edge_panel_allocate;
	clutterActorClass->map=_xfdashboard_edge_panel_map;
	clutterActorClass->unmap=_xfdashboard_edge_panel_unmap;

	/* Define properties */
	XfdashboardEdgePanelProperties[PROP_EDGE]=
		g_param_spec_enum("edge",
							"Edge",
							"Edge of the monitor where the panel is and which the pointer must touch to reveal it",
							XFDASHBOARD_TYPE_ORIENTATION,
							XFDASHBOARD_ORIENTATION_TOP,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardEdgePanelProperties[PROP_AUTO_HIDE]=
		g_param_spec_boolean("auto-hide",
								"Auto hide",
								"Whether the panel is hidden until the pointer touches its edge",
								TRUE,
								G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardEdgePanelProperties[PROP_TRIGGER_SIZE]=
		g_param_spec_float("trigger-size",
							"Trigger size",
							"Distance in pixels from the edge in which the pointer reveals the panel",
							1.0f, 200.0f,
							DEFAULT_TRIGGER_SIZE,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardEdgePanelProperties[PROP_HIDE_DELAY]=
		g_param_spec_uint("hide-delay",
							"Hide delay",
							"Time in milliseconds before the panel hides after the pointer left it",
							0, 10000,
							DEFAULT_HIDE_DELAY,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardEdgePanelProperties[PROP_REVEALED]=
		g_param_spec_boolean("revealed",
								"Revealed",
								"Whether the panel is revealed",
								FALSE,
								G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardEdgePanelProperties[PROP_PUSH_ACTOR]=
		g_param_spec_object("push-actor",
							"Push actor",
							"Actor which gets a margin at the panel's edge while the panel is shown, so that the panel never covers it",
							CLUTTER_TYPE_ACTOR,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardEdgePanelProperties[PROP_PUSH_GAP]=
		g_param_spec_float("push-gap",
							"Push gap",
							"Space in pixels between the shown panel and the push actor",
							0.0f, G_MAXFLOAT,
							DEFAULT_PUSH_GAP,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties(gobjectClass, PROP_LAST, XfdashboardEdgePanelProperties);

	/* Define stylable properties */
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardEdgePanelProperties[PROP_EDGE]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardEdgePanelProperties[PROP_AUTO_HIDE]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardEdgePanelProperties[PROP_TRIGGER_SIZE]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardEdgePanelProperties[PROP_HIDE_DELAY]);
	xfdashboard_actor_install_stylable_property(actorClass, XfdashboardEdgePanelProperties[PROP_PUSH_GAP]);
}

/* Object initialization
 * Create private structure and set up default values
 */
static void xfdashboard_edge_panel_init(XfdashboardEdgePanel *self)
{
	XfdashboardEdgePanelPrivate		*priv;

	priv=self->priv=xfdashboard_edge_panel_get_instance_private(self);

	/* Set up default values */
	priv->edge=XFDASHBOARD_ORIENTATION_TOP;
	priv->autoHide=TRUE;
	priv->triggerSize=DEFAULT_TRIGGER_SIZE;
	priv->hideDelay=DEFAULT_HIDE_DELAY;
	priv->isRevealed=FALSE;
	priv->stage=NULL;
	priv->stageEventSignalID=0;
	priv->focusManager=NULL;
	priv->focusChangedSignalID=0;
	priv->hideTimeoutID=0;
	priv->pushActor=NULL;
	priv->pushGap=DEFAULT_PUSH_GAP;
	priv->pushOriginalMargin=0.0f;

	/* Set up actor */
	clutter_actor_set_layout_manager(CLUTTER_ACTOR(self), clutter_bin_layout_new(CLUTTER_BIN_ALIGNMENT_CENTER, CLUTTER_BIN_ALIGNMENT_CENTER));

	g_signal_connect(self, "allocation-changed", G_CALLBACK(_xfdashboard_edge_panel_on_allocation_changed), NULL);
}

/* IMPLEMENTATION: Public API */

/* Create new actor */
ClutterActor* xfdashboard_edge_panel_new(void)
{
	return(CLUTTER_ACTOR(g_object_new(XFDASHBOARD_TYPE_EDGE_PANEL, NULL)));
}

/* Get/set edge */
XfdashboardOrientation xfdashboard_edge_panel_get_edge(XfdashboardEdgePanel *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self), XFDASHBOARD_ORIENTATION_TOP);

	return(self->priv->edge);
}

void xfdashboard_edge_panel_set_edge(XfdashboardEdgePanel *self, const XfdashboardOrientation inEdge)
{
	XfdashboardEdgePanelPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self));
	g_return_if_fail(inEdge<=XFDASHBOARD_ORIENTATION_BOTTOM);

	priv=self->priv;

	if(priv->edge!=inEdge)
	{
		priv->edge=inEdge;
		_xfdashboard_edge_panel_update(self, FALSE);

		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardEdgePanelProperties[PROP_EDGE]);
	}
}

/* Get/set whether panel hides itself */
gboolean xfdashboard_edge_panel_get_auto_hide(XfdashboardEdgePanel *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self), FALSE);

	return(self->priv->autoHide);
}

void xfdashboard_edge_panel_set_auto_hide(XfdashboardEdgePanel *self, gboolean inAutoHide)
{
	XfdashboardEdgePanelPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self));

	priv=self->priv;

	if(priv->autoHide!=inAutoHide)
	{
		priv->autoHide=inAutoHide;
		if(!priv->autoHide) _xfdashboard_edge_panel_cancel_hide(self);
		_xfdashboard_edge_panel_update(self, FALSE);

		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardEdgePanelProperties[PROP_AUTO_HIDE]);
	}
}

/* Get/set size of area at edge which reveals panel */
gfloat xfdashboard_edge_panel_get_trigger_size(XfdashboardEdgePanel *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self), 0.0f);

	return(self->priv->triggerSize);
}

void xfdashboard_edge_panel_set_trigger_size(XfdashboardEdgePanel *self, const gfloat inSize)
{
	XfdashboardEdgePanelPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self));
	g_return_if_fail(inSize>=1.0f);

	priv=self->priv;

	if(priv->triggerSize!=inSize)
	{
		priv->triggerSize=inSize;

		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardEdgePanelProperties[PROP_TRIGGER_SIZE]);
	}
}

/* Get/set delay before panel hides */
guint xfdashboard_edge_panel_get_hide_delay(XfdashboardEdgePanel *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self), 0);

	return(self->priv->hideDelay);
}

void xfdashboard_edge_panel_set_hide_delay(XfdashboardEdgePanel *self, guint inDelay)
{
	XfdashboardEdgePanelPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self));

	priv=self->priv;

	if(priv->hideDelay!=inDelay)
	{
		priv->hideDelay=inDelay;

		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardEdgePanelProperties[PROP_HIDE_DELAY]);
	}
}

/* Get/set whether panel is revealed */
gboolean xfdashboard_edge_panel_get_revealed(XfdashboardEdgePanel *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self), FALSE);

	return(self->priv->isRevealed);
}

void xfdashboard_edge_panel_set_revealed(XfdashboardEdgePanel *self, gboolean inRevealed)
{
	XfdashboardEdgePanelPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self));

	priv=self->priv;

	if(priv->isRevealed!=inRevealed)
	{
		priv->isRevealed=inRevealed;
		if(priv->isRevealed) _xfdashboard_edge_panel_cancel_hide(self);
		_xfdashboard_edge_panel_update(self, TRUE);

		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardEdgePanelProperties[PROP_REVEALED]);
	}
}

/* Get/set actor which makes room for the shown panel */
ClutterActor* xfdashboard_edge_panel_get_push_actor(XfdashboardEdgePanel *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self), NULL);

	return(self->priv->pushActor);
}

void xfdashboard_edge_panel_set_push_actor(XfdashboardEdgePanel *self, ClutterActor *inActor)
{
	XfdashboardEdgePanelPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self));
	g_return_if_fail(!inActor || CLUTTER_IS_ACTOR(inActor));

	priv=self->priv;

	if(priv->pushActor!=inActor)
	{
		/* Give old actor its margin back */
		if(priv->pushActor)
		{
			_xfdashboard_edge_panel_set_push_margin(self, priv->pushOriginalMargin);
			g_object_remove_weak_pointer(G_OBJECT(priv->pushActor), (gpointer*)&priv->pushActor);
		}

		priv->pushActor=inActor;
		if(priv->pushActor)
		{
			g_object_add_weak_pointer(G_OBJECT(priv->pushActor), (gpointer*)&priv->pushActor);
			priv->pushOriginalMargin=_xfdashboard_edge_panel_get_push_margin(self);
		}

		_xfdashboard_edge_panel_update(self, FALSE);

		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardEdgePanelProperties[PROP_PUSH_ACTOR]);
	}
}

/* Get/set space between shown panel and push actor */
gfloat xfdashboard_edge_panel_get_push_gap(XfdashboardEdgePanel *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self), 0.0f);

	return(self->priv->pushGap);
}

void xfdashboard_edge_panel_set_push_gap(XfdashboardEdgePanel *self, const gfloat inGap)
{
	XfdashboardEdgePanelPrivate		*priv;

	g_return_if_fail(XFDASHBOARD_IS_EDGE_PANEL(self));
	g_return_if_fail(inGap>=0.0f);

	priv=self->priv;

	if(priv->pushGap!=inGap)
	{
		priv->pushGap=inGap;

		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardEdgePanelProperties[PROP_PUSH_GAP]);
	}
}
