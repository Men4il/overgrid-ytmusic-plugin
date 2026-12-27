#pragma once

#include "models.hpp"
#include "settings.hpp"
#include "artwork_cache.hpp"
#include "browser_scanner.hpp"

#include <windows.h>
#include <objbase.h>
#include <unknwn.h>
#include <WebView2.h>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ytm {

class YtmEngine {
public:
    using NotifyFn = std::function<void()>;
    using LogFn = std::function<void(bool is_error, const std::string& msg)>;

    YtmEngine(SettingsStore& settings, ArtworkCache& artwork);
    ~YtmEngine();

    bool start(NotifyFn on_state_changed, LogFn on_log);
    void stop();

    PlayerState state_snapshot() const;
    ReactionToast reaction_toast() const;

    void toggle_play_pause();
    void next_track();
    void prev_track();
    void seek_to(double seconds);
    void set_volume(int vol);
    void adjust_volume(int delta);
    void toggle_mute();
    void toggle_like();
    void toggle_dislike();
    void toggle_shuffle();
    void cycle_repeat();
    void play_queue_index(int index);
    void remove_from_queue(int index);
    void add_track_to_queue_by_url(const std::string& raw_url_or_id, bool play_next = false);
    void add_input_to_queue(const std::string& raw_text, bool play_now = false);
    void play_track_by_url(const std::string& raw_url_or_id);
    void add_playlist_to_queue(const std::string& playlist_id_or_url, bool play_next = false);
    void add_search_result_to_queue(int index, bool play_next = false);
    void browse_playlist_tracks(const std::string& playlist_id, const std::string& title);
    void close_playlist_browser();
    void play_search_result(int index);
    void open_playlist(const std::string& url, bool shuffle);
    void search_query(const std::string& query);
    void refresh_playlists();

    void show_panel(bool navigate_sign_in = false);
    void hide_panel();
    void on_overlay_visibility_changed(bool overlay_open);
    void on_dockbar_visibility_changed(bool visible, int edge);
    void show_add_playlist_dialog();
    void show_add_track_dialog();
    void show_search_dialog();
    void show_inline_search(int screen_x, int screen_y, int w, int h);
    void show_inline_queue_input(int screen_x, int screen_y, int w, int h);
    void close_inline_search();
    void update_queue_drop_zone(float tile_w, float tile_h, float field_x, float field_y, float field_w, float field_h);
    void clear_queue_drop_zone();
    bool is_queue_drop_hovered() const;
    void set_wheel_callbacks(std::function<bool()> is_list_hovered, std::function<bool(int)> on_wheel);

private:
    SettingsStore& settings_;
    ArtworkCache& artwork_;
    NotifyFn on_state_changed_;
    LogFn on_log_;

    mutable std::mutex state_mtx_;
    PlayerState state_;
    ReactionToast toast_;

    uint64_t lock_like_until_ = 0;
    uint64_t lock_seek_until_ = 0;
    uint64_t lock_vol_until_ = 0;
    uint64_t last_vol_send_tick_ = 0;

    std::atomic<bool> running_{false};
    std::shared_ptr<std::atomic<bool>> alive_token_;
    std::thread ui_thread_;
    std::atomic<DWORD> ui_thread_id_{0};
    std::mutex pending_ui_mtx_;
    std::vector<std::function<void()>> pending_ui_tasks_;
    ULONG_PTR gdip_token_ = 0;

    static HINSTANCE dll_hinstance();
    HWND find_host_window_by_class(const wchar_t* cls_name) const;
    HWND find_host_topmost_owner() const;
    void force_foreground_topmost(HWND hwnd);
    void unregister_all_classes();
    void shutdown_on_ui_thread();

    HWND panel_hwnd_ = nullptr;
    HFONT font_ui_ = nullptr;
    HBRUSH brush_bg_ = nullptr;
    HBRUSH brush_card_ = nullptr;
    uint64_t panel_open_tick_ = 0;
    bool suppress_auto_dismiss_ = false;
    bool tools_bar_open_ = false;
    bool ext_drawer_open_ = false;
    uint64_t ext_sync_seq_ = 0;
    bool tracking_mouse_ = false;
    std::string panel_feedback_;
    bool panel_feedback_is_err_ = false;
    std::string ext_status_text_ = "Отметьте расширения для сессии YouTube Music (например, VPN или блокировщик рекламы).";

    struct PanelButton {
        int id = 0;
        int param = 0;
        RECT rc{};
        std::string label;
        bool accent = false;
        bool danger_hover = false;
        bool toggle_switch = false;
        bool toggle_on = false;
        bool dropdown_pill = false;
        bool enabled = true;
        bool pill_group_item = false;
    };
    std::vector<PanelButton> panel_buttons_;
    int hovered_btn_idx_ = -1;
    int pressed_btn_idx_ = -1;
    int ext_scroll_offset_ = 0;

    struct DropdownItem {
        std::string id;
        std::string title;
        std::string badge;
        bool selected = false;
    };
    HWND dropdown_hwnd_ = nullptr;
    int dropdown_kind_ = 0;
    std::vector<DropdownItem> dropdown_items_;
    int dropdown_hover_ = -1;
    bool dropdown_tracking_ = false;

    std::vector<BrowserInfo> browsers_;
    std::vector<ExtensionInfo> all_extensions_;
    std::vector<int> filtered_ext_indices_;
    std::string ext_filter_browser_id_;

    ICoreWebView2Environment* wv_env_ = nullptr;
    ICoreWebView2Controller* wv_controller_ = nullptr;
    ICoreWebView2* wv_webview_ = nullptr;
    std::string default_webview_ua_;
    std::string active_webview_ua_;
    bool wv_initializing_ = false;
    bool pending_navigate_signin_ = false;
    std::vector<std::string> pending_scripts_;

    struct ExtPopup {
        HWND hwnd = nullptr;
        ICoreWebView2Controller* controller = nullptr;
        ICoreWebView2* webview = nullptr;
    };
    std::vector<ExtPopup*> ext_popups_;

    HWND add_pl_hwnd_ = nullptr;
    HWND add_track_hwnd_ = nullptr;
    HWND search_hwnd_ = nullptr;
    HWND inline_search_hwnd_ = nullptr;
    HWND inline_search_edit_ = nullptr;
    int inline_input_mode_ = 0; // 0 = search, 1 = add to queue
    IDropTarget* inline_drop_target_ = nullptr;

    HWND drop_target_hwnd_ = nullptr;
    IDropTarget* zone_drop_target_ = nullptr;
    struct QueueDropZone {
        float tile_w = 0, tile_h = 0;
        float fx = 0, fy = 0, fw = 0, fh = 0;
        uint64_t last_seen_tick = 0;
    };
    mutable std::mutex drop_zone_mtx_;
    QueueDropZone drop_zone_;
    std::atomic<uint64_t> drop_zone_last_tick_atomic_{0};
    std::atomic<bool> external_drag_active_{false};
    std::atomic<bool> drop_zone_hovered_{false};
    std::atomic<bool> drop_target_visible_{false};
    std::atomic<uint64_t> last_drag_post_tick_{0};

    HWND dock_pill_hwnd_ = nullptr;
    bool dock_visible_ = false;
    bool overlay_open_ = false;
    std::atomic<bool> overlay_open_atomic_{true};
    int dock_edge_ = 0;
    int dock_hover_zone_ = 0;
    bool dock_tracking_ = false;

    HHOOK mouse_hook_ = nullptr;
    std::function<bool()> is_list_hovered_fn_;
    std::function<bool(int)> on_wheel_fn_;
    static LRESULT CALLBACK low_level_mouse_proc(int nCode, WPARAM wp, LPARAM lp);

    void ui_thread_main();
    void create_panel_window();
    void create_dock_pill_window();
    void update_dock_pill_layout_and_visibility();
    void paint_dock_pill(HDC hdc, int w, int h);
    void create_inline_input_box(int mode, int sx, int sy, int w, int h);
    void destroy_inline_input_box();
    void create_drop_target_window();
    void sync_drop_target_window(bool dragging, int mx, int my);
    bool compute_queue_drop_screen_rect(RECT& out_rc) const;
    void set_drop_hovered(bool v);
    void layout_panel();
    int panel_web_top() const;
    void paint_panel(HDC hdc, int w, int h);
    void handle_panel_action(int id, int param);
    void ensure_topmost_above_overlay();
    bool is_our_child_window(HWND h) const;

    void open_dropdown(int kind, const RECT& anchor_client_rc);
    void close_dropdown();
    void paint_dropdown(HDC hdc, int w, int h);
    void on_dropdown_select(int idx);

    void init_webview2(bool with_extensions);
    void recreate_webview2_for_extensions();
    void sync_profile_extensions(bool reload_if_changed, std::function<void()> on_done = nullptr);
    void remove_extension_from_profile(const std::string& loaded_id);
    void sync_webview_bounds_and_visibility();
    void run_js(const std::string& js);
    void navigate_url(const std::string& url);
    void handle_web_message(const std::string& json_str);
    void open_oauth_popup_window(ICoreWebView2NewWindowRequestedEventArgs* args);

    void rescan_browsers_and_extensions();
    void rebuild_filtered_extensions();
    const BrowserInfo* selected_browser_info() const;
    void apply_selected_browser_to_webview(bool reload_if_changed);
    void on_add_extension_folder();
    void on_toggle_extension_at(int all_idx);
    void on_open_extension_ui_at(int all_idx);
    void on_remove_extension_at(int all_idx);
    void open_extension_popup_window(const ExtensionInfo& ext);
    void close_all_extension_popups();

    void create_add_playlist_dialog();
    void create_add_track_dialog();
    void create_search_dialog();

    void post_ui(std::function<void()> fn);
    void set_toast(const std::string& text, int kind);
    void notify_ui();

    static LRESULT CALLBACK panel_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK dock_pill_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK inline_search_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK drop_target_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK dropdown_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK popup_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK add_pl_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK add_track_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK search_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
};

} // namespace ytm
