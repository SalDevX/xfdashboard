/*
 * blur-effect: Blurs and dims an actor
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

#ifndef __LIBXFDASHBOARD_BLUR_EFFECT__
#define __LIBXFDASHBOARD_BLUR_EFFECT__

#if !defined(__LIBXFDASHBOARD_H_INSIDE__) && !defined(LIBXFDASHBOARD_COMPILATION)
#error "Only <libxfdashboard/libxfdashboard.h> can be included directly."
#endif

#include <clutter/clutter.h>

G_BEGIN_DECLS

#define XFDASHBOARD_TYPE_BLUR_EFFECT				(xfdashboard_blur_effect_get_type())
#define XFDASHBOARD_BLUR_EFFECT(obj)				(G_TYPE_CHECK_INSTANCE_CAST((obj), XFDASHBOARD_TYPE_BLUR_EFFECT, XfdashboardBlurEffect))
#define XFDASHBOARD_IS_BLUR_EFFECT(obj)				(G_TYPE_CHECK_INSTANCE_TYPE((obj), XFDASHBOARD_TYPE_BLUR_EFFECT))
#define XFDASHBOARD_BLUR_EFFECT_CLASS(klass)		(G_TYPE_CHECK_CLASS_CAST((klass), XFDASHBOARD_TYPE_BLUR_EFFECT, XfdashboardBlurEffectClass))
#define XFDASHBOARD_IS_BLUR_EFFECT_CLASS(klass)		(G_TYPE_CHECK_CLASS_TYPE((klass), XFDASHBOARD_TYPE_BLUR_EFFECT))
#define XFDASHBOARD_BLUR_EFFECT_GET_CLASS(obj)		(G_TYPE_INSTANCE_GET_CLASS((obj), XFDASHBOARD_TYPE_BLUR_EFFECT, XfdashboardBlurEffectClass))

typedef struct _XfdashboardBlurEffect				XfdashboardBlurEffect;
typedef struct _XfdashboardBlurEffectClass			XfdashboardBlurEffectClass;
typedef struct _XfdashboardBlurEffectPrivate		XfdashboardBlurEffectPrivate;

struct _XfdashboardBlurEffect
{
	/*< private >*/
	/* Parent instance */
	ClutterOffscreenEffect				parent_instance;

	/* Private structure */
	XfdashboardBlurEffectPrivate		*priv;
};

struct _XfdashboardBlurEffectClass
{
	/*< private >*/
	/* Parent class */
	ClutterOffscreenEffectClass			parent_class;
};

/* Public API */
GType xfdashboard_blur_effect_get_type(void);

ClutterEffect* xfdashboard_blur_effect_new(void);

gfloat xfdashboard_blur_effect_get_radius(XfdashboardBlurEffect *self);
void xfdashboard_blur_effect_set_radius(XfdashboardBlurEffect *self, const gfloat inRadius);

gfloat xfdashboard_blur_effect_get_dim(XfdashboardBlurEffect *self);
void xfdashboard_blur_effect_set_dim(XfdashboardBlurEffect *self, const gfloat inDim);

gfloat xfdashboard_blur_effect_get_strength(XfdashboardBlurEffect *self);
void xfdashboard_blur_effect_set_strength(XfdashboardBlurEffect *self, const gfloat inStrength);

G_END_DECLS

#endif	/* __LIBXFDASHBOARD_BLUR_EFFECT__ */
