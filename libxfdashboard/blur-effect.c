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

#define COGL_ENABLE_EXPERIMENTAL_API
#define CLUTTER_ENABLE_EXPERIMENTAL_API

#include <libxfdashboard/blur-effect.h>

#include <glib/gi18n-lib.h>


/* Define this class in GObject system */
#define MAX_ITERATIONS		5

struct _XfdashboardBlurEffectPrivate
{
	/* Properties related */
	gfloat				radius;
	gfloat				dim;
	gfloat				strength;

	/* Instance related */
	CoglHandle			texture;						/* Actor drawn by offscreen effect, not referenced */
	gint				textureWidth;
	gint				textureHeight;

	gint				iterations;
	gfloat				offset;

	/* Levels are halved in size, index 0 is not used. Passes up use their
	 * own textures, as Cogl must not see two framebuffers which depend on
	 * each other.
	 */
	CoglTexture			*levelTexture[MAX_ITERATIONS+1];
	CoglFramebuffer		*levelFramebuffer[MAX_ITERATIONS+1];
	CoglTexture			*upTexture[MAX_ITERATIONS+1];
	CoglFramebuffer		*upFramebuffer[MAX_ITERATIONS+1];
	gint				levelWidth[MAX_ITERATIONS+1];
	gint				levelHeight[MAX_ITERATIONS+1];

	CoglPipeline		*downPipeline[MAX_ITERATIONS+1];
	CoglPipeline		*upPipeline[MAX_ITERATIONS+1];
	CoglPipeline		*plainPipeline;
	CoglPipeline		*finalPipeline;
};

G_DEFINE_TYPE_WITH_PRIVATE(XfdashboardBlurEffect,
							xfdashboard_blur_effect,
							CLUTTER_TYPE_OFFSCREEN_EFFECT)

/* Properties */
enum
{
	PROP_0,

	PROP_RADIUS,
	PROP_DIM,
	PROP_STRENGTH,

	PROP_LAST
};

static GParamSpec* XfdashboardBlurEffectProperties[PROP_LAST]={ 0, };


/* IMPLEMENTATION: Private variables and methods */
#define DEFAULT_RADIUS		14.0f
#define DEFAULT_DIM			0.35f

/* Dual Kawase blur: the image is halved in size a few times and then
 * doubled again, sampling around each pixel at every step. Most of the
 * work is done on small images, and the result is smooth and wide.
 * "half_pixel" is half a pixel of the target image, times the offset.
 */
static const gchar *_xfdashboard_blur_effect_glsl_declarations=
	"uniform vec2 half_pixel;\n";

static const gchar *_xfdashboard_blur_effect_glsl_down=
	"  vec2 uv=cogl_tex_coord.st;\n"
	"  vec4 sum=texture2D(cogl_sampler, uv)*4.0;\n"
	"  sum+=texture2D(cogl_sampler, uv-half_pixel);\n"
	"  sum+=texture2D(cogl_sampler, uv+half_pixel);\n"
	"  sum+=texture2D(cogl_sampler, uv+vec2(half_pixel.x, -half_pixel.y));\n"
	"  sum+=texture2D(cogl_sampler, uv-vec2(half_pixel.x, -half_pixel.y));\n"
	"  cogl_texel=sum/8.0;\n";

static const gchar *_xfdashboard_blur_effect_glsl_up=
	"  vec2 uv=cogl_tex_coord.st;\n"
	"  vec4 sum=texture2D(cogl_sampler, uv+vec2(-half_pixel.x*2.0, 0.0));\n"
	"  sum+=texture2D(cogl_sampler, uv+vec2(-half_pixel.x, half_pixel.y))*2.0;\n"
	"  sum+=texture2D(cogl_sampler, uv+vec2(0.0, half_pixel.y*2.0));\n"
	"  sum+=texture2D(cogl_sampler, uv+vec2(half_pixel.x, half_pixel.y))*2.0;\n"
	"  sum+=texture2D(cogl_sampler, uv+vec2(half_pixel.x*2.0, 0.0));\n"
	"  sum+=texture2D(cogl_sampler, uv+vec2(half_pixel.x, -half_pixel.y))*2.0;\n"
	"  sum+=texture2D(cogl_sampler, uv+vec2(0.0, -half_pixel.y*2.0));\n"
	"  sum+=texture2D(cogl_sampler, uv+vec2(-half_pixel.x, -half_pixel.y))*2.0;\n"
	"  cogl_texel=sum/12.0;\n";

static CoglPipeline		*_xfdashboard_blur_effect_base_down_pipeline=NULL;
static CoglPipeline		*_xfdashboard_blur_effect_base_up_pipeline=NULL;
static CoglPipeline		*_xfdashboard_blur_effect_base_plain_pipeline=NULL;
static CoglPipeline		*_xfdashboard_blur_effect_base_final_pipeline=NULL;

static const gchar *_xfdashboard_blur_effect_glsl_final_declarations=
	"uniform vec2 half_pixel;\n"
	"uniform vec4 final_color;\n";

/* Create base pipeline for one pass */
static CoglPipeline* _xfdashboard_blur_effect_create_base_pipeline(CoglContext *inContext,
																	const gchar *inShader)
{
	CoglPipeline			*pipeline;
	CoglSnippet				*snippet;

	pipeline=cogl_pipeline_new(inContext);

	if(inShader)
	{
		snippet=cogl_snippet_new(COGL_SNIPPET_HOOK_TEXTURE_LOOKUP,
									_xfdashboard_blur_effect_glsl_declarations,
									NULL);
		cogl_snippet_set_replace(snippet, inShader);
		cogl_pipeline_add_layer_snippet(pipeline, 0, snippet);
		cogl_object_unref(snippet);
	}

	cogl_pipeline_set_layer_null_texture(pipeline, 0, COGL_TEXTURE_TYPE_2D);
	cogl_pipeline_set_layer_wrap_mode(pipeline, 0, COGL_PIPELINE_WRAP_MODE_CLAMP_TO_EDGE);
	cogl_pipeline_set_layer_filters(pipeline, 0, COGL_PIPELINE_FILTER_LINEAR, COGL_PIPELINE_FILTER_LINEAR);

	return(pipeline);
}

/* Find number of passes and offset for radius. The blur reaches about
 * offset*2^iterations pixels.
 */
static void _xfdashboard_blur_effect_update_radius(XfdashboardBlurEffect *self)
{
	XfdashboardBlurEffectPrivate	*priv;
	gint							iterations;

	priv=self->priv;

	iterations=1;
	while(iterations<MAX_ITERATIONS && (2.0f*(1<<iterations))<priv->radius) iterations++;

	priv->iterations=iterations;
	priv->offset=CLAMP(priv->radius/(1<<iterations), 1.0f, 4.0f);
}

/* Release textures of all levels */
static void _xfdashboard_blur_effect_free_levels(XfdashboardBlurEffect *self)
{
	XfdashboardBlurEffectPrivate	*priv;
	gint							i;

	priv=self->priv;

	for(i=1; i<=MAX_ITERATIONS; i++)
	{
		if(priv->levelFramebuffer[i])
		{
			cogl_object_unref(priv->levelFramebuffer[i]);
			priv->levelFramebuffer[i]=NULL;
		}

		if(priv->levelTexture[i])
		{
			cogl_object_unref(priv->levelTexture[i]);
			priv->levelTexture[i]=NULL;
		}

		if(priv->upFramebuffer[i])
		{
			cogl_object_unref(priv->upFramebuffer[i]);
			priv->upFramebuffer[i]=NULL;
		}

		if(priv->upTexture[i])
		{
			cogl_object_unref(priv->upTexture[i]);
			priv->upTexture[i]=NULL;
		}

		priv->levelWidth[i]=0;
		priv->levelHeight[i]=0;
	}
}

/* Create texture and framebuffer of one level */
static gboolean _xfdashboard_blur_effect_create_level(CoglContext *inContext,
														gint inWidth,
														gint inHeight,
														CoglTexture **outTexture,
														CoglFramebuffer **outFramebuffer)
{
	CoglError						*error;

	if(*outFramebuffer) cogl_object_unref(*outFramebuffer);
	if(*outTexture) cogl_object_unref(*outTexture);

	*outTexture=COGL_TEXTURE(cogl_texture_2d_new_with_size(inContext, inWidth, inHeight));
	*outFramebuffer=COGL_FRAMEBUFFER(cogl_offscreen_new_with_texture(*outTexture));

	error=NULL;
	if(!cogl_framebuffer_allocate(*outFramebuffer, &error))
	{
		g_warning("Unable to use the blur effect: %s", error ? error->message : "unknown error");
		if(error) cogl_error_free(error);
		return(FALSE);
	}

	cogl_framebuffer_orthographic(*outFramebuffer, 0, 0, inWidth, inHeight, -1, 1);
	return(TRUE);
}

/* Make sure all levels have a texture of the right size */
static gboolean _xfdashboard_blur_effect_ensure_levels(XfdashboardBlurEffect *self)
{
	XfdashboardBlurEffectPrivate	*priv;
	CoglContext						*context;
	gint							i;
	gint							width, height;

	priv=self->priv;
	context=clutter_backend_get_cogl_context(clutter_get_default_backend());

	for(i=1; i<=priv->iterations; i++)
	{
		width=MAX(1, priv->textureWidth>>i);
		height=MAX(1, priv->textureHeight>>i);
		if(priv->levelTexture[i] &&
			priv->levelWidth[i]==width &&
			priv->levelHeight[i]==height)
		{
			continue;
		}

		/* The smallest level is only drawn into on the way down */
		if(!_xfdashboard_blur_effect_create_level(context, width, height, &priv->levelTexture[i], &priv->levelFramebuffer[i]) ||
			(i<MAX_ITERATIONS && !_xfdashboard_blur_effect_create_level(context, width, height, &priv->upTexture[i], &priv->upFramebuffer[i])))
		{
			_xfdashboard_blur_effect_free_levels(self);
			return(FALSE);
		}

		priv->levelWidth[i]=width;
		priv->levelHeight[i]=height;
	}

	return(TRUE);
}

/* Run one pass from a texture into a framebuffer */
static void _xfdashboard_blur_effect_draw_pass(CoglFramebuffer *inFramebuffer,
												CoglPipeline *inPipeline,
												CoglHandle inTexture,
												gfloat inWidth,
												gfloat inHeight,
												gfloat inOffset)
{
	gfloat							halfPixel[2];
	gint							location;

	halfPixel[0]=(0.5f/inWidth)*inOffset;
	halfPixel[1]=(0.5f/inHeight)*inOffset;

	cogl_pipeline_set_layer_texture(inPipeline, 0, inTexture);
	location=cogl_pipeline_get_uniform_location(inPipeline, "half_pixel");
	if(location>-1) cogl_pipeline_set_uniform_float(inPipeline, location, 2, 1, halfPixel);

	cogl_framebuffer_draw_textured_rectangle(inFramebuffer,
												inPipeline,
												0, 0, inWidth, inHeight,
												0, 0, 1, 1);
}

/* IMPLEMENTATION: ClutterEffect */

/* Prepare painting */
static gboolean _xfdashboard_blur_effect_pre_paint(ClutterEffect *inEffect)
{
	XfdashboardBlurEffect			*self;
	XfdashboardBlurEffectPrivate	*priv;
	ClutterEffectClass				*parentClass;

	g_return_val_if_fail(XFDASHBOARD_IS_BLUR_EFFECT(inEffect), FALSE);

	self=XFDASHBOARD_BLUR_EFFECT(inEffect);
	priv=self->priv;

	/* Shaders are needed. If they are not available disable this effect. */
	if(!clutter_feature_available(CLUTTER_FEATURE_SHADERS_GLSL) ||
		!clutter_feature_available(CLUTTER_FEATURE_OFFSCREEN))
	{
		g_warning("Unable to use the blur effect: GLSL shaders or offscreen drawing are not available");
		clutter_actor_meta_set_enabled(CLUTTER_ACTOR_META(self), FALSE);
		return(FALSE);
	}

	/* Let the offscreen effect draw the actor into a texture */
	parentClass=CLUTTER_EFFECT_CLASS(xfdashboard_blur_effect_parent_class);
	if(!parentClass->pre_paint(inEffect)) return(FALSE);

	priv->texture=clutter_offscreen_effect_get_texture(CLUTTER_OFFSCREEN_EFFECT(self));
	if(!priv->texture) return(FALSE);

	priv->textureWidth=cogl_texture_get_width(priv->texture);
	priv->textureHeight=cogl_texture_get_height(priv->texture);

	return(TRUE);
}

/* Draw the actor mixed with the blurred actor by strength */
static void _xfdashboard_blur_effect_paint_target(ClutterOffscreenEffect *inEffect)
{
	XfdashboardBlurEffect			*self;
	XfdashboardBlurEffectPrivate	*priv;
	CoglFramebuffer					*framebuffer;
	ClutterActor					*actor;
	gfloat							opacity;
	gfloat							brightness;
	guint8							value, alpha;
	gfloat							halfPixel[2];
	gfloat							finalColor[4];
	CoglColor						mix;
	gint							location;
	gint							i;

	g_return_if_fail(XFDASHBOARD_IS_BLUR_EFFECT(inEffect));

	self=XFDASHBOARD_BLUR_EFFECT(inEffect);
	priv=self->priv;

	if(!priv->texture) return;

	framebuffer=cogl_get_draw_framebuffer();

	/* Colors are premultiplied, so lower red, green and blue to dim */
	actor=clutter_actor_meta_get_actor(CLUTTER_ACTOR_META(self));
	opacity=clutter_actor_get_paint_opacity(actor)/255.0f;
	brightness=1.0f-(priv->dim*priv->strength);
	value=(guint8)(255.0f*opacity*brightness);
	alpha=(guint8)(255.0f*opacity);

	/* Blur in passes. If that is not possible draw the actor sharp. */
	if(!_xfdashboard_blur_effect_ensure_levels(self))
	{
		cogl_pipeline_set_color4ub(priv->plainPipeline, value, value, value, alpha);
		cogl_pipeline_set_layer_texture(priv->plainPipeline, 0, priv->texture);
		cogl_framebuffer_draw_textured_rectangle(framebuffer,
													priv->plainPipeline,
													0, 0, priv->textureWidth, priv->textureHeight,
													0, 0, 1, 1);
		return;
	}

	for(i=1; i<=priv->iterations; i++)
	{
		_xfdashboard_blur_effect_draw_pass(priv->levelFramebuffer[i],
											priv->downPipeline[i],
											i==1 ? priv->texture : priv->levelTexture[i-1],
											priv->levelWidth[i],
											priv->levelHeight[i],
											priv->offset);
	}

	for(i=priv->iterations; i>1; i--)
	{
		_xfdashboard_blur_effect_draw_pass(priv->upFramebuffer[i-1],
											priv->upPipeline[i-1],
											i==priv->iterations ? priv->levelTexture[i] : priv->upTexture[i],
											priv->levelWidth[i-1],
											priv->levelHeight[i-1],
											priv->offset);
	}

	/* Last pass up mixes the sharp actor (layer 0, dimmed by the primary
	 * color) and the blurred actor (layer 1, dimmed in its shader). Mixing
	 * in one step keeps the sharp actor from showing through where the
	 * blurred one is partly transparent.
	 */
	cogl_pipeline_set_color4ub(priv->finalPipeline, value, value, value, alpha);
	cogl_pipeline_set_layer_texture(priv->finalPipeline, 0, priv->texture);
	cogl_pipeline_set_layer_texture(priv->finalPipeline, 1, priv->iterations==1 ? priv->levelTexture[1] : priv->upTexture[1]);

	halfPixel[0]=(0.5f/priv->textureWidth)*priv->offset;
	halfPixel[1]=(0.5f/priv->textureHeight)*priv->offset;
	location=cogl_pipeline_get_uniform_location(priv->finalPipeline, "half_pixel");
	if(location>-1) cogl_pipeline_set_uniform_float(priv->finalPipeline, location, 2, 1, halfPixel);

	finalColor[0]=finalColor[1]=finalColor[2]=opacity*brightness;
	finalColor[3]=opacity;
	location=cogl_pipeline_get_uniform_location(priv->finalPipeline, "final_color");
	if(location>-1) cogl_pipeline_set_uniform_float(priv->finalPipeline, location, 4, 1, finalColor);

	cogl_color_init_from_4f(&mix, 0.0f, 0.0f, 0.0f, priv->strength);
	cogl_pipeline_set_layer_combine_constant(priv->finalPipeline, 1, &mix);

	cogl_framebuffer_draw_textured_rectangle(framebuffer,
												priv->finalPipeline,
												0, 0, priv->textureWidth, priv->textureHeight,
												0, 0, 1, 1);
}

/* IMPLEMENTATION: GObject */

/* Dispose this object */
static void _xfdashboard_blur_effect_dispose(GObject *inObject)
{
	XfdashboardBlurEffect			*self=XFDASHBOARD_BLUR_EFFECT(inObject);
	XfdashboardBlurEffectPrivate	*priv=self->priv;
	gint							i;

	/* Release allocated resources */
	_xfdashboard_blur_effect_free_levels(self);

	for(i=0; i<=MAX_ITERATIONS; i++)
	{
		if(priv->downPipeline[i])
		{
			cogl_object_unref(priv->downPipeline[i]);
			priv->downPipeline[i]=NULL;
		}

		if(priv->upPipeline[i])
		{
			cogl_object_unref(priv->upPipeline[i]);
			priv->upPipeline[i]=NULL;
		}
	}

	if(priv->plainPipeline)
	{
		cogl_object_unref(priv->plainPipeline);
		priv->plainPipeline=NULL;
	}

	if(priv->finalPipeline)
	{
		cogl_object_unref(priv->finalPipeline);
		priv->finalPipeline=NULL;
	}

	/* Call parent's class dispose method */
	G_OBJECT_CLASS(xfdashboard_blur_effect_parent_class)->dispose(inObject);
}

/* Set/get properties */
static void _xfdashboard_blur_effect_set_property(GObject *inObject,
													guint inPropID,
													const GValue *inValue,
													GParamSpec *inSpec)
{
	XfdashboardBlurEffect			*self=XFDASHBOARD_BLUR_EFFECT(inObject);

	switch(inPropID)
	{
		case PROP_RADIUS:
			xfdashboard_blur_effect_set_radius(self, g_value_get_float(inValue));
			break;

		case PROP_DIM:
			xfdashboard_blur_effect_set_dim(self, g_value_get_float(inValue));
			break;

		case PROP_STRENGTH:
			xfdashboard_blur_effect_set_strength(self, g_value_get_float(inValue));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID(inObject, inPropID, inSpec);
			break;
	}
}

static void _xfdashboard_blur_effect_get_property(GObject *inObject,
													guint inPropID,
													GValue *outValue,
													GParamSpec *inSpec)
{
	XfdashboardBlurEffect			*self=XFDASHBOARD_BLUR_EFFECT(inObject);
	XfdashboardBlurEffectPrivate	*priv=self->priv;

	switch(inPropID)
	{
		case PROP_RADIUS:
			g_value_set_float(outValue, priv->radius);
			break;

		case PROP_DIM:
			g_value_set_float(outValue, priv->dim);
			break;

		case PROP_STRENGTH:
			g_value_set_float(outValue, priv->strength);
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
static void xfdashboard_blur_effect_class_init(XfdashboardBlurEffectClass *klass)
{
	ClutterEffectClass				*effectClass=CLUTTER_EFFECT_CLASS(klass);
	ClutterOffscreenEffectClass		*offscreenEffectClass=CLUTTER_OFFSCREEN_EFFECT_CLASS(klass);
	GObjectClass					*gobjectClass=G_OBJECT_CLASS(klass);

	/* Override functions */
	gobjectClass->dispose=_xfdashboard_blur_effect_dispose;
	gobjectClass->set_property=_xfdashboard_blur_effect_set_property;
	gobjectClass->get_property=_xfdashboard_blur_effect_get_property;

	effectClass->pre_paint=_xfdashboard_blur_effect_pre_paint;

	offscreenEffectClass->paint_target=_xfdashboard_blur_effect_paint_target;

	/* Define properties */
	XfdashboardBlurEffectProperties[PROP_RADIUS]=
		g_param_spec_float("radius",
							"Radius",
							"Radius of the blur in pixels at full strength",
							0.0f, 64.0f,
							DEFAULT_RADIUS,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardBlurEffectProperties[PROP_DIM]=
		g_param_spec_float("dim",
							"Dim",
							"How much darker the actor gets at full strength, from 0.0 (not darker) to 1.0 (black)",
							0.0f, 1.0f,
							DEFAULT_DIM,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	XfdashboardBlurEffectProperties[PROP_STRENGTH]=
		g_param_spec_float("strength",
							"Strength",
							"Strength of blur and dim, from 0.0 (off) to 1.0 (full). Can be animated.",
							0.0f, 1.0f,
							1.0f,
							G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties(gobjectClass, PROP_LAST, XfdashboardBlurEffectProperties);
}

/* Object initialization
 * Create private structure and set up default values
 */
static void xfdashboard_blur_effect_init(XfdashboardBlurEffect *self)
{
	XfdashboardBlurEffectPrivate	*priv;
	gint							i;

	priv=self->priv=xfdashboard_blur_effect_get_instance_private(self);

	/* Set up default values */
	priv->radius=DEFAULT_RADIUS;
	priv->dim=DEFAULT_DIM;
	priv->strength=1.0f;
	priv->texture=NULL;
	priv->textureWidth=0;
	priv->textureHeight=0;

	/* Set up pipelines once and copy them for each instance */
	if(G_UNLIKELY(!_xfdashboard_blur_effect_base_plain_pipeline))
	{
		CoglContext					*context;

		context=clutter_backend_get_cogl_context(clutter_get_default_backend());

		_xfdashboard_blur_effect_base_down_pipeline=_xfdashboard_blur_effect_create_base_pipeline(context, _xfdashboard_blur_effect_glsl_down);
		_xfdashboard_blur_effect_base_up_pipeline=_xfdashboard_blur_effect_create_base_pipeline(context, _xfdashboard_blur_effect_glsl_up);
		_xfdashboard_blur_effect_base_plain_pipeline=_xfdashboard_blur_effect_create_base_pipeline(context, NULL);

		/* Passes into the textures of each level replace their content */
		cogl_pipeline_set_blend(_xfdashboard_blur_effect_base_down_pipeline, "RGBA = ADD(SRC_COLOR, 0)", NULL);

		/* Last pass up: layer 0 is the sharp actor, layer 1 the blurred one */
		{
			CoglSnippet				*snippet;
			gchar					*shader;

			_xfdashboard_blur_effect_base_final_pipeline=_xfdashboard_blur_effect_create_base_pipeline(context, NULL);
			cogl_pipeline_set_layer_null_texture(_xfdashboard_blur_effect_base_final_pipeline, 1, COGL_TEXTURE_TYPE_2D);
			cogl_pipeline_set_layer_wrap_mode(_xfdashboard_blur_effect_base_final_pipeline, 1, COGL_PIPELINE_WRAP_MODE_CLAMP_TO_EDGE);
			cogl_pipeline_set_layer_filters(_xfdashboard_blur_effect_base_final_pipeline, 1, COGL_PIPELINE_FILTER_LINEAR, COGL_PIPELINE_FILTER_LINEAR);

			shader=g_strconcat(_xfdashboard_blur_effect_glsl_up, "  cogl_texel*=final_color;\n", NULL);
			snippet=cogl_snippet_new(COGL_SNIPPET_HOOK_TEXTURE_LOOKUP,
										_xfdashboard_blur_effect_glsl_final_declarations,
										NULL);
			cogl_snippet_set_replace(snippet, shader);
			cogl_pipeline_add_layer_snippet(_xfdashboard_blur_effect_base_final_pipeline, 1, snippet);
			cogl_object_unref(snippet);
			g_free(shader);

			if(!cogl_pipeline_set_layer_combine(_xfdashboard_blur_effect_base_final_pipeline,
												1,
												"RGBA = INTERPOLATE(TEXTURE, PREVIOUS, CONSTANT[A])",
												NULL))
			{
				g_warning("Unable to set up mixing of blur effect");
			}
		}
	}

	for(i=0; i<=MAX_ITERATIONS; i++)
	{
		priv->levelTexture[i]=NULL;
		priv->levelFramebuffer[i]=NULL;
		priv->upTexture[i]=NULL;
		priv->upFramebuffer[i]=NULL;
		priv->levelWidth[i]=0;
		priv->levelHeight[i]=0;

		priv->downPipeline[i]=cogl_pipeline_copy(_xfdashboard_blur_effect_base_down_pipeline);

		priv->upPipeline[i]=cogl_pipeline_copy(_xfdashboard_blur_effect_base_up_pipeline);
		cogl_pipeline_set_blend(priv->upPipeline[i], "RGBA = ADD(SRC_COLOR, 0)", NULL);
	}
	priv->plainPipeline=cogl_pipeline_copy(_xfdashboard_blur_effect_base_plain_pipeline);
	priv->finalPipeline=cogl_pipeline_copy(_xfdashboard_blur_effect_base_final_pipeline);

	_xfdashboard_blur_effect_update_radius(self);
}

/* IMPLEMENTATION: Public API */

/* Create new effect */
ClutterEffect* xfdashboard_blur_effect_new(void)
{
	return(g_object_new(XFDASHBOARD_TYPE_BLUR_EFFECT, NULL));
}

/* Get/set radius */
gfloat xfdashboard_blur_effect_get_radius(XfdashboardBlurEffect *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_BLUR_EFFECT(self), 0.0f);

	return(self->priv->radius);
}

void xfdashboard_blur_effect_set_radius(XfdashboardBlurEffect *self, const gfloat inRadius)
{
	XfdashboardBlurEffectPrivate	*priv;

	g_return_if_fail(XFDASHBOARD_IS_BLUR_EFFECT(self));
	g_return_if_fail(inRadius>=0.0f);

	priv=self->priv;

	/* Set value if changed */
	if(priv->radius!=inRadius)
	{
		/* Set value */
		priv->radius=inRadius;
		_xfdashboard_blur_effect_update_radius(self);

		/* Invalidate effect to get it redrawn */
		clutter_effect_queue_repaint(CLUTTER_EFFECT(self));

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardBlurEffectProperties[PROP_RADIUS]);
	}
}

/* Get/set dim */
gfloat xfdashboard_blur_effect_get_dim(XfdashboardBlurEffect *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_BLUR_EFFECT(self), 0.0f);

	return(self->priv->dim);
}

void xfdashboard_blur_effect_set_dim(XfdashboardBlurEffect *self, const gfloat inDim)
{
	XfdashboardBlurEffectPrivate	*priv;

	g_return_if_fail(XFDASHBOARD_IS_BLUR_EFFECT(self));
	g_return_if_fail(inDim>=0.0f && inDim<=1.0f);

	priv=self->priv;

	/* Set value if changed */
	if(priv->dim!=inDim)
	{
		/* Set value */
		priv->dim=inDim;

		/* Invalidate effect to get it redrawn */
		clutter_effect_queue_repaint(CLUTTER_EFFECT(self));

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardBlurEffectProperties[PROP_DIM]);
	}
}

/* Get/set strength */
gfloat xfdashboard_blur_effect_get_strength(XfdashboardBlurEffect *self)
{
	g_return_val_if_fail(XFDASHBOARD_IS_BLUR_EFFECT(self), 0.0f);

	return(self->priv->strength);
}

void xfdashboard_blur_effect_set_strength(XfdashboardBlurEffect *self, const gfloat inStrength)
{
	XfdashboardBlurEffectPrivate	*priv;

	g_return_if_fail(XFDASHBOARD_IS_BLUR_EFFECT(self));

	priv=self->priv;

	/* Set value if changed */
	if(priv->strength!=inStrength)
	{
		/* Set value */
		priv->strength=CLAMP(inStrength, 0.0f, 1.0f);
		_xfdashboard_blur_effect_update_radius(self);

		/* Do not draw the actor offscreen when there is nothing to do */
		clutter_actor_meta_set_enabled(CLUTTER_ACTOR_META(self), priv->strength>0.0f);

		/* Invalidate effect to get it redrawn */
		clutter_effect_queue_repaint(CLUTTER_EFFECT(self));

		/* Notify about property change */
		g_object_notify_by_pspec(G_OBJECT(self), XfdashboardBlurEffectProperties[PROP_STRENGTH]);
	}
}
