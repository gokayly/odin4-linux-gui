#pragma once

#include "engine_bridge.h"

#include <array>
#include <atomic>
#include <chrono>
#include <gtk/gtk.h>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class OdinStudioWindow {
  public:
    static constexpr int kPortSlots = 8;

    explicit OdinStudioWindow(GtkApplication* app);
    ~OdinStudioWindow();

    GtkWidget* widget() const { return window_; }
    void show();

  private:
    struct PortSlotUi {
        GtkWidget* status_box = nullptr;
        GtkWidget* status_lbl = nullptr;
        GtkWidget* status_sub = nullptr;
        GtkWidget* pbar = nullptr;
        GtkWidget* port_btn = nullptr;
        double progress = 0.0;
        bool progress_fail = false;
    };

    struct FileSlotUi {
        SlotKind kind = SlotKind::BL;
        const char* code = "";
        GtkWidget* row = nullptr;
        GtkWidget* check = nullptr;
        GtkWidget* btn_browse = nullptr;
        GtkWidget* entry = nullptr;
        GtkWidget* btn_clear = nullptr;
        ArchiveSummary summary;
    };

    enum class OpState { Ready, Active, Pass, Fail };

    void build_ui();
    GtkWidget* build_banner();
    GtkWidget* build_port_matrix();
    GtkWidget* build_left_notebook();
    GtkWidget* build_log_tab();
    GtkWidget* build_options_tab();
    GtkWidget* build_pit_tab();
    GtkWidget* build_right_panel();

    void apply_css();
    void select_tab(int tab_idx);
    void refresh_devices(bool log_changes);
    void update_port_matrix();
    int active_port_slot_index() const;
    void update_file_slot_ui(int idx);
    void update_action_sensitivity();
    void set_op_state(OpState st, const std::string& short_label = "");
    void set_progress(double fraction, const std::string& short_stage = "");
    void append_log(const std::string& tag, const std::string& msg);
    void rebuild_pit_table();

    void on_browse_slot(int idx);
    void assign_file_to_slot(int idx, const std::string& path);
    void clear_slot(int idx);
    void on_drop_uris(const std::vector<std::string>& paths, int target_slot);
    void on_start_clicked(bool force_dry_run);
    void on_reset_clicked();
    void on_read_device_pit();
    void on_open_pit_file();
    void on_export_pit_csv();
    void on_quick_device_control(bool redownload);
    void on_clear_log();
    void on_show_udev_dialog();
    bool confirm_real_flash(const OdinConfig& cfg);
    bool build_odin_config(OdinConfig& out_cfg, bool force_dry_run, bool require_files);
    void stop_worker_if_finished();
    void start_elapsed_timer();
    void stop_elapsed_timer();

    static gboolean on_delete_event(GtkWidget* w, GdkEvent* ev, gpointer data);
    static gboolean on_poll_devices_timer(gpointer data);
    static gboolean on_elapsed_timer(gpointer data);
    static void on_drag_data_received(GtkWidget* widget, GdkDragContext* ctx, gint x, gint y,
                                      GtkSelectionData* sel, guint info, guint time, gpointer data);

    GtkApplication* app_ = nullptr;
    GtkWidget* window_ = nullptr;
    GtkCssProvider* css_provider_ = nullptr;
    GdkPixbuf* banner_logo_ = nullptr;
    std::string version_short_;

    OpState op_state_ = OpState::Ready;
    std::string active_stage_label_;
    std::string elapsed_text_;

    std::array<PortSlotUi, kPortSlots> port_slots_{};

    GtkWidget* notebook_ = nullptr;

    GtkWidget* log_view_ = nullptr;
    GtkTextBuffer* log_buf_ = nullptr;

    GtkWidget* chk_reboot_ = nullptr;
    GtkWidget* chk_dryrun_ = nullptr;
    GtkWidget* chk_redownload_ = nullptr;
    GtkWidget* chk_bl_update_ = nullptr;
    GtkWidget* chk_allow_unknown_ = nullptr;
    GtkWidget* chk_efs_clear_ = nullptr;
    GtkWidget* chk_verbose_ = nullptr;
    GtkWidget* chk_debug_ = nullptr;
    GtkWidget* ent_vid_ = nullptr;
    GtkWidget* ent_pid_ = nullptr;
    GtkWidget* ent_iface_ = nullptr;
    GtkWidget* btn_quick_reboot_ = nullptr;
    GtkWidget* btn_udev_ = nullptr;

    GtkWidget* btn_read_pit_ = nullptr;
    GtkWidget* btn_open_pit_ = nullptr;
    GtkWidget* btn_export_pit_ = nullptr;
    GtkWidget* pit_tree_ = nullptr;
    GtkListStore* pit_store_ = nullptr;
    GtkTreeViewColumn* pit_cols_[4] = {nullptr, nullptr, nullptr, nullptr};

    GtkWidget* files_panel_ = nullptr;
    std::array<FileSlotUi, 5> file_slots_{};

    GtkWidget* btn_start_ = nullptr;
    GtkWidget* btn_reset_ = nullptr;
    GtkWidget* btn_exit_ = nullptr;

    std::vector<DeviceInfo> devices_;
    std::string selected_device_path_;
    std::vector<PitRow> pit_rows_;
    std::atomic<bool> busy_{false};
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::thread worker_;
    guint poll_timer_id_ = 0;
    guint elapsed_timer_id_ = 0;
    std::chrono::steady_clock::time_point op_start_time_;
    uint64_t total_expected_bytes_ = 0;
    uint64_t completed_partition_bytes_ = 0;
    uint64_t last_partition_total_ = 0;
    std::string last_partition_item_;
};
