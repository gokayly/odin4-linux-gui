#include "app_window.h"

#include <cstdlib>
#include <gtk/gtk.h>
#include <memory>

struct AppHolder {
    std::unique_ptr<OdinStudioWindow> win;
};

static void on_activate(GtkApplication* app, gpointer user_data) {
    auto* holder = static_cast<AppHolder*>(user_data);
    if (!holder->win) {
        holder->win = std::make_unique<OdinStudioWindow>(app);
        holder->win->show();
    } else {
        gtk_window_present(GTK_WINDOW(holder->win->widget()));
    }
}

int main(int argc, char** argv) {
    setenv("GTK_USE_PORTAL", "1", 1);

    AppHolder holder;
    GtkApplication* app = gtk_application_new("io.github.odin4studio.app", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), &holder);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    holder.win.reset();
    g_object_unref(app);
    return status;
}
