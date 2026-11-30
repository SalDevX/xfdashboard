/*
 * main: Common functions, shared data and main entry point of application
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

#include <glib/gi18n-lib.h>
#include <gtk/gtk.h>
#include <clutter/clutter.h>
#ifdef CLUTTER_WINDOWING_X11
#include <clutter/x11/clutter-x11.h>
#endif
#include <xfconf/xfconf.h>
#include <libxfce4util/libxfce4util.h>
#include <libxfdashboard/core.h>
#include <libxfdashboard/window-tracker-backend.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#define WINDOWING_IS_X11() GDK_IS_X11_DISPLAY(gdk_display_get_default())
#else
#define WINDOWING_IS_X11() FALSE
#endif

#include "application.h"


/* IMPLEMENTATION: Private variables and methods */
#define DEFAULT_RESTART_WAIT_TIMEOUT		5000	/* Timeout in milliseconds */
#define DEFAULT_TOGGLE_TIMEOUT		3000	/* Timeout in milliseconds */

typedef struct _RestartData		RestartData;
struct _RestartData
{
	GMainLoop				*mainLoop;
	XfdashboardApplication	*application;
	gboolean				appHasQuitted;
};


/* Timeout to wait for application to disappear has been reached */
static gboolean _on_quit_timeout(gpointer inUserData)
{
	RestartData			*restartData;

	g_return_val_if_fail(inUserData, G_SOURCE_REMOVE);

	restartData=(RestartData*)inUserData;

	/* Enforce flag that application has been disappeared to be unset */
	restartData->appHasQuitted=FALSE;

	 /* Return from main loop */
	g_main_loop_quit(restartData->mainLoop);
	g_debug("Timeout for waiting the application has been reached!");

	/* Remove this source from main loop and prevent getting it called again */
	return(G_SOURCE_REMOVE);
}

/* Idle callback for quitting application has been called */
static gboolean _on_quit_idle(gpointer inUserData)
{
	/* Quit application */
	xfdashboard_application_quit_forced(NULL);

	/* Remove this source from main loop and prevent getting it called again */
	return(G_SOURCE_REMOVE);
}

/* Requested name appeared at DBUS */
static void _on_dbus_watcher_name_appeared(GDBusConnection *inConnection,
											const gchar *inName,
											const gchar *inOwner,
											gpointer inUserData)
{
	RestartData			*restartData;
	GSource				*quitIdleSource;

	g_return_if_fail(inUserData);

	restartData=(RestartData*)inUserData;

	/* Add an idle source to main loop to quit running application _after_
	 * the main loop is running and the DBUS watcher was set up.
	 */
	quitIdleSource=g_idle_source_new();
	g_source_set_callback(quitIdleSource, _on_quit_idle, NULL, NULL);
	g_source_attach(quitIdleSource, g_main_loop_get_context(restartData->mainLoop));
	g_source_unref(quitIdleSource);

	g_debug("Name %s appeared at DBUS and is owned by %s", inName, inOwner);
}

/* Requested name vanished from DBUS */
static void _on_dbus_watcher_name_vanished(GDBusConnection *inConnection,
											const gchar *inName,
											gpointer inUserData)
{
	RestartData			*restartData;

	g_return_if_fail(inUserData);

	restartData=(RestartData*)inUserData;

	/* Set flag that application disappeared */
	restartData->appHasQuitted=TRUE;

	/* Now the application is gone and we can safely restart application.
	 * So return from main loop now.
	 */
	g_main_loop_quit(restartData->mainLoop);

	g_debug("Name %s does not exist at DBUS or vanished", inName);
}

/* Quit running application and restart application */
static gboolean _restart(XfdashboardApplication *inApplication)
{
	GMainLoop			*mainLoop;
	guint				dbusWatcherID;
	GSource				*timeoutSource;
	RestartData			restartData;

	g_return_val_if_fail(XFDASHBOARD_IS_APPLICATION(inApplication), FALSE);

	/* Create main loop for watching DBUS for application to disappear */
	mainLoop=g_main_loop_new(NULL, FALSE);

	/* Set up user data for callbacks */
	restartData.mainLoop=mainLoop;
	restartData.application=inApplication;
	restartData.appHasQuitted=FALSE;

	/* Set up DBUS watcher to get noticed when application disappears
	 * which means it is safe to start a new instance. But if it takes
	 * too long assume that either application did not quit and is still
	 * running or we did get notified although we set up DBUS watcher
	 * before quitting application.
	 */
	dbusWatcherID=g_bus_watch_name(G_BUS_TYPE_SESSION,
									g_application_get_application_id(G_APPLICATION(inApplication)),
									G_BUS_NAME_WATCHER_FLAGS_NONE,
									_on_dbus_watcher_name_appeared,
									_on_dbus_watcher_name_vanished,
									&restartData,
									NULL);

	/* Add an idle source to main loop to quit running application _after_
	 * the main loop is running and the DBUS watcher was set up.
	 */
	timeoutSource=g_timeout_source_new(DEFAULT_RESTART_WAIT_TIMEOUT);
	g_source_set_callback(timeoutSource, _on_quit_timeout, &restartData, NULL);
	g_source_attach(timeoutSource, g_main_loop_get_context(mainLoop));
	g_source_unref(timeoutSource);

	/* Run main loop */
	g_debug("Starting main loop for waiting the application to quit");
	g_main_loop_run(mainLoop);
	g_debug("Returned from main loop for waiting the application to quit");

	/* Show warning if timeout had been reached */
	if(!restartData.appHasQuitted)
	{
		g_warning("Cannot restart application: Failed to quit running instance");
	}

	/* Destroy DBUS watcher */
	g_bus_unwatch_name(dbusWatcherID);

	/* Return TRUE if application was quitted successfully
	 * otherwise FALSE.
	 */
	return(restartData.appHasQuitted);
}

/* Try to toggle an already running instance without initializing GTK+ and
 * Clutter. Initializing them takes most of the time needed by "--toggle" but is
 * not needed just to forward the command-line to the primary instance.
 *
 * Returns TRUE if request was handled and stores the exit code at outStatus.
 * Returns FALSE if a normal start-up is needed, i.e. no instance is running.
 */
static gboolean _toggle_running_instance(int argc, char **argv, gint *outStatus)
{
	GDBusConnection		*connection;
	GVariantBuilder		arguments;
	GVariant			*result;
	GError				*error=NULL;
	gchar				*path;
	gchar				*iter;
	gboolean			handled=TRUE;

	/* Only handle a plain toggle request. Anything else needs full parsing. */
	if(argc!=2 ||
		(g_strcmp0(argv[1], "-t")!=0 && g_strcmp0(argv[1], "--toggle")!=0))
	{
		return(FALSE);
	}

#ifdef DEBUG
	/* A forced new instance must never talk to the running one */
	if(g_getenv("XFDASHBOARD_FORCE_NEW_INSTANCE")) return(FALSE);
#endif

	connection=g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if(!connection) return(FALSE);

	/* Build object path in the same way as GApplication does */
	path=g_strconcat("/", XFDASHBOARD_APP_ID, NULL);
	for(iter=path; *iter; iter++)
	{
		if(*iter=='.') *iter='/';
	}

	g_variant_builder_init(&arguments, G_VARIANT_TYPE("aay"));
	g_variant_builder_add(&arguments, "^ay", argv[0]);
	g_variant_builder_add(&arguments, "^ay", argv[1]);

	result=g_dbus_connection_call_sync(connection,
										XFDASHBOARD_APP_ID,
										path,
										"org.gtk.Application",
										"CommandLine",
										g_variant_new("(oaaya{sv})",
														"/org/gtk/Application/CommandLine",
														&arguments,
														NULL),
										G_VARIANT_TYPE("(i)"),
										G_DBUS_CALL_FLAGS_NO_AUTO_START,
										DEFAULT_TOGGLE_TIMEOUT,
										NULL,
										&error);
	if(result)
	{
		g_variant_get(result, "(i)", outStatus);
		g_variant_unref(result);
	}
		else if(g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN) ||
				g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER))
		{
			/* No instance is running so a normal start-up is needed */
			handled=FALSE;
		}
		else
		{
			/* The running instance may have received the request, e.g. on timeout.
			 * Do not send it again as this could toggle visibility twice.
			 */
			g_dbus_error_strip_remote_error(error);
			g_printerr("Failed to toggle running instance: %s\n", error->message);
			*outStatus=XFDASHBOARD_APPLICATION_ERROR_FAILED;
		}

	/* Release allocated resources */
	g_clear_error(&error);
	g_free(path);
	g_object_unref(connection);

	return(handled);
}

/* Main entry point */
int main(int argc, char **argv)
{
	XfdashboardApplication		*app=NULL;
	gint						status;
	const gchar					*backend;
	GError						*error=NULL;

	/* Toggle running instance early and fast if possible */
	if(_toggle_running_instance(argc, argv, &status)) return(status);

	/* Set up localization */
	xfce_textdomain(GETTEXT_PACKAGE, PACKAGE_LOCALE_DIR, "UTF-8");

	/* Initialize Xfconf */
	if(G_UNLIKELY(!xfconf_init(&error)))
	{
		if(G_LIKELY(error))
		{
			g_error("Failed to initialize xfconf: %s",
						error ? error->message : "Unknown error");
			if(error) g_error_free(error);
		}

		return(1);
	}

	/* Enforce X11 backend in Clutter if no specific backend was requested via
	 * the XFDASHBOARD_BACKEND environment variable. If this environment variable
	 * is set, enforce this backend.
	 *
	 * This function must be called before any API function call at libxfdashboard
	 * or other library API function like the one of Clutter, GTK+ etc.
	 */
	backend=g_getenv("XFDASHBOARD_BACKEND");
	if(backend)
	{
		xfdashboard_window_tracker_backend_set_backend(backend);
		g_debug("Setting backend to '%s'", backend);
	}
		else
		{
			clutter_set_windowing_backend("x11");
			g_debug("Enforcing X11 backend");
		}

#ifdef CLUTTER_WINDOWING_X11
	/* Tell clutter to try to initialize an RGBA visual if the X11 backend is
	 * used before fallback to default and use RGB visual without alpha channel.
	 */
	clutter_x11_set_use_argb_visual(TRUE);
#endif

	/* Initialize GTK+ and Clutter */
	gtk_init(&argc, &argv);
	if(!clutter_init(&argc, &argv))
	{
		g_error("Initializing clutter failed!");
		return(1);
	}

	if (!WINDOWING_IS_X11())
	{
		g_warning("Unsupported windowing environment, exiting");
		return(1);
	}

	/* Notify that application has started and main loop will be entered */
	gdk_notify_startup_complete();

	/* Start application as primary or remote instace */
	app=xfdashboard_application_new();
	if(!app)
	{
		g_warning("Failed to create application instance");
		return(XFDASHBOARD_APPLICATION_ERROR_FAILED);
	}

	status=g_application_run(G_APPLICATION(app), argc, argv);
	if(status==XFDASHBOARD_APPLICATION_ERROR_RESTART &&
		g_application_get_is_remote(G_APPLICATION(app)))
	{
		/* Wait for existing primary instance to quit */
		if(_restart(app))
		{
			g_debug("Reached clean state to restart application");

			/* Destroy remote instance application object for restart */
			g_object_unref(app);
			app=NULL;

			/* Create new application instance which should become
			 * the new primary instance.
			 */
			app=xfdashboard_application_new();
			if(!app)
			{
				g_warning("Failed to create application instance");
				return(XFDASHBOARD_APPLICATION_ERROR_FAILED);
			}

			g_debug("Starting new primary instance");
			status=g_application_run(G_APPLICATION(app), argc, argv);
		}
			else
			{
				g_warning("Could not restart application because existing instance seems still to be running.");
			}
	}

	/* Clean up, release allocated resources */
	g_object_unref(app);

	return(status);
}
