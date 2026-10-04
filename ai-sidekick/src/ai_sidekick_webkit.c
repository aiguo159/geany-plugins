/*
 *      ai_sidekick_webkit.c
 *
 *      Optional standalone loadable module for in-process WebKit preview.
 *      Can be loaded on-demand via g_module_open.
 */

#ifdef HAVE_CONFIG_H
	#include "config.h"
#endif

#include <gtk/gtk.h>
#include <gmodule.h>
#include <webkit2/webkit2.h>

G_MODULE_EXPORT GtkWidget *ai_sidekick_webkit_show_preview(GtkWindow *parent, const gchar *html_content, const gchar *title)
{
	GtkWidget *dialog = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(dialog), title ? title : "AI-Sidekick Rich Viewer");
	gtk_window_set_default_size(GTK_WINDOW(dialog), 860, 650);
	if (parent)
		gtk_window_set_transient_for(GTK_WINDOW(dialog), parent);

	GtkWidget *webview = webkit_web_view_new();
	webkit_web_view_load_html(WEBKIT_WEB_VIEW(webview), html_content ? html_content : "", NULL);

	GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_container_add(GTK_CONTAINER(scroll), webview);
	gtk_container_add(GTK_CONTAINER(dialog), scroll);

	gtk_widget_show_all(dialog);
	return dialog;
}
