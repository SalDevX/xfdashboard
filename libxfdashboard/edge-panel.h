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

#ifndef __LIBXFDASHBOARD_EDGE_PANEL__
#define __LIBXFDASHBOARD_EDGE_PANEL__

#if !defined(__LIBXFDASHBOARD_H_INSIDE__) && !defined(LIBXFDASHBOARD_COMPILATION)
#error "Only <libxfdashboard/libxfdashboard.h> can be included directly."
#endif

#include <clutter/clutter.h>

#include <libxfdashboard/background.h>
#include <libxfdashboard/types.h>

G_BEGIN_DECLS

#define XFDASHBOARD_TYPE_EDGE_PANEL				(xfdashboard_edge_panel_get_type())
#define XFDASHBOARD_EDGE_PANEL(obj)				(G_TYPE_CHECK_INSTANCE_CAST((obj), XFDASHBOARD_TYPE_EDGE_PANEL, XfdashboardEdgePanel))
#define XFDASHBOARD_IS_EDGE_PANEL(obj)			(G_TYPE_CHECK_INSTANCE_TYPE((obj), XFDASHBOARD_TYPE_EDGE_PANEL))
#define XFDASHBOARD_EDGE_PANEL_CLASS(klass)		(G_TYPE_CHECK_CLASS_CAST((klass), XFDASHBOARD_TYPE_EDGE_PANEL, XfdashboardEdgePanelClass))
#define XFDASHBOARD_IS_EDGE_PANEL_CLASS(klass)	(G_TYPE_CHECK_CLASS_TYPE((klass), XFDASHBOARD_TYPE_EDGE_PANEL))
#define XFDASHBOARD_EDGE_PANEL_GET_CLASS(obj)	(G_TYPE_INSTANCE_GET_CLASS((obj), XFDASHBOARD_TYPE_EDGE_PANEL, XfdashboardEdgePanelClass))

typedef struct _XfdashboardEdgePanel			XfdashboardEdgePanel;
typedef struct _XfdashboardEdgePanelClass		XfdashboardEdgePanelClass;
typedef struct _XfdashboardEdgePanelPrivate		XfdashboardEdgePanelPrivate;

struct _XfdashboardEdgePanel
{
	/*< private >*/
	/* Parent instance */
	XfdashboardBackground			parent_instance;

	/* Private structure */
	XfdashboardEdgePanelPrivate		*priv;
};

struct _XfdashboardEdgePanelClass
{
	/*< private >*/
	/* Parent class */
	XfdashboardBackgroundClass		parent_class;
};

/* Public API */
GType xfdashboard_edge_panel_get_type(void);

ClutterActor* xfdashboard_edge_panel_new(void);

XfdashboardOrientation xfdashboard_edge_panel_get_edge(XfdashboardEdgePanel *self);
void xfdashboard_edge_panel_set_edge(XfdashboardEdgePanel *self, const XfdashboardOrientation inEdge);

gboolean xfdashboard_edge_panel_get_auto_hide(XfdashboardEdgePanel *self);
void xfdashboard_edge_panel_set_auto_hide(XfdashboardEdgePanel *self, gboolean inAutoHide);

gfloat xfdashboard_edge_panel_get_trigger_size(XfdashboardEdgePanel *self);
void xfdashboard_edge_panel_set_trigger_size(XfdashboardEdgePanel *self, const gfloat inSize);

guint xfdashboard_edge_panel_get_hide_delay(XfdashboardEdgePanel *self);
void xfdashboard_edge_panel_set_hide_delay(XfdashboardEdgePanel *self, guint inDelay);

ClutterActor* xfdashboard_edge_panel_get_push_actor(XfdashboardEdgePanel *self);
void xfdashboard_edge_panel_set_push_actor(XfdashboardEdgePanel *self, ClutterActor *inActor);

gfloat xfdashboard_edge_panel_get_push_gap(XfdashboardEdgePanel *self);
void xfdashboard_edge_panel_set_push_gap(XfdashboardEdgePanel *self, const gfloat inGap);

gboolean xfdashboard_edge_panel_get_revealed(XfdashboardEdgePanel *self);
void xfdashboard_edge_panel_set_revealed(XfdashboardEdgePanel *self, gboolean inRevealed);

G_END_DECLS

#endif	/* __LIBXFDASHBOARD_EDGE_PANEL__ */
