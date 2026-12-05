#include "app_window.h"

#include "icon_draw.h"
#include "styles.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>

namespace fs = std::filesystem;

namespace {

OdinStudioWindow* g_active_window = nullptr;
std::mutex g_active_mutex;

void add_css(GtkWidget* w, const char* cls) {
    gtk_style_context_add_class(gtk_widget_get_style_context(w), cls);
}

void rem_css(GtkWidget* w, const char* cls) {
    gtk_style_context_remove_class(gtk_widget_get_style_context(w), cls);
}

std::string uri_to_local_path(const char* uri) {
    if (!uri || !uri[0]) return {};
    gchar* path = g_filename_from_uri(uri, nullptr, nullptr);
    if (!path) return {};
    std::string res(path);
    g_free(path);
    return res;
}

std::string short_stage_name(const std::string& phase, const std::string& item) {
    if (phase == "md5") return "MD5";
    if (phase == "validate") return "CHECK";
    if (phase == "flash" || phase == "entry") {
        std::string s = item;
        auto sp = s.find(' ');
        if (sp != std::string::npos) s = s.substr(0, sp);
        if (s.size() > 9) s = s.substr(0, 9);
        for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return s.empty() ? "FLASH" : s;
    }
    return "SETUP";
}

struct LogIdlePayload {
    std::shared_ptr<std::atomic<bool>> alive;
    OdinStudioWindow* win = nullptr;
    int level = 2;
    std::string msg;
};

struct ProgressIdlePayload {
    std::shared_ptr<std::atomic<bool>> alive;
    OdinStudioWindow* win = nullptr;
    std::string phase;
    std::string item;
    uint64_t current = 0;
    uint64_t total = 0;
};

}

OdinStudioWindow::OdinStudioWindow(GtkApplication* app) : app_(app) {
    const std::string log_path = get_default_log_path();
    setenv("ODIN4_LOG_FILE", log_path.c_str(), 1);

    {
        std::lock_guard<std::mutex> lock(g_active_mutex);
        g_active_window = this;
    }

    build_ui();
    apply_css();
    set_op_state(OpState::Ready);

    odin4_set_log_callback([](int level, const char* message) {
        std::lock_guard<std::mutex> lock(g_active_mutex);
        if (!g_active_window || !message) return;
        auto* p = new LogIdlePayload{g_active_window->alive_, g_active_window, level, message};
        g_idle_add(
            +[](gpointer data) -> gboolean {
                std::unique_ptr<LogIdlePayload> payload(static_cast<LogIdlePayload*>(data));
                if (!payload->alive->load()) return G_SOURCE_REMOVE;
                const char* tag = "info";
                if (payload->level == 0)
                    tag = "err";
                else if (payload->level == 1)
                    tag = "warn";
                else if (payload->msg.find("successful") != std::string::npos ||
                         payload->msg.find("completed successfully") != std::string::npos)
                    tag = "ok";
                payload->win->append_log(tag, payload->msg);
                return G_SOURCE_REMOVE;
            },
            p);
    });

    odin4_set_progress_callback([](const char* phase, const char* item, uint64_t cur, uint64_t tot) {
        std::lock_guard<std::mutex> lock(g_active_mutex);
        if (!g_active_window) return;
        auto* p = new ProgressIdlePayload{
            g_active_window->alive_, g_active_window, phase ? phase : "", item ? item : "", cur, tot};
        g_idle_add(
            +[](gpointer data) -> gboolean {
                std::unique_ptr<ProgressIdlePayload> payload(static_cast<ProgressIdlePayload*>(data));
                if (!payload->alive->load()) return G_SOURCE_REMOVE;
                auto* w = payload->win;
                double frac = 0.0;
                if (payload->phase == "md5") {
                    frac = (payload->total > 0)
                               ? static_cast<double>(payload->current) / static_cast<double>(payload->total)
                               : 0.0;
                } else if (payload->phase == "flash") {
                    if (payload->item != w->last_partition_item_) {
                        if (!w->last_partition_item_.empty()) {
                            w->completed_partition_bytes_ += w->last_partition_total_;
                        }
                        w->last_partition_item_ = payload->item;
                        w->last_partition_total_ = payload->total;
                    }
                    uint64_t overall = w->completed_partition_bytes_ + payload->current;
                    if (w->total_expected_bytes_ > 0 && overall <= w->total_expected_bytes_) {
                        frac = static_cast<double>(overall) / static_cast<double>(w->total_expected_bytes_);
                    } else if (payload->total > 0) {
                        frac = static_cast<double>(payload->current) / static_cast<double>(payload->total);
                    }
                } else {
                    int idx = w->active_port_slot_index();
                    frac = w->port_slots_[idx].progress;
                }
                w->set_progress(std::clamp(frac, 0.0, 1.0), short_stage_name(payload->phase, payload->item));
                return G_SOURCE_REMOVE;
            },
            p);
    });

    refresh_devices(true);
    poll_timer_id_ = g_timeout_add(2000, on_poll_devices_timer, this);
}

OdinStudioWindow::~OdinStudioWindow() {
    alive_->store(false);
    {
        std::lock_guard<std::mutex> lock(g_active_mutex);
        if (g_active_window == this) g_active_window = nullptr;
    }
    odin4_set_log_callback(nullptr);
    odin4_set_progress_callback(nullptr);

    if (poll_timer_id_) g_source_remove(poll_timer_id_);
    stop_elapsed_timer();
    if (worker_.joinable()) worker_.join();
    if (banner_logo_) g_object_unref(banner_logo_);
    if (css_provider_) g_object_unref(css_provider_);
}

void OdinStudioWindow::show() {
    gtk_widget_show_all(window_);
    for (auto& s : file_slots_) {
        if (s.summary.path.empty()) gtk_widget_hide(s.btn_clear);
    }
}

void OdinStudioWindow::select_tab(int tab_idx) {
    gtk_notebook_set_current_page(GTK_NOTEBOOK(notebook_), std::clamp(tab_idx, 0, 2));
}

void OdinStudioWindow::build_ui() {
    if (GtkSettings* settings = gtk_settings_get_default()) {
        g_object_set(settings, "gtk-application-prefer-dark-theme", FALSE, nullptr);
    }

    window_ = gtk_application_window_new(app_);

    std::string ver = odin4_get_version();
    auto dash = ver.find('-');
    if (dash != std::string::npos) ver = ver.substr(0, dash);
    version_short_ = ver;

    gtk_window_set_title(GTK_WINDOW(window_), ("Odin4 v" + ver).c_str());
    gtk_window_set_default_size(GTK_WINDOW(window_), 740, 545);
    gtk_widget_set_size_request(window_, 690, 505);
    gtk_window_set_position(GTK_WINDOW(window_), GTK_WIN_POS_CENTER);
    add_css(window_, "odin-root");

    if (GdkPixbuf* icon = load_embedded_logo_pixbuf(64)) {
        gtk_window_set_icon(GTK_WINDOW(window_), icon);
        g_object_unref(icon);
    }
    banner_logo_ = load_embedded_logo_pixbuf(48);

    g_signal_connect(window_, "delete-event", G_CALLBACK(on_delete_event), this);

    GtkWidget* body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(body), 10);
    gtk_container_add(GTK_CONTAINER(window_), body);

    gtk_box_pack_start(GTK_BOX(body), build_banner(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), build_port_matrix(), FALSE, FALSE, 0);

    GtkWidget* split = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_top(split, 2);
    gtk_box_pack_start(GTK_BOX(body), split, TRUE, TRUE, 0);

    GtkWidget* left = build_left_notebook();
    GtkWidget* right = build_right_panel();
    gtk_widget_set_size_request(left, 260, 320);
    gtk_widget_set_size_request(right, 430, -1);
    gtk_box_pack_start(GTK_BOX(split), left, FALSE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(split), right, TRUE, TRUE, 0);

    css_provider_ = gtk_css_provider_new();
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(), GTK_STYLE_PROVIDER(css_provider_), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

GtkWidget* OdinStudioWindow::build_banner() {
    GtkWidget* frame = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    add_css(frame, "banner-frame");

    GtkWidget* area = gtk_drawing_area_new();
    gtk_widget_set_size_request(area, -1, 60);
    gtk_box_pack_start(GTK_BOX(frame), area, TRUE, TRUE, 0);

    g_signal_connect(
        area, "draw", G_CALLBACK(+[](GtkWidget* widget, cairo_t* cr, gpointer data) -> gboolean {
            auto* self = static_cast<OdinStudioWindow*>(data);
            const double w = gtk_widget_get_allocated_width(widget);
            const double h = gtk_widget_get_allocated_height(widget);

            cairo_pattern_t* bg = cairo_pattern_create_linear(0, 0, w, 0);
            cairo_pattern_add_color_stop_rgb(bg, 0.00, 0.96, 0.98, 1.00);
            cairo_pattern_add_color_stop_rgb(bg, 0.45, 0.91, 0.96, 1.00);
            cairo_pattern_add_color_stop_rgb(bg, 0.78, 0.82, 0.91, 0.99);
            cairo_pattern_add_color_stop_rgb(bg, 1.00, 0.71, 0.85, 0.98);
            cairo_set_source(cr, bg);
            cairo_rectangle(cr, 0, 0, w, h);
            cairo_fill(cr);
            cairo_pattern_destroy(bg);

            cairo_save(cr);
            cairo_rectangle(cr, 0, 0, w, h);
            cairo_clip(cr);

            const double logo_cx = w - 42.0;
            const double logo_cy = h * 0.5;
            cairo_set_line_width(cr, 1.1);
            for (int i = 0; i < 4; ++i) {
                cairo_set_source_rgba(cr, 0.16, 0.48, 0.82, 0.14 - i * 0.025);
                cairo_arc(cr, logo_cx, logo_cy, 34.0 + i * 16.0, 0, 2.0 * M_PI);
                cairo_stroke(cr);
            }

            const double wave_x = std::clamp(w * 0.39, 220.0, 310.0);

            cairo_new_path(cr);
            cairo_move_to(cr, 0.0, 0.0);
            cairo_line_to(cr, wave_x + 22.0, 0.0);
            cairo_curve_to(cr, wave_x + 2.0, h * 0.32, wave_x - 8.0, h * 0.72, wave_x - 32.0, h);
            cairo_line_to(cr, 0.0, h);
            cairo_close_path(cr);

            cairo_pattern_t* accent = cairo_pattern_create_linear(0.0, 0.0, wave_x + 22.0, h);
            cairo_pattern_add_color_stop_rgb(accent, 0.0, 0.35, 0.70, 0.95);
            cairo_pattern_add_color_stop_rgb(accent, 1.0, 0.53, 0.83, 0.98);
            cairo_set_source(cr, accent);
            cairo_fill(cr);
            cairo_pattern_destroy(accent);

            cairo_new_path(cr);
            cairo_move_to(cr, 0.0, 0.0);
            cairo_line_to(cr, wave_x + 12.0, 0.0);
            cairo_curve_to(cr, wave_x - 8.0, h * 0.32, wave_x - 18.0, h * 0.72, wave_x - 42.0, h);
            cairo_line_to(cr, 0.0, h);
            cairo_close_path(cr);

            cairo_pattern_t* blu = cairo_pattern_create_linear(0.0, 0.0, wave_x, h);
            cairo_pattern_add_color_stop_rgb(blu, 0.0, 0.09, 0.30, 0.56);
            cairo_pattern_add_color_stop_rgb(blu, 0.55, 0.13, 0.42, 0.74);
            cairo_pattern_add_color_stop_rgb(blu, 1.0, 0.21, 0.53, 0.85);
            cairo_set_source(cr, blu);
            cairo_fill_preserve(cr);
            cairo_pattern_destroy(blu);

            cairo_save(cr);
            cairo_clip_preserve(cr);
            cairo_pattern_t* sheen = cairo_pattern_create_linear(0, 0, 0, h * 0.52);
            cairo_pattern_add_color_stop_rgba(sheen, 0.0, 1.0, 1.0, 1.0, 0.16);
            cairo_pattern_add_color_stop_rgba(sheen, 1.0, 1.0, 1.0, 1.0, 0.0);
            cairo_set_source(cr, sheen);
            cairo_rectangle(cr, 0, 0, wave_x + 16.0, h * 0.52);
            cairo_fill(cr);
            cairo_pattern_destroy(sheen);
            cairo_restore(cr);

            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.22);
            cairo_set_line_width(cr, 1.0);
            cairo_stroke(cr);

            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 22.0);
            cairo_set_source_rgba(cr, 0.03, 0.12, 0.24, 0.40);
            cairo_move_to(cr, 25.0, 31.0);
            cairo_show_text(cr, "Odin4");

            cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
            cairo_move_to(cr, 24.0, 30.0);
            cairo_show_text(cr, "Odin4");

            cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 10.5);
            cairo_set_source_rgba(cr, 0.90, 0.96, 1.0, 0.94);
            cairo_move_to(cr, 25.0, 45.0);
            cairo_show_text(cr, "By gokayly");

            if (self->banner_logo_) {
                const int lw = gdk_pixbuf_get_width(self->banner_logo_);
                const int lh = gdk_pixbuf_get_height(self->banner_logo_);
                const double lx = w - lw - 18.0;
                const double ly = (h - lh) * 0.5;

                cairo_save(cr);
                cairo_translate(cr, lx + lw * 0.5, ly + lh - 1.0);
                cairo_scale(cr, 1.0, 0.24);
                cairo_arc(cr, 0, 0, lw * 0.40, 0, 2.0 * M_PI);
                cairo_set_source_rgba(cr, 0.05, 0.22, 0.42, 0.22);
                cairo_fill(cr);
                cairo_restore(cr);

                gdk_cairo_set_source_pixbuf(cr, self->banner_logo_, lx, ly);
                cairo_paint(cr);
            }

            if (!self->version_short_.empty()) {
                std::string vs = "v" + self->version_short_;
                cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
                cairo_set_font_size(cr, 10.0);
                cairo_text_extents_t ext;
                cairo_text_extents(cr, vs.c_str(), &ext);
                cairo_set_source_rgba(cr, 0.10, 0.30, 0.52, 0.72);
                cairo_move_to(cr, w - 76.0 - ext.width, h - 10.0);
                cairo_show_text(cr, vs.c_str());
            }

            cairo_restore(cr);
            return FALSE;
        }),
        this);

    return frame;
}

GtkWidget* OdinStudioWindow::build_port_matrix() {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);

    GtkWidget* status_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_box_set_homogeneous(GTK_BOX(status_row), TRUE);

    GtkWidget* pbar_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_box_set_homogeneous(GTK_BOX(pbar_row), TRUE);

    GtkWidget* lbl_id = gtk_label_new("ID:COM");
    add_css(lbl_id, "id-label");
    gtk_label_set_xalign(GTK_LABEL(lbl_id), 0.0f);
    gtk_widget_set_margin_top(lbl_id, 4);

    GtkWidget* port_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_box_set_homogeneous(GTK_BOX(port_row), TRUE);

    for (int i = 0; i < kPortSlots; ++i) {
        auto& ps = port_slots_[i];

        ps.status_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        add_css(ps.status_box, "status-cell");

        ps.status_lbl = gtk_label_new("");
        add_css(ps.status_lbl, "status-cell-text");
        gtk_widget_set_vexpand(ps.status_lbl, TRUE);
        gtk_box_pack_start(GTK_BOX(ps.status_box), ps.status_lbl, TRUE, TRUE, 0);

        ps.status_sub = gtk_label_new("");
        add_css(ps.status_sub, "status-cell-sub");
        gtk_box_pack_start(GTK_BOX(ps.status_box), ps.status_sub, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(status_row), ps.status_box, TRUE, TRUE, 0);

        ps.pbar = gtk_drawing_area_new();
        gtk_widget_set_size_request(ps.pbar, 10, 14);
        g_signal_connect(
            ps.pbar, "draw", G_CALLBACK(+[](GtkWidget* widget, cairo_t* cr, gpointer data) -> gboolean {
                auto* slot = static_cast<PortSlotUi*>(data);
                const double w = gtk_widget_get_allocated_width(widget);
                const double h = gtk_widget_get_allocated_height(widget);

                cairo_set_source_rgb(cr, 0.89, 0.89, 0.89);
                cairo_rectangle(cr, 0, 0, w, h);
                cairo_fill(cr);

                cairo_set_line_width(cr, 1.0);
                cairo_set_source_rgb(cr, 0.64, 0.66, 0.68);
                cairo_move_to(cr, 0.5, h - 0.5);
                cairo_line_to(cr, 0.5, 0.5);
                cairo_line_to(cr, w - 0.5, 0.5);
                cairo_stroke(cr);

                cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
                cairo_move_to(cr, w - 0.5, 0.5);
                cairo_line_to(cr, w - 0.5, h - 0.5);
                cairo_line_to(cr, 0.5, h - 0.5);
                cairo_stroke(cr);

                if (slot->progress > 0.0001 && w > 2.0 && h > 2.0) {
                    const double fw = std::clamp(slot->progress, 0.0, 1.0) * (w - 2.0);
                    cairo_pattern_t* pat = cairo_pattern_create_linear(0, 1, 0, h - 1);
                    if (slot->progress_fail) {
                        cairo_pattern_add_color_stop_rgb(pat, 0.0, 0.93, 0.27, 0.27);
                        cairo_pattern_add_color_stop_rgb(pat, 1.0, 0.78, 0.14, 0.14);
                    } else {
                        cairo_pattern_add_color_stop_rgb(pat, 0.0, 0.22, 0.82, 0.36);
                        cairo_pattern_add_color_stop_rgb(pat, 0.5, 0.04, 0.70, 0.24);
                        cairo_pattern_add_color_stop_rgb(pat, 1.0, 0.02, 0.60, 0.20);
                    }
                    cairo_set_source(cr, pat);
                    cairo_rectangle(cr, 1.0, 1.0, fw, h - 2.0);
                    cairo_fill(cr);
                    cairo_pattern_destroy(pat);
                }
                return FALSE;
            }),
            &ps);
        gtk_box_pack_start(GTK_BOX(pbar_row), ps.pbar, TRUE, TRUE, 0);

        ps.port_btn = gtk_button_new_with_label("");
        add_css(ps.port_btn, "port-cell");
        gtk_widget_set_sensitive(ps.port_btn, FALSE);
        g_object_set_data(G_OBJECT(ps.port_btn), "port_idx", GINT_TO_POINTER(i));
        g_signal_connect(ps.port_btn, "clicked", G_CALLBACK(+[](GtkButton* b, gpointer d) {
                             auto* w = static_cast<OdinStudioWindow*>(d);
                             int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "port_idx"));
                             if (idx >= 0 && static_cast<size_t>(idx) < w->devices_.size()) {
                                 w->selected_device_path_ = w->devices_[idx].path;
                                 w->update_port_matrix();
                             }
                         }),
                         this);
        gtk_box_pack_start(GTK_BOX(port_row), ps.port_btn, TRUE, TRUE, 0);
    }

    gtk_box_pack_start(GTK_BOX(box), status_row, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), pbar_row, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), lbl_id, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), port_row, FALSE, FALSE, 0);
    return box;
}

GtkWidget* OdinStudioWindow::build_left_notebook() {
    notebook_ = gtk_notebook_new();
    gtk_notebook_set_show_border(GTK_NOTEBOOK(notebook_), FALSE);
    add_css(notebook_, "odin-tabs");

    gtk_notebook_append_page(GTK_NOTEBOOK(notebook_), build_log_tab(), gtk_label_new("Log"));
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook_), build_options_tab(), gtk_label_new("Options"));
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook_), build_pit_tab(), gtk_label_new("Pit"));

    return notebook_;
}

GtkWidget* OdinStudioWindow::build_log_tab() {
    GtkWidget* pad = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    add_css(pad, "log-pad");

    GtkWidget* sc = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sc), GTK_SHADOW_NONE);
    add_css(sc, "log-frame");

    log_view_ = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(log_view_), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(log_view_), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(log_view_), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(log_view_), 5);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(log_view_), 5);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(log_view_), 4);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(log_view_), 4);
    add_css(log_view_, "log-view");

    log_buf_ = gtk_text_view_get_buffer(GTK_TEXT_VIEW(log_view_));
    gtk_text_buffer_create_tag(log_buf_, "info", nullptr);
    gtk_text_buffer_create_tag(log_buf_, "ok", "foreground", "#00802B", "weight", PANGO_WEIGHT_BOLD, nullptr);
    gtk_text_buffer_create_tag(log_buf_, "warn", "foreground", "#B45309", nullptr);
    gtk_text_buffer_create_tag(log_buf_, "err", "foreground", "#CC0000", "weight", PANGO_WEIGHT_BOLD, nullptr);
    gtk_text_buffer_create_tag(log_buf_, "usb", "foreground", "#111111", nullptr);

    gtk_container_add(GTK_CONTAINER(sc), log_view_);
    gtk_box_pack_start(GTK_BOX(pad), sc, TRUE, TRUE, 0);
    return pad;
}

GtkWidget* OdinStudioWindow::build_options_tab() {
    GtkWidget* sc = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sc), GTK_SHADOW_NONE);
    add_css(sc, "options-scroll");

    GtkWidget* vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 9);

    auto make_chk = [&](const char* label, bool active) -> GtkWidget* {
        GtkWidget* c = gtk_check_button_new_with_label(label);
        add_css(c, "simple-chk");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c), active ? TRUE : FALSE);
        gtk_box_pack_start(GTK_BOX(vbox), c, FALSE, FALSE, 0);
        return c;
    };

    chk_reboot_ = make_chk("Auto Reboot", true);
    chk_dryrun_ = make_chk("Verify Only (Dry-Run)", false);
    chk_redownload_ = make_chk("Reboot to Download Mode", false);
    chk_bl_update_ = make_chk("Bootloader Update", false);
    chk_allow_unknown_ = make_chk("Allow Unknown Entries", false);
    chk_efs_clear_ = make_chk("Phone EFS Clear", false);
    chk_verbose_ = make_chk("Verbose Log", false);
    chk_debug_ = make_chk("Debug Log (USB Hexdump)", false);

    g_signal_connect(chk_reboot_, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer d) {
                         auto* w = static_cast<OdinStudioWindow*>(d);
                         if (gtk_toggle_button_get_active(b))
                             gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->chk_redownload_), FALSE);
                     }),
                     this);
    g_signal_connect(chk_redownload_, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer d) {
                         auto* w = static_cast<OdinStudioWindow*>(d);
                         if (gtk_toggle_button_get_active(b))
                             gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->chk_reboot_), FALSE);
                     }),
                     this);

    gtk_box_pack_start(GTK_BOX(vbox), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 4);

    GtkWidget* lbl_usb = gtk_label_new("USB Override (Optional):");
    add_css(lbl_usb, "muted-text");
    gtk_label_set_xalign(GTK_LABEL(lbl_usb), 0.0f);
    gtk_box_pack_start(GTK_BOX(vbox), lbl_usb, FALSE, FALSE, 0);

    GtkWidget* usb_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    ent_vid_ = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ent_vid_), "VID");
    gtk_entry_set_width_chars(GTK_ENTRY(ent_vid_), 6);
    add_css(ent_vid_, "opt-entry");

    ent_pid_ = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ent_pid_), "PID");
    gtk_entry_set_width_chars(GTK_ENTRY(ent_pid_), 6);
    add_css(ent_pid_, "opt-entry");

    ent_iface_ = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ent_iface_), "IF");
    gtk_entry_set_width_chars(GTK_ENTRY(ent_iface_), 3);
    add_css(ent_iface_, "opt-entry");

    gtk_box_pack_start(GTK_BOX(usb_row), ent_vid_, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(usb_row), ent_pid_, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(usb_row), ent_iface_, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), usb_row, FALSE, FALSE, 0);

    GtkWidget* ctrl_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_top(ctrl_row, 4);
    btn_quick_reboot_ = gtk_button_new_with_label("Reboot Device");
    add_css(btn_quick_reboot_, "mini-btn");
    g_signal_connect(btn_quick_reboot_, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         static_cast<OdinStudioWindow*>(d)->on_quick_device_control(false);
                     }),
                     this);
    gtk_box_pack_start(GTK_BOX(ctrl_row), btn_quick_reboot_, TRUE, TRUE, 0);

    btn_udev_ = gtk_button_new_with_label("USB Rules");
    add_css(btn_udev_, "mini-btn");
    g_signal_connect(btn_udev_, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         static_cast<OdinStudioWindow*>(d)->on_show_udev_dialog();
                     }),
                     this);
    gtk_box_pack_start(GTK_BOX(ctrl_row), btn_udev_, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), ctrl_row, FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(sc), vbox);
    return sc;
}

GtkWidget* OdinStudioWindow::build_pit_tab() {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);

    GtkWidget* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    btn_read_pit_ = gtk_button_new_with_label("Read PIT");
    add_css(btn_read_pit_, "mini-btn");
    g_signal_connect(btn_read_pit_, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         static_cast<OdinStudioWindow*>(d)->on_read_device_pit();
                     }),
                     this);
    gtk_box_pack_start(GTK_BOX(bar), btn_read_pit_, FALSE, FALSE, 0);

    btn_open_pit_ = gtk_button_new_with_label("Open .pit");
    add_css(btn_open_pit_, "mini-btn");
    g_signal_connect(btn_open_pit_, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         static_cast<OdinStudioWindow*>(d)->on_open_pit_file();
                     }),
                     this);
    gtk_box_pack_start(GTK_BOX(bar), btn_open_pit_, FALSE, FALSE, 0);

    GtkWidget* sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(bar), sp, TRUE, TRUE, 0);

    btn_export_pit_ = gtk_button_new_with_label("CSV");
    add_css(btn_export_pit_, "mini-btn");
    gtk_widget_set_sensitive(btn_export_pit_, FALSE);
    g_signal_connect(btn_export_pit_, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         static_cast<OdinStudioWindow*>(d)->on_export_pit_csv();
                     }),
                     this);
    gtk_box_pack_start(GTK_BOX(bar), btn_export_pit_, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);

    pit_store_ = gtk_list_store_new(4, G_TYPE_UINT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_UINT);
    pit_tree_ = gtk_tree_view_new_with_model(GTK_TREE_MODEL(pit_store_));
    add_css(pit_tree_, "pit-tree");

    const char* titles[4] = {"ID", "Partition", "Filename", "Blocks"};
    for (int i = 0; i < 4; ++i) {
        GtkCellRenderer* r = gtk_cell_renderer_text_new();
        if (i == 1 || i == 2) g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, nullptr);
        pit_cols_[i] = gtk_tree_view_column_new_with_attributes(titles[i], r, "text", i, nullptr);
        gtk_tree_view_column_set_resizable(pit_cols_[i], TRUE);
        if (i == 1 || i == 2) gtk_tree_view_column_set_expand(pit_cols_[i], TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(pit_tree_), pit_cols_[i]);
    }

    GtkWidget* sc = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sc), GTK_SHADOW_NONE);
    add_css(sc, "pit-frame");
    gtk_container_add(GTK_CONTAINER(sc), pit_tree_);
    gtk_box_pack_start(GTK_BOX(box), sc, TRUE, TRUE, 0);

    return box;
}

GtkWidget* OdinStudioWindow::build_right_panel() {
    files_panel_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);

    static GtkTargetEntry targets[] = {{const_cast<char*>("text/uri-list"), 0, 0}};
    gtk_drag_dest_set(files_panel_, GTK_DEST_DEFAULT_ALL, targets, 1, GDK_ACTION_COPY);
    g_object_set_data(G_OBJECT(files_panel_), "drop_slot", GINT_TO_POINTER(-1));
    g_signal_connect(files_panel_, "drag-data-received", G_CALLBACK(on_drag_data_received), this);

    GtkWidget* tips = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    add_css(tips, "tips-box");

    GtkWidget* lbl_t = gtk_label_new("Tips - How to download HOME binary");
    add_css(lbl_t, "tips-title");
    gtk_label_set_xalign(GTK_LABEL(lbl_t), 0.0f);
    gtk_box_pack_start(GTK_BOX(tips), lbl_t, FALSE, FALSE, 0);

    GtkWidget* lbl_1 = gtk_label_new("    Single binary : Select archive (.tar / .tar.md5) in AP");
    add_css(lbl_1, "tips-body");
    gtk_label_set_xalign(GTK_LABEL(lbl_1), 0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(lbl_1), TRUE);
    gtk_box_pack_start(GTK_BOX(tips), lbl_1, FALSE, FALSE, 0);

    GtkWidget* lbl_2 = gtk_label_new("    Full firmware : Download BL + AP + CP + HOME_CSC");
    add_css(lbl_2, "tips-body");
    gtk_label_set_xalign(GTK_LABEL(lbl_2), 0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(lbl_2), TRUE);
    gtk_box_pack_start(GTK_BOX(tips), lbl_2, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(files_panel_), tips, FALSE, FALSE, 0);

    const struct {
        SlotKind kind;
        const char* code;
    } defs[5] = {
        {SlotKind::BL, "BL"},
        {SlotKind::AP, "AP"},
        {SlotKind::CP, "CP"},
        {SlotKind::CSC, "CSC"},
        {SlotKind::UMS, "USERDATA"},
    };

    GtkWidget* rows_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
    gtk_widget_set_margin_top(rows_box, 4);
    gtk_widget_set_valign(rows_box, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(files_panel_), rows_box, TRUE, TRUE, 0);

    for (int i = 0; i < 5; ++i) {
        auto& s = file_slots_[i];
        s.kind = defs[i].kind;
        s.code = defs[i].code;

        s.row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
        gtk_drag_dest_set(s.row, GTK_DEST_DEFAULT_ALL, targets, 1, GDK_ACTION_COPY);
        g_object_set_data(G_OBJECT(s.row), "drop_slot", GINT_TO_POINTER(i));
        g_signal_connect(s.row, "drag-data-received", G_CALLBACK(on_drag_data_received), this);

        s.check = gtk_check_button_new();
        add_css(s.check, "simple-chk");
        gtk_widget_set_sensitive(s.check, FALSE);
        g_signal_connect(s.check, "toggled", G_CALLBACK(+[](GtkToggleButton*, gpointer d) {
                             static_cast<OdinStudioWindow*>(d)->update_action_sensitivity();
                         }),
                         this);
        gtk_box_pack_start(GTK_BOX(s.row), s.check, FALSE, FALSE, 0);

        s.btn_browse = gtk_button_new_with_label(s.code);
        add_css(s.btn_browse, "slot-btn");
        g_object_set_data(G_OBJECT(s.btn_browse), "slot_idx", GINT_TO_POINTER(i));
        g_signal_connect(s.btn_browse, "clicked", G_CALLBACK(+[](GtkButton* b, gpointer d) {
                             int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "slot_idx"));
                             static_cast<OdinStudioWindow*>(d)->on_browse_slot(idx);
                         }),
                         this);
        gtk_box_pack_start(GTK_BOX(s.row), s.btn_browse, FALSE, FALSE, 0);

        s.entry = gtk_entry_new();
        gtk_editable_set_editable(GTK_EDITABLE(s.entry), FALSE);
        add_css(s.entry, "slot-entry");
        gtk_box_pack_start(GTK_BOX(s.row), s.entry, TRUE, TRUE, 0);

        s.btn_clear = gtk_button_new_with_label("×");
        add_css(s.btn_clear, "mini-btn");
        g_object_set_data(G_OBJECT(s.btn_clear), "slot_idx", GINT_TO_POINTER(i));
        g_signal_connect(s.btn_clear, "clicked", G_CALLBACK(+[](GtkButton* b, gpointer d) {
                             int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "slot_idx"));
                             static_cast<OdinStudioWindow*>(d)->clear_slot(idx);
                         }),
                         this);
        gtk_box_pack_start(GTK_BOX(s.row), s.btn_clear, FALSE, FALSE, 0);

        gtk_box_pack_start(GTK_BOX(rows_box), s.row, FALSE, FALSE, 0);
    }

    GtkWidget* act_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget* sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(act_row), sp, TRUE, TRUE, 0);

    btn_start_ = gtk_button_new_with_label("Start");
    add_css(btn_start_, "act-start");
    g_signal_connect(btn_start_, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         static_cast<OdinStudioWindow*>(d)->on_start_clicked(false);
                     }),
                     this);
    gtk_box_pack_start(GTK_BOX(act_row), btn_start_, FALSE, FALSE, 0);

    btn_reset_ = gtk_button_new_with_label("Reset");
    add_css(btn_reset_, "act-btn");
    g_signal_connect(btn_reset_, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         static_cast<OdinStudioWindow*>(d)->on_reset_clicked();
                     }),
                     this);
    gtk_box_pack_start(GTK_BOX(act_row), btn_reset_, FALSE, FALSE, 0);

    btn_exit_ = gtk_button_new_with_label("Exit");
    add_css(btn_exit_, "act-btn");
    g_signal_connect(btn_exit_, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         auto* w = static_cast<OdinStudioWindow*>(d);
                         if (!on_delete_event(w->window_, nullptr, w)) {
                             gtk_window_close(GTK_WINDOW(w->window_));
                         }
                     }),
                     this);
    gtk_box_pack_start(GTK_BOX(act_row), btn_exit_, FALSE, FALSE, 0);

    gtk_box_pack_end(GTK_BOX(files_panel_), act_row, FALSE, FALSE, 2);
    gtk_box_pack_end(GTK_BOX(files_panel_), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 4);
    return files_panel_;
}

void OdinStudioWindow::apply_css() {
    GError* err = nullptr;
    gtk_css_provider_load_from_data(css_provider_, get_odin_light_css(), -1, &err);
    if (err) {
        g_warning("CSS error: %s", err->message);
        g_error_free(err);
    }
}

int OdinStudioWindow::active_port_slot_index() const {
    for (size_t i = 0; i < devices_.size() && i < static_cast<size_t>(kPortSlots); ++i) {
        if (devices_[i].path == selected_device_path_) return static_cast<int>(i);
    }
    return 0;
}

void OdinStudioWindow::refresh_devices(bool log_changes) {
    if (busy_.load()) return;

    OdinConfig cfg;
    uint16_t v = 0, p = 0;
    if (parse_hex_u16_str(gtk_entry_get_text(GTK_ENTRY(ent_vid_)), v)) {
        cfg.has_vid = true;
        cfg.vid = v;
    }
    if (parse_hex_u16_str(gtk_entry_get_text(GTK_ENTRY(ent_pid_)), p)) {
        cfg.has_pid = true;
        cfg.pid = p;
    }
    std::string if_txt = gtk_entry_get_text(GTK_ENTRY(ent_iface_));
    if (!if_txt.empty()) {
        try {
            int n = std::stoi(if_txt);
            if (n >= 0 && n <= 255) {
                cfg.has_usb_interface = true;
                cfg.usb_interface = n;
            }
        } catch (...) {}
    }

    auto fresh = list_devices_detailed(cfg);

    if (log_changes || fresh.size() != devices_.size()) {
        for (const auto& d : fresh) {
            bool existed = std::any_of(devices_.begin(), devices_.end(),
                                       [&](const DeviceInfo& old) { return old.path == d.path; });
            if (!existed) {
                append_log("usb", std::format("<ID:0/{:03d}> Added!!", d.address));
            }
        }
        for (const auto& old : devices_) {
            bool still = std::any_of(fresh.begin(), fresh.end(),
                                     [&](const DeviceInfo& cur) { return cur.path == old.path; });
            if (!still) {
                append_log("warn", std::format("<ID:0/{:03d}> Removed!!", old.address));
            }
        }
    }

    devices_ = std::move(fresh);

    bool found = false;
    for (const auto& d : devices_) {
        if (d.path == selected_device_path_) {
            found = true;
            break;
        }
    }
    if (!found) {
        selected_device_path_ = devices_.empty() ? "" : devices_.front().path;
    }

    update_port_matrix();
    update_action_sensitivity();
}

void OdinStudioWindow::update_port_matrix() {
    for (int i = 0; i < kPortSlots; ++i) {
        auto& ps = port_slots_[i];
        rem_css(ps.port_btn, "connected");
        rem_css(ps.port_btn, "selected");
        rem_css(ps.port_btn, "no-perm");

        if (static_cast<size_t>(i) < devices_.size()) {
            const auto& d = devices_[i];
            std::string lbl = std::format("{}:[USB{}]", i, d.address);
            gtk_button_set_label(GTK_BUTTON(ps.port_btn), lbl.c_str());
            gtk_widget_set_tooltip_text(ps.port_btn, (d.product + " (" + d.path + ")").c_str());
            gtk_widget_set_sensitive(ps.port_btn, TRUE);
            add_css(ps.port_btn, "connected");
            if (d.path == selected_device_path_) add_css(ps.port_btn, "selected");
            if (!d.can_access) add_css(ps.port_btn, "no-perm");
        } else {
            gtk_button_set_label(GTK_BUTTON(ps.port_btn), "");
            gtk_widget_set_tooltip_text(ps.port_btn, nullptr);
            gtk_widget_set_sensitive(ps.port_btn, FALSE);
        }
    }
}

void OdinStudioWindow::set_op_state(OpState st, const std::string& short_label) {
    op_state_ = st;
    if (!short_label.empty()) active_stage_label_ = short_label;

    const int active = active_port_slot_index();
    for (int i = 0; i < kPortSlots; ++i) {
        auto& ps = port_slots_[i];
        rem_css(ps.status_box, "active");
        rem_css(ps.status_box, "pass");
        rem_css(ps.status_box, "fail");
        ps.progress_fail = false;

        if (i != active || st == OpState::Ready) {
            gtk_label_set_text(GTK_LABEL(ps.status_lbl), "");
            gtk_label_set_text(GTK_LABEL(ps.status_sub), "");
            if (st == OpState::Ready) {
                ps.progress = 0.0;
            }
            gtk_widget_queue_draw(ps.pbar);
            continue;
        }

        if (st == OpState::Active) {
            add_css(ps.status_box, "active");
            gtk_label_set_text(GTK_LABEL(ps.status_lbl),
                               active_stage_label_.empty() ? "SETUP" : active_stage_label_.c_str());
            gtk_label_set_text(GTK_LABEL(ps.status_sub), elapsed_text_.c_str());
        } else if (st == OpState::Pass) {
            add_css(ps.status_box, "pass");
            gtk_label_set_text(GTK_LABEL(ps.status_lbl), "PASS!");
            gtk_label_set_text(GTK_LABEL(ps.status_sub), elapsed_text_.c_str());
        } else if (st == OpState::Fail) {
            add_css(ps.status_box, "fail");
            ps.progress_fail = true;
            gtk_label_set_text(GTK_LABEL(ps.status_lbl), "FAIL!");
            gtk_label_set_text(GTK_LABEL(ps.status_sub), elapsed_text_.c_str());
        }
        gtk_widget_queue_draw(ps.pbar);
    }
}

void OdinStudioWindow::set_progress(double fraction, const std::string& short_stage) {
    int idx = active_port_slot_index();
    double clamped = std::clamp(fraction, 0.0, 1.0);
    port_slots_[idx].progress = clamped;
    gtk_widget_queue_draw(port_slots_[idx].pbar);

    if (!short_stage.empty()) {
        active_stage_label_ = short_stage;
        if (op_state_ == OpState::Active) {
            gtk_label_set_text(GTK_LABEL(port_slots_[idx].status_lbl), short_stage.c_str());
        }
    }
}

void OdinStudioWindow::append_log(const std::string& tag, const std::string& msg) {
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(log_buf_, &end);
    std::string line = msg + "\n";
    gtk_text_buffer_insert_with_tags_by_name(log_buf_, &end, line.c_str(), -1, tag.c_str(), nullptr);

    GtkTextMark* mark = gtk_text_buffer_create_mark(log_buf_, nullptr, &end, FALSE);
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(log_view_), mark, 0.0, TRUE, 0.0, 1.0);
    gtk_text_buffer_delete_mark(log_buf_, mark);
}

void OdinStudioWindow::update_file_slot_ui(int idx) {
    if (idx < 0 || idx >= 5) return;
    auto& s = file_slots_[idx];
    if (s.summary.path.empty()) {
        gtk_entry_set_text(GTK_ENTRY(s.entry), "");
        gtk_widget_set_tooltip_text(s.entry, nullptr);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(s.check), FALSE);
        gtk_widget_set_sensitive(s.check, FALSE);
        rem_css(s.btn_browse, "loaded");
        rem_css(s.entry, "has-file");
        gtk_widget_hide(s.btn_clear);
    } else {
        gtk_entry_set_text(GTK_ENTRY(s.entry), s.summary.path.c_str());
        std::string tip = std::format("{}\n{} • {} entries", s.summary.path,
                                      format_bytes(s.summary.file_size), s.summary.entries.size());
        gtk_widget_set_tooltip_text(s.entry, tip.c_str());
        gtk_widget_set_sensitive(s.check, TRUE);
        add_css(s.btn_browse, "loaded");
        add_css(s.entry, "has-file");
        gtk_widget_show(s.btn_clear);
    }
}

void OdinStudioWindow::update_action_sensitivity() {
    const bool is_busy = busy_.load();
    bool has_file = false;
    for (const auto& s : file_slots_) {
        if (!s.summary.path.empty() && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s.check))) {
            has_file = true;
            break;
        }
    }

    gtk_widget_set_sensitive(btn_start_, !is_busy && has_file);
    gtk_widget_set_sensitive(btn_reset_, !is_busy);
    gtk_widget_set_sensitive(btn_read_pit_, !is_busy);
    gtk_widget_set_sensitive(btn_open_pit_, !is_busy);
    gtk_widget_set_sensitive(btn_quick_reboot_, !is_busy);

    for (auto& s : file_slots_) {
        gtk_widget_set_sensitive(s.btn_browse, !is_busy);
        gtk_widget_set_sensitive(s.btn_clear, !is_busy);
        if (!s.summary.path.empty()) gtk_widget_set_sensitive(s.check, !is_busy);
    }
}

void OdinStudioWindow::on_browse_slot(int idx) {
    GtkFileChooserNative* dlg = gtk_file_chooser_native_new(
        "Select Firmware File", GTK_WINDOW(window_), GTK_FILE_CHOOSER_ACTION_OPEN, "Open", "Cancel");

    GtkFileFilter* flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, "Samsung Firmware (*.tar, *.tar.md5, *.md5, *.img, *.bin, *.lz4)");
    gtk_file_filter_add_pattern(flt, "*.tar");
    gtk_file_filter_add_pattern(flt, "*.tar.md5");
    gtk_file_filter_add_pattern(flt, "*.md5");
    gtk_file_filter_add_pattern(flt, "*.img");
    gtk_file_filter_add_pattern(flt, "*.bin");
    gtk_file_filter_add_pattern(flt, "*.lz4");
    gtk_file_filter_add_pattern(flt, "*.TAR");
    gtk_file_filter_add_pattern(flt, "*.TAR.MD5");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), flt);

    GtkFileFilter* all = gtk_file_filter_new();
    gtk_file_filter_set_name(all, "All Files (*)");
    gtk_file_filter_add_pattern(all, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), all);

    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char* fname = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (fname) {
            assign_file_to_slot(idx, fname);
            g_free(fname);
        }
    }
    g_object_unref(dlg);
}

void OdinStudioWindow::assign_file_to_slot(int idx, const std::string& path) {
    if (idx < 0 || idx >= 5 || path.empty()) return;
    ArchiveSummary sum = inspect_archive(path);
    if (!sum.valid) {
        append_log("err", std::format("<OSM> Failed to open {}: {}", path, sum.error));
        return;
    }
    file_slots_[idx].summary = std::move(sum);
    gtk_widget_set_sensitive(file_slots_[idx].check, TRUE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(file_slots_[idx].check), TRUE);
    update_file_slot_ui(idx);
    update_action_sensitivity();
    append_log("info", std::format("<OSM> Enter CS for MD5.."));
    append_log("info", std::format("<OSM> {} is valid.", file_slots_[idx].summary.filename));
}

void OdinStudioWindow::clear_slot(int idx) {
    if (idx < 0 || idx >= 5) return;
    file_slots_[idx].summary = ArchiveSummary{};
    update_file_slot_ui(idx);
    update_action_sensitivity();
}

void OdinStudioWindow::on_drop_uris(const std::vector<std::string>& paths, int target_slot) {
    if (busy_.load() || paths.empty()) return;
    if (target_slot >= 0 && target_slot < 5 && paths.size() == 1) {
        assign_file_to_slot(target_slot, paths.front());
        return;
    }
    for (const auto& p : paths) {
        std::string low = p;
        std::transform(low.begin(), low.end(), low.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (low.ends_with(".pit")) {
            std::vector<PitRow> rows;
            std::string err;
            if (parse_pit_file(p, rows, err)) {
                pit_rows_ = std::move(rows);
                rebuild_pit_table();
                select_tab(2);
                append_log("ok", std::format("<PIT> Loaded {} ({} entries)", fs::path(p).filename().string(),
                                             pit_rows_.size()));
            } else {
                append_log("err", "<PIT> " + err);
            }
            continue;
        }
        SlotKind k = smart_detect_slot(p);
        if (k != SlotKind::Unknown) {
            assign_file_to_slot(static_cast<int>(k), p);
        } else {
            assign_file_to_slot(target_slot >= 0 ? target_slot : 1, p);
        }
    }
}

void OdinStudioWindow::on_drag_data_received(GtkWidget* widget, GdkDragContext* ctx, gint, gint,
                                             GtkSelectionData* sel, guint, guint time, gpointer data) {
    auto* w = static_cast<OdinStudioWindow*>(data);
    int slot = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "drop_slot"));
    gchar** uris = gtk_selection_data_get_uris(sel);
    std::vector<std::string> paths;
    if (uris) {
        for (int i = 0; uris[i] != nullptr; ++i) {
            std::string p = uri_to_local_path(uris[i]);
            if (!p.empty()) paths.push_back(std::move(p));
        }
        g_strfreev(uris);
    }
    if (!paths.empty()) w->on_drop_uris(paths, slot);
    gtk_drag_finish(ctx, !paths.empty(), FALSE, time);
}

bool OdinStudioWindow::build_odin_config(OdinConfig& cfg, bool force_dry_run, bool require_files) {
    cfg = OdinConfig{};

    auto take = [&](int i, std::string& dst) {
        if (!file_slots_[i].summary.path.empty() &&
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(file_slots_[i].check))) {
            dst = file_slots_[i].summary.path;
        }
    };
    take(0, cfg.bootloader);
    take(1, cfg.ap);
    take(2, cfg.cp);
    take(3, cfg.csc);
    take(4, cfg.ums);

    if (require_files && cfg.bootloader.empty() && cfg.ap.empty() && cfg.cp.empty() && cfg.csc.empty() &&
        cfg.ums.empty()) {
        GtkWidget* md = gtk_message_dialog_new(GTK_WINDOW(window_), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                                               GTK_BUTTONS_OK,
                                               "Please select at least one firmware file (BL, AP, CP, CSC, or USERDATA).");
        gtk_dialog_run(GTK_DIALOG(md));
        gtk_widget_destroy(md);
        return false;
    }

    if (selected_device_path_.empty()) refresh_devices(false);
    if (selected_device_path_.empty()) {
        GtkWidget* md = gtk_message_dialog_new(GTK_WINDOW(window_), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                                               GTK_BUTTONS_OK,
                                               "No Samsung device detected in Download Mode.");
        gtk_dialog_run(GTK_DIALOG(md));
        gtk_widget_destroy(md);
        return false;
    }
    cfg.device_path = selected_device_path_;

    cfg.dry_run = force_dry_run || gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk_dryrun_));
    cfg.reboot = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk_reboot_));
    cfg.redownload = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk_redownload_));
    cfg.boot_update = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk_bl_update_));
    cfg.allow_unknown = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk_allow_unknown_));
    cfg.efs_clear = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk_efs_clear_));
    cfg.debug = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk_debug_));
    cfg.verbose = cfg.debug || gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chk_verbose_));

    uint16_t v = 0, p = 0;
    if (parse_hex_u16_str(gtk_entry_get_text(GTK_ENTRY(ent_vid_)), v)) {
        cfg.has_vid = true;
        cfg.vid = v;
    }
    if (parse_hex_u16_str(gtk_entry_get_text(GTK_ENTRY(ent_pid_)), p)) {
        cfg.has_pid = true;
        cfg.pid = p;
    }
    std::string if_txt = gtk_entry_get_text(GTK_ENTRY(ent_iface_));
    if (!if_txt.empty()) {
        try {
            int n = std::stoi(if_txt);
            if (n >= 0 && n <= 255) {
                cfg.has_usb_interface = true;
                cfg.usb_interface = n;
            }
        } catch (...) {}
    }
    return true;
}

bool OdinStudioWindow::confirm_real_flash(const OdinConfig& cfg) {
    std::ostringstream body;
    body << "Selected files will be flashed to the connected device. Do not disconnect USB during flashing.\n\n"
         << "Device: " << cfg.device_path << "\n";
    if (!cfg.bootloader.empty()) body << "  BL:       " << fs::path(cfg.bootloader).filename().string() << "\n";
    if (!cfg.ap.empty()) body << "  AP:       " << fs::path(cfg.ap).filename().string() << "\n";
    if (!cfg.cp.empty()) body << "  CP:       " << fs::path(cfg.cp).filename().string() << "\n";
    if (!cfg.csc.empty()) body << "  CSC:      " << fs::path(cfg.csc).filename().string() << "\n";
    if (!cfg.ums.empty()) body << "  USERDATA: " << fs::path(cfg.ums).filename().string() << "\n";
    if (!cfg.csc.empty() && file_slots_[3].summary.is_wipe_csc)
        body << "\nNOTE: Standard CSC selected (not HOME_CSC) — user data may be wiped.\n";
    if (cfg.efs_clear)
        body << "\nWARNING: Phone EFS Clear is enabled — this may erase IMEI/calibration data!\n";

    GtkWidget* dlg = gtk_message_dialog_new(
        GTK_WINDOW(window_), GTK_DIALOG_MODAL,
        cfg.efs_clear ? GTK_MESSAGE_WARNING : GTK_MESSAGE_QUESTION,
        GTK_BUTTONS_NONE, "Confirm Flash");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dlg), "%s", body.str().c_str());
    gtk_dialog_add_button(GTK_DIALOG(dlg), "Cancel", GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(dlg), "Start", GTK_RESPONSE_ACCEPT);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_CANCEL);
    int r = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    return r == GTK_RESPONSE_ACCEPT;
}

void OdinStudioWindow::stop_worker_if_finished() {
    if (worker_.joinable()) worker_.join();
}

void OdinStudioWindow::start_elapsed_timer() {
    stop_elapsed_timer();
    op_start_time_ = std::chrono::steady_clock::now();
    elapsed_text_ = "00:00";
    elapsed_timer_id_ = g_timeout_add(250, on_elapsed_timer, this);
}

void OdinStudioWindow::stop_elapsed_timer() {
    if (elapsed_timer_id_) {
        g_source_remove(elapsed_timer_id_);
        elapsed_timer_id_ = 0;
    }
}

gboolean OdinStudioWindow::on_elapsed_timer(gpointer data) {
    auto* w = static_cast<OdinStudioWindow*>(data);
    auto secs = std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::steady_clock::now() - w->op_start_time_)
                    .count();
    w->elapsed_text_ = std::format("{:02d}:{:02d}", secs / 60, secs % 60);
    int idx = w->active_port_slot_index();
    gtk_label_set_text(GTK_LABEL(w->port_slots_[idx].status_sub), w->elapsed_text_.c_str());
    return G_SOURCE_CONTINUE;
}

void OdinStudioWindow::on_start_clicked(bool force_dry_run) {
    if (busy_.load()) return;

    OdinConfig cfg;
    if (!build_odin_config(cfg, force_dry_run, true)) return;
    if (!cfg.dry_run && !confirm_real_flash(cfg)) return;

    stop_worker_if_finished();
    busy_.store(true);
    select_tab(0);

    total_expected_bytes_ = 0;
    completed_partition_bytes_ = 0;
    last_partition_total_ = 0;
    last_partition_item_.clear();
    for (const auto& s : file_slots_) {
        if (!s.summary.path.empty() && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s.check)))
            total_expected_bytes_ += s.summary.file_size;
    }

    start_elapsed_timer();
    set_op_state(OpState::Active, cfg.dry_run ? "CHECK" : "SETUP");
    set_progress(0.0);
    update_action_sensitivity();

    append_log("usb", std::format("<ID:0/000> Odin engine v{}..", odin4_get_version()));

    auto alive = alive_;
    worker_ = std::thread([this, cfg, alive]() {
        odin4_init(cfg);
        OdinExitCode rc = odin4_run(cfg);

        struct DonePayload {
            std::shared_ptr<std::atomic<bool>> alive;
            OdinStudioWindow* win;
            OdinExitCode rc;
        };
        auto* p = new DonePayload{alive, this, rc};
        g_idle_add(
            +[](gpointer data) -> gboolean {
                std::unique_ptr<DonePayload> d(static_cast<DonePayload*>(data));
                if (!d->alive->load()) return G_SOURCE_REMOVE;
                auto* w = d->win;
                w->stop_elapsed_timer();
                w->busy_.store(false);
                bool ok = (d->rc == OdinExitCode::Success);
                w->set_op_state(ok ? OpState::Pass : OpState::Fail);
                if (ok) w->set_progress(1.0);
                w->append_log(ok ? "ok" : "err",
                              ok ? "<OSM> All threads completed. (succeed 1 / failed 0)"
                                 : ("<OSM> " + format_exit_code(d->rc, false)));
                w->update_action_sensitivity();
                w->refresh_devices(false);
                return G_SOURCE_REMOVE;
            },
            p);
    });
}

void OdinStudioWindow::on_quick_device_control(bool redownload) {
    if (busy_.load()) return;
    OdinConfig cfg;
    if (!build_odin_config(cfg, false, false)) return;
    cfg.bootloader.clear();
    cfg.ap.clear();
    cfg.cp.clear();
    cfg.csc.clear();
    cfg.ums.clear();
    cfg.dry_run = false;
    cfg.reboot = !redownload;
    cfg.redownload = redownload;

    stop_worker_if_finished();
    busy_.store(true);
    select_tab(0);
    start_elapsed_timer();
    set_op_state(OpState::Active, redownload ? "REDL" : "REBOOT");
    update_action_sensitivity();

    auto alive = alive_;
    worker_ = std::thread([this, cfg, alive]() {
        odin4_init(cfg);
        OdinExitCode rc = odin4_run(cfg);
        struct Done {
            std::shared_ptr<std::atomic<bool>> alive;
            OdinStudioWindow* win;
            OdinExitCode rc;
        };
        auto* p = new Done{alive, this, rc};
        g_idle_add(
            +[](gpointer data) -> gboolean {
                std::unique_ptr<Done> d(static_cast<Done*>(data));
                if (!d->alive->load()) return G_SOURCE_REMOVE;
                auto* w = d->win;
                w->stop_elapsed_timer();
                w->busy_.store(false);
                bool ok = (d->rc == OdinExitCode::Success);
                w->set_op_state(ok ? OpState::Pass : OpState::Fail);
                if (ok) w->set_progress(1.0);
                w->append_log(ok ? "ok" : "err", format_exit_code(d->rc, false));
                w->update_action_sensitivity();
                w->refresh_devices(false);
                return G_SOURCE_REMOVE;
            },
            p);
    });
}

void OdinStudioWindow::on_reset_clicked() {
    if (busy_.load()) return;
    for (int i = 0; i < 5; ++i) clear_slot(i);
    elapsed_text_.clear();
    active_stage_label_.clear();
    set_op_state(OpState::Ready);
    on_clear_log();
    refresh_devices(true);
}

void OdinStudioWindow::on_read_device_pit() {
    if (busy_.load()) return;
    OdinConfig cfg;
    if (!build_odin_config(cfg, false, false)) return;

    stop_worker_if_finished();
    busy_.store(true);
    start_elapsed_timer();
    set_op_state(OpState::Active, "PIT");
    set_progress(0.25);
    update_action_sensitivity();

    auto alive = alive_;
    worker_ = std::thread([this, cfg, alive]() {
        std::vector<PitRow> rows;
        std::string err;
        bool ok = read_device_pit(cfg, rows, err);
        struct PitDone {
            std::shared_ptr<std::atomic<bool>> alive;
            OdinStudioWindow* win;
            bool ok;
            std::vector<PitRow> rows;
            std::string err;
        };
        auto* p = new PitDone{alive, this, ok, std::move(rows), std::move(err)};
        g_idle_add(
            +[](gpointer data) -> gboolean {
                std::unique_ptr<PitDone> d(static_cast<PitDone*>(data));
                if (!d->alive->load()) return G_SOURCE_REMOVE;
                auto* w = d->win;
                w->stop_elapsed_timer();
                w->busy_.store(false);
                if (d->ok) {
                    w->pit_rows_ = std::move(d->rows);
                    w->rebuild_pit_table();
                    w->set_op_state(OpState::Pass);
                    w->set_progress(1.0);
                } else {
                    w->set_op_state(OpState::Fail);
                    w->append_log("err", "<PIT> " + d->err);
                }
                w->update_action_sensitivity();
                return G_SOURCE_REMOVE;
            },
            p);
    });
}

void OdinStudioWindow::on_open_pit_file() {
    GtkFileChooserNative* dlg = gtk_file_chooser_native_new(
        "Select PIT File", GTK_WINDOW(window_), GTK_FILE_CHOOSER_ACTION_OPEN, "Open", "Cancel");
    GtkFileFilter* flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, "Samsung PIT (*.pit)");
    gtk_file_filter_add_pattern(flt, "*.pit");
    gtk_file_filter_add_pattern(flt, "*.PIT");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), flt);

    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char* fname = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (fname) {
            std::vector<PitRow> rows;
            std::string err;
            if (parse_pit_file(fname, rows, err)) {
                pit_rows_ = std::move(rows);
                rebuild_pit_table();
                append_log("ok", std::format("<PIT> Loaded {} ({} entries)", fs::path(fname).filename().string(),
                                             pit_rows_.size()));
            } else {
                append_log("err", "<PIT> " + err);
            }
            g_free(fname);
        }
    }
    g_object_unref(dlg);
}

void OdinStudioWindow::rebuild_pit_table() {
    gtk_list_store_clear(pit_store_);
    for (const auto& r : pit_rows_) {
        GtkTreeIter it;
        gtk_list_store_append(pit_store_, &it);
        gtk_list_store_set(pit_store_, &it,
                           0, r.identifier,
                           1, r.partition_name.c_str(),
                           2, r.file_name.empty() ? "-" : r.file_name.c_str(),
                           3, r.block_count,
                           -1);
    }
    gtk_widget_set_sensitive(btn_export_pit_, !pit_rows_.empty());
}

void OdinStudioWindow::on_export_pit_csv() {
    if (pit_rows_.empty()) return;
    GtkFileChooserNative* dlg = gtk_file_chooser_native_new(
        "Export PIT as CSV", GTK_WINDOW(window_), GTK_FILE_CHOOSER_ACTION_SAVE, "Save", "Cancel");
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), "partition_table.csv");
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char* fname = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (fname) {
            std::ofstream out(fname);
            out << "ID,Partition,Filename,BlockOffsetOrSize,BlockCount,BinaryType,DeviceType\n";
            for (const auto& r : pit_rows_) {
                out << r.identifier << ",\"" << r.partition_name << "\",\"" << r.file_name << "\","
                    << r.block_size_or_offset << "," << r.block_count << "," << r.binary_type << ","
                    << r.device_type << "\n";
            }
            g_free(fname);
        }
    }
    g_object_unref(dlg);
}

void OdinStudioWindow::on_clear_log() {
    gtk_text_buffer_set_text(log_buf_, "", -1);
}

void OdinStudioWindow::on_show_udev_dialog() {
    const bool installed = is_udev_rule_installed();

    GtkWidget* dlg = gtk_dialog_new_with_buttons(
        "Linux USB Permissions (60-odin4.rules)", GTK_WINDOW(window_),
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        "Close", GTK_RESPONSE_CLOSE, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 620, 320);
    add_css(dlg, "odin-root");

    GtkWidget* box = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_set_spacing(GTK_BOX(box), 8);

    const char* msg = installed
                          ? "Samsung Download Mode udev rules are installed."
                          : "Install the udev rule below so libusb has access and ModemManager does not interfere:";
    GtkWidget* status = gtk_label_new(msg);
    gtk_label_set_line_wrap(GTK_LABEL(status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(status), 0.0f);
    gtk_box_pack_start(GTK_BOX(box), status, FALSE, FALSE, 0);

    const std::string cmd =
        "sudo tee /etc/udev/rules.d/60-odin4.rules <<'EOF'\n" + get_udev_rules_content() +
        "EOF\nsudo udevadm control --reload-rules && sudo udevadm trigger\n";

    GtkWidget* tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 6);
    add_css(tv, "log-view");
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), cmd.c_str(), -1);

    GtkWidget* sc = gtk_scrolled_window_new(nullptr, nullptr);
    add_css(sc, "log-frame");
    gtk_container_add(GTK_CONTAINER(sc), tv);
    gtk_box_pack_start(GTK_BOX(box), sc, TRUE, TRUE, 0);

    GtkWidget* brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* btn_copy = gtk_button_new_with_label("Copy Command");
    add_css(btn_copy, "act-btn");
    g_object_set_data_full(G_OBJECT(btn_copy), "cmd", g_strdup(cmd.c_str()), g_free);
    g_signal_connect(btn_copy, "clicked", G_CALLBACK(+[](GtkButton* b, gpointer) {
                         const char* c = static_cast<const char*>(g_object_get_data(G_OBJECT(b), "cmd"));
                         gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), c, -1);
                     }),
                     nullptr);
    gtk_box_pack_start(GTK_BOX(brow), btn_copy, FALSE, FALSE, 0);

    gchar* pkexec_path = g_find_program_in_path("pkexec");
    if (pkexec_path != nullptr) {
        g_free(pkexec_path);
        GtkWidget* btn_ins = gtk_button_new_with_label("Install (pkexec)");
        add_css(btn_ins, "act-start");
        auto install_cb = +[](GtkButton* b, gpointer d) {
            auto* w = static_cast<OdinStudioWindow*>(d);
            fs::path tmp = fs::temp_directory_path() / "60-odin4.rules";
            {
                std::ofstream f(tmp);
                f << get_udev_rules_content();
            }
            std::string script =
                "install -m 0644 '" + tmp.string() +
                "' /etc/udev/rules.d/60-odin4.rules && udevadm control --reload-rules && udevadm trigger";
            gchar* argv[] = {const_cast<gchar*>("pkexec"), const_cast<gchar*>("sh"),
                             const_cast<gchar*>("-c"), const_cast<gchar*>(script.c_str()), nullptr};
            gint st = 1;
            GError* err = nullptr;
            bool ok = g_spawn_sync(nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
                                   nullptr, nullptr, &st, &err);
            if (err) g_error_free(err);
            std::error_code ec;
            fs::remove(tmp, ec);
            if (ok && st == 0) {
                gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
                w->append_log("ok", "<UDEV> 60-odin4.rules installed.");
                w->refresh_devices(false);
            }
        };
        g_signal_connect(btn_ins, "clicked", G_CALLBACK(install_cb), this);
        gtk_box_pack_start(GTK_BOX(brow), btn_ins, FALSE, FALSE, 0);
    }

    gtk_box_pack_start(GTK_BOX(box), brow, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

gboolean OdinStudioWindow::on_poll_devices_timer(gpointer data) {
    auto* w = static_cast<OdinStudioWindow*>(data);
    if (!w->busy_.load()) w->refresh_devices(true);
    return G_SOURCE_CONTINUE;
}

gboolean OdinStudioWindow::on_delete_event(GtkWidget*, GdkEvent*, gpointer data) {
    auto* w = static_cast<OdinStudioWindow*>(data);
    if (w->busy_.load()) {
        GtkWidget* md = gtk_message_dialog_new(
            GTK_WINDOW(w->window_), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO,
            "Flashing is currently in progress! Exiting now may brick your device. Exit anyway?");
        int resp = gtk_dialog_run(GTK_DIALOG(md));
        gtk_widget_destroy(md);
        if (resp != GTK_RESPONSE_YES) return TRUE;
    }
    return FALSE;
}
