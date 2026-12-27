#pragma once

#include "overgrid_plugin_sdk.h"
#include "ytm_engine.hpp"
#include "settings.hpp"
#include "artwork_cache.hpp"

#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <functional>
#include <thread>

namespace ytm {

class WidgetsUi {
public:
    static constexpr double kStudioDefaultW = 660.0;
    static constexpr double kStudioDefaultH = 360.0;
    static constexpr double kMiniDefaultW   = 440.0;
    static constexpr double kMiniDefaultH   = 124.0;
    static constexpr double kMiniDrawerH    = 336.0;
    static constexpr float  kDockDrawerW    = 580.0f;
    static constexpr float  kDockDrawerH    = 152.0f;

    using ResizeTileFn = std::function<void(const std::string& tile_id, double w, double h)>;

    WidgetsUi(YtmEngine& engine, SettingsStore& settings, ArtworkCache& artwork,
              std::function<void()> request_redraw, ResizeTileFn resize_tile,
              bool has_v4_draw = true);
    ~WidgetsUi();

    void render_widget(const char* tile_id, const char* default_style,
                       float width, float height, const OvergridDrawApi* draw);

    int handle_click(const char* tile_id, const char* default_style,
                     float x, float y, float width, float height);

    void render_dock_icon(float width, float height, bool is_active, bool is_hovered,
                          const OvergridDrawApi* draw);
    void render_dock_drawer(float width, float height, const OvergridDrawApi* draw);
    int handle_dock_drawer_click(float x, float y, float width, float height);

    void set_overlay_opacity_state(bool overlay_open, int hidden_opacity_pct);
    void on_tile_moved(const char* tile_id, double x, double y);
    bool is_list_hovered() const;
    bool handle_mouse_wheel(int wheel_delta);

private:
    struct HitRegion {
        float x = 0, y = 0, w = 0, h = 0;
        std::function<void(float local_x, float local_y)> action;
    };

    enum class DragKind { None, Seek, Volume };
    struct DragState {
        DragKind kind = DragKind::None;
        std::string surface_id;
        float origin_x_px = 0.0f;
        float dpi_scale = 1.0f;
        float bar_x = 0.0f;
        float bar_w = 1.0f;
        double duration = 0.0;
        float preview_frac = 0.0f;
    };

    struct Palette {
        uint32_t canvas_base    = 0xF7141418;
        uint32_t surface_card   = 0xF21B1B21;
        uint32_t surface_row    = 0xFF212129;
        uint32_t surface_dock   = 0xCC101014;
        uint32_t ctrl_idle      = 0xFF25252E;
        uint32_t ctrl_hover     = 0xFF343442;
        uint32_t ghost_hover    = 0x38FFFFFF;
        uint32_t border_hair    = 0x1AFFFFFF;
        uint32_t border_hover   = 0x42FFFFFF;
        uint32_t text_primary   = 0xFFF7F7FA;
        uint32_t text_secondary = 0xFFA2A2B4;
        uint32_t text_muted     = 0xFF727284;
        uint32_t accent_top     = 0xFFFF3358;
        uint32_t accent_bot     = 0xFFE01B44;
        uint32_t accent_hover   = 0xFFFF4D6E;
        uint32_t accent_soft    = 0x2BFF2E55;
        uint32_t emerald        = 0xFF34D399;
        uint32_t emerald_soft   = 0x2E34D399;
        uint32_t coral          = 0xFFF87171;
        uint32_t coral_soft     = 0x2EF87171;
    };

    YtmEngine& engine_;
    SettingsStore& settings_;
    ArtworkCache& artwork_;
    std::function<void()> request_redraw_;
    ResizeTileFn resize_tile_;
    bool has_v4_draw_ = true;

    std::atomic<bool> overlay_open_{true};
    std::atomic<int> hidden_opacity_{60};
    std::atomic<bool> alive_{true};

    std::mutex hit_mtx_;
    std::unordered_map<std::string, std::vector<HitRegion>> hit_regions_;

    std::mutex anim_mtx_;
    std::unordered_map<std::string, float> hover_t_;
    std::unordered_map<std::string, double> last_time_;

    std::mutex drag_mtx_;
    DragState drag_;
    std::atomic<bool> drag_cancel_{false};
    std::thread drag_thread_;

    struct HoveredListState {
        std::string tile_id;
        int total_items = 0;
        int max_rows = 1;
        uint64_t last_seen_tick = 0;
    };
    mutable std::mutex hover_list_mtx_;
    HoveredListState hovered_list_;
    std::atomic<bool> list_hovered_atomic_{false};
    std::atomic<uint64_t> hovered_last_tick_atomic_{0};

    void clear_hover_scroll_for_tile(const std::string& tile_id);

    Palette build_palette() const;
    uint32_t scale_opacity(uint32_t argb, bool ignore_hidden = false) const;
    float step_anim(const std::string& key, bool target_on, float dt, bool& any_anim);
    float compute_dt(const std::string& surface_id, const OvergridDrawApi* draw);
    static bool hit_rect(float hx, float hy, float x, float y, float w, float h);
    void start_slider_drag(DragKind kind, const std::string& surface_id, float bar_x, float bar_w,
                           double duration, float init_lx);

    void draw_artwork(const OvergridDrawApi* draw, const Palette& pal,
                      const ArtworkEntry& art, bool is_playing, double now_sec,
                      float x, float y, float size, float radius, bool ignore_hidden = false);

    void draw_library_panel(const OvergridDrawApi* draw, const Palette& pal,
                            const std::string& tile_id, const TileState& ts,
                            const PlayerState& st, float tile_w, float tile_h,
                            float x, float y, float w, float h,
                            float hx, float hy, float dt, bool& any_anim, std::vector<HitRegion>& hits);

    void draw_reaction_toast(const OvergridDrawApi* draw, const Palette& pal,
                             const ReactionToast& toast, float width, float height);

    void render_studio(const OvergridDrawApi* draw, const Palette& pal,
                       const std::string& tile_id, const TileState& ts,
                       const PlayerState& st, const ArtworkEntry& art,
                       float w, float h, float hx, float hy, float dt, double now_sec,
                       bool& any_anim, std::vector<HitRegion>& hits);

    void render_compact(const OvergridDrawApi* draw, const Palette& pal,
                        const std::string& tile_id, const TileState& ts,
                        const PlayerState& st, const ArtworkEntry& art,
                        float w, float h, float hx, float hy, float dt, double now_sec,
                        bool& any_anim, std::vector<HitRegion>& hits);
};

} // namespace ytm
