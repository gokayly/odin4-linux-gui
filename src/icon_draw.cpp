#include "icon_draw.h"
#include "logo_data.h"

GdkPixbuf* load_embedded_logo_pixbuf(int size_px) {
    GdkPixbufLoader* loader = gdk_pixbuf_loader_new_with_type("png", nullptr);
    if (!loader) return nullptr;
    if (!gdk_pixbuf_loader_write(loader, kOdinLogoPng, kOdinLogoPngSize, nullptr)) {
        g_object_unref(loader);
        return nullptr;
    }
    gdk_pixbuf_loader_close(loader, nullptr);

    GdkPixbuf* raw = gdk_pixbuf_loader_get_pixbuf(loader);
    GdkPixbuf* out = nullptr;
    if (raw) {
        if (size_px > 0 && (gdk_pixbuf_get_width(raw) != size_px || gdk_pixbuf_get_height(raw) != size_px)) {
            out = gdk_pixbuf_scale_simple(raw, size_px, size_px, GDK_INTERP_BILINEAR);
        } else {
            out = g_object_ref(raw);
        }
    }
    g_object_unref(loader);
    return out;
}

GtkWidget* create_brand_logo_widget(int size_px) {
    GdkPixbuf* pb = load_embedded_logo_pixbuf(size_px);
    GtkWidget* img = pb ? gtk_image_new_from_pixbuf(pb) : gtk_image_new();
    if (pb) g_object_unref(pb);
    gtk_widget_set_halign(img, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(img, GTK_ALIGN_CENTER);
    return img;
}
