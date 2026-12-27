#include "widgets_ui.hpp"
#include "utf_util.hpp"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <thread>

namespace ytm {

namespace {

constexpr float kHostCapsuleSafeRight = 84.0f;

uint32_t with_alpha(uint32_t c, uint8_t a) {
    return (c & 0x00FFFFFFu) | (static_cast<uint32_t>(a) << 24);
}

uint32_t lerp_argb(uint32_t a, uint32_t b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    auto ch = [t](uint32_t c0, uint32_t c1, int shift) -> uint32_t {
        float v0 = static_cast<float>((c0 >> shift) & 0xFFu);
        float v1 = static_cast<float>((c1 >> shift) & 0xFFu);
        return static_cast<uint32_t>(std::clamp(std::lround(v0 + (v1 - v0) * t), 0l, 255l)) << shift;
    };
    return ch(a, b, 24) | ch(a, b, 16) | ch(a, b, 8) | ch(a, b, 0);
}

void v_line(const OvergridDrawApi* d, float x1, float y1, float x2, float y2, float t, uint32_t c) {
    if (d->draw_line) d->draw_line(d->internal_ctx, x1, y1, x2, y2, t, c);
}

void v_circle(const OvergridDrawApi* d, float cx, float cy, float r, uint32_t c) {
    if (d->fill_circle) d->fill_circle(d->internal_ctx, cx, cy, r, c);
    else d->fill_rounded_rect(d->internal_ctx, cx - r, cy - r, r * 2.0f, r * 2.0f, r, c);
}

void v_scircle(const OvergridDrawApi* d, float cx, float cy, float r, float t, uint32_t c) {
    if (d->stroke_circle) d->stroke_circle(d->internal_ctx, cx, cy, r, t, c);
    else d->stroke_rounded_rect(d->internal_ctx, cx - r, cy - r, r * 2.0f, r * 2.0f, r, t, c);
}

void v_poly(const OvergridDrawApi* d, const float* xy, int n, uint32_t c) {
    if (d->fill_polygon) d->fill_polygon(d->internal_ctx, xy, n, c);
}

void v_grad_rr(const OvergridDrawApi* d, float x, float y, float w, float h, float r,
               uint32_t c0, uint32_t c1, bool horiz = false) {
    if (d->fill_gradient_rounded_rect) {
        d->fill_gradient_rounded_rect(d->internal_ctx, x, y, w, h, r, c0, c1, horiz ? 1 : 0);
    } else {
        d->fill_rounded_rect(d->internal_ctx, x, y, w, h, r, c0);
    }
}

void draw_icon_play(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.44f;
    float ox = cx + sz * 0.07f;
    float pts[6] = {
        ox - r * 0.72f, cy - r,
        ox + r * 0.92f, cy,
        ox - r * 0.72f, cy + r
    };
    v_poly(d, pts, 3, c);
}

void draw_icon_pause(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float bw = std::max(2.6f, sz * 0.22f);
    float bh = sz * 0.72f;
    float gap = std::max(2.6f, sz * 0.22f);
    d->fill_rounded_rect(d->internal_ctx, cx - gap * 0.5f - bw, cy - bh * 0.5f, bw, bh, bw * 0.45f, c);
    d->fill_rounded_rect(d->internal_ctx, cx + gap * 0.5f,      cy - bh * 0.5f, bw, bh, bw * 0.45f, c);
}

void draw_icon_prev(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float h = sz * 0.62f;
    float bw = 2.0f;
    float bar_x = cx - sz * 0.36f;
    d->fill_rounded_rect(d->internal_ctx, bar_x, cy - h * 0.5f, bw, h, 1.0f, c);
    float pts[6] = {
        cx + sz * 0.36f, cy - h * 0.48f,
        bar_x + bw + 1.0f, cy,
        cx + sz * 0.36f, cy + h * 0.48f
    };
    v_poly(d, pts, 3, c);
}

void draw_icon_next(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float h = sz * 0.62f;
    float bw = 2.0f;
    float bar_x = cx + sz * 0.36f - bw;
    d->fill_rounded_rect(d->internal_ctx, bar_x, cy - h * 0.5f, bw, h, 1.0f, c);
    float pts[6] = {
        cx - sz * 0.36f, cy - h * 0.48f,
        bar_x - 1.0f, cy,
        cx - sz * 0.36f, cy + h * 0.48f
    };
    v_poly(d, pts, 3, c);
}

void draw_icon_shuffle(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.36f;
    float t = 1.65f;
    v_line(d, cx - r, cy + r * 0.65f, cx + r, cy - r * 0.65f, t, c);
    v_line(d, cx - r, cy - r * 0.65f, cx - r * 0.15f, cy - r * 0.12f, t, c);
    v_line(d, cx + r * 0.15f, cy + r * 0.12f, cx + r, cy + r * 0.65f, t, c);
    v_line(d, cx + r - 3.2f, cy - r * 0.65f - 1.2f, cx + r, cy - r * 0.65f, t, c);
    v_line(d, cx + r - 1.2f, cy - r * 0.65f + 3.2f, cx + r, cy - r * 0.65f, t, c);
    v_line(d, cx + r - 3.2f, cy + r * 0.65f + 1.2f, cx + r, cy + r * 0.65f, t, c);
    v_line(d, cx + r - 1.2f, cy + r * 0.65f - 3.2f, cx + r, cy + r * 0.65f, t, c);
}

void draw_icon_repeat(const OvergridDrawApi* d, float cx, float cy, float sz, bool one, uint32_t c) {
    float rw = sz * 0.72f;
    float rh = sz * 0.48f;
    float x = cx - rw * 0.5f;
    float y = cy - rh * 0.5f;
    d->stroke_rounded_rect(d->internal_ctx, x, y, rw, rh, 3.5f, 1.55f, c);
    v_line(d, x + rw - 3.2f, y - 2.4f, x + rw - 0.5f, y, 1.55f, c);
    v_line(d, x + rw - 3.2f, y + 2.4f, x + rw - 0.5f, y, 1.55f, c);
    if (one) {
        d->draw_text(d->internal_ctx, "1", cx - 5.0f, cy - 5.0f, 10.0f, 10.0f, 8.5f, 1, 1, 1, 1, c);
    }
}

void draw_icon_heart(const OvergridDrawApi* d, float cx, float cy, float sz, bool filled, uint32_t c) {
    float r = sz * 0.21f;
    float lx = cx - r * 0.85f;
    float rx = cx + r * 0.85f;
    float ty = cy - r * 0.45f;
    float by = cy + sz * 0.36f;
    if (filled) {
        v_circle(d, lx, ty, r, c);
        v_circle(d, rx, ty, r, c);
        float pts[6] = {
            lx - r * 0.92f, ty + r * 0.25f,
            rx + r * 0.92f, ty + r * 0.25f,
            cx, by
        };
        v_poly(d, pts, 3, c);
    } else {
        float t = 1.6f;
        v_line(d, cx, by, lx - r * 0.75f, ty + r * 0.25f, t, c);
        v_line(d, cx, by, rx + r * 0.75f, ty + r * 0.25f, t, c);
        v_line(d, lx - r * 0.75f, ty + r * 0.25f, lx - r * 0.55f, ty - r * 0.7f, t, c);
        v_line(d, lx - r * 0.55f, ty - r * 0.7f, cx, ty + r * 0.25f, t, c);
        v_line(d, rx + r * 0.75f, ty + r * 0.25f, rx + r * 0.55f, ty - r * 0.7f, t, c);
        v_line(d, rx + r * 0.55f, ty - r * 0.7f, cx, ty + r * 0.25f, t, c);
    }
}

void draw_icon_dislike(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.34f;
    v_scircle(d, cx, cy, r, 1.55f, c);
    float o = r * 0.68f;
    v_line(d, cx - o, cy - o, cx + o, cy + o, 1.6f, c);
}

void draw_icon_volume(const OvergridDrawApi* d, float cx, float cy, float sz, int vol, uint32_t c) {
    float x = cx - sz * 0.36f;
    float h = sz * 0.24f;
    float pts[12] = {
        x,               cy - h * 0.55f,
        x + sz * 0.18f,  cy - h * 0.55f,
        x + sz * 0.38f,  cy - h * 1.45f,
        x + sz * 0.38f,  cy + h * 1.45f,
        x + sz * 0.18f,  cy + h * 0.55f,
        x,               cy + h * 0.55f
    };
    v_poly(d, pts, 6, c);
    float wx = x + sz * 0.54f;
    if (vol <= 0) {
        float o = sz * 0.16f;
        v_line(d, wx, cy - o, wx + o * 1.7f, cy + o, 1.6f, c);
        v_line(d, wx + o * 1.7f, cy - o, wx, cy + o, 1.6f, c);
    } else {
        v_line(d, wx, cy - sz * 0.14f, wx, cy + sz * 0.14f, 1.6f, c);
        if (vol >= 45) {
            v_line(d, wx + 3.2f, cy - sz * 0.26f, wx + 3.2f, cy + sz * 0.26f, 1.6f, c);
        }
    }
}

void draw_icon_search(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.26f;
    float gx = cx - sz * 0.08f;
    float gy = cy - sz * 0.08f;
    v_scircle(d, gx, gy, r, 1.65f, c);
    v_line(d, gx + r * 0.72f, gy + r * 0.72f, cx + sz * 0.34f, cy + sz * 0.34f, 1.8f, c);
}

void draw_icon_refresh(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.30f;
    v_scircle(d, cx, cy, r, 1.55f, c);
    v_line(d, cx + r - 2.5f, cy - 3.2f, cx + r + 0.6f, cy - 0.2f, 1.65f, c);
    v_line(d, cx + r + 2.8f, cy - 2.8f, cx + r + 0.6f, cy - 0.2f, 1.65f, c);
}

void draw_icon_plus(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.30f;
    v_line(d, cx - r, cy, cx + r, cy, 1.75f, c);
    v_line(d, cx, cy - r, cx, cy + r, 1.75f, c);
}

void draw_icon_close(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.25f;
    v_line(d, cx - r, cy - r, cx + r, cy + r, 1.7f, c);
    v_line(d, cx + r, cy - r, cx - r, cy + r, 1.7f, c);
}

void draw_icon_external(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.30f;
    float t = 1.55f;
    v_line(d, cx - r, cy + r, cx + r, cy - r, t, c);
    v_line(d, cx + r - 4.5f, cy - r, cx + r, cy - r, t, c);
    v_line(d, cx + r, cy - r, cx + r, cy - r + 4.5f, t, c);
    v_line(d, cx - r, cy - r * 0.2f, cx - r, cy + r, t, c);
    v_line(d, cx - r, cy + r, cx + r * 0.2f, cy + r, t, c);
}

void draw_icon_layout_mini(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float rw = sz * 0.72f;
    float rh = sz * 0.38f;
    d->stroke_rounded_rect(d->internal_ctx, cx - rw * 0.5f, cy - rh * 0.5f, rw, rh, 2.5f, 1.5f, c);
    v_line(d, cx - rw * 0.16f, cy - rh * 0.15f, cx + rw * 0.30f, cy - rh * 0.15f, 1.4f, c);
}

void draw_icon_layout_studio(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float rw = sz * 0.72f;
    float rh = sz * 0.58f;
    float x = cx - rw * 0.5f;
    float y = cy - rh * 0.5f;
    d->stroke_rounded_rect(d->internal_ctx, x, y, rw, rh, 2.5f, 1.5f, c);
    v_line(d, cx, y + 1.0f, cx, y + rh - 1.0f, 1.4f, c);
}

void draw_icon_library(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.32f;
    float t = 1.6f;
    v_line(d, cx - r, cy - 3.6f, cx + r, cy - 3.6f, t, c);
    v_line(d, cx - r, cy,        cx + r, cy,        t, c);
    v_line(d, cx - r, cy + 3.6f, cx + r * 0.45f, cy + 3.6f, t, c);
}

void draw_icon_chevron(const OvergridDrawApi* d, float cx, float cy, float sz, bool up, uint32_t c) {
    float r = sz * 0.26f;
    float dy = up ? -r * 0.55f : r * 0.55f;
    v_line(d, cx - r, cy - dy, cx, cy + dy, 1.7f, c);
    v_line(d, cx, cy + dy, cx + r, cy - dy, 1.7f, c);
}

void draw_icon_back(const OvergridDrawApi* d, float cx, float cy, float sz, uint32_t c) {
    float r = sz * 0.28f;
    v_line(d, cx - r, cy, cx + r, cy, 1.7f, c);
    v_line(d, cx - r, cy, cx - r * 0.15f, cy - r * 0.78f, 1.7f, c);
    v_line(d, cx - r, cy, cx - r * 0.15f, cy + r * 0.78f, 1.7f, c);
}

void draw_ytm_emblem(const OvergridDrawApi* d, float cx, float cy, float r, uint32_t bg, uint32_t fg) {
    v_circle(d, cx, cy, r, bg);
    v_scircle(d, cx, cy, r * 0.66f, std::max(1.1f, r * 0.12f), with_alpha(fg, 225));
    draw_icon_play(d, cx, cy, r * 0.85f, fg);
}

void draw_badge_icon(const OvergridDrawApi* d, const std::string& badge, float cx, float cy, float sz, uint32_t c) {
    if (badge == "liked") {
        draw_icon_heart(d, cx, cy, sz, true, c);
    } else if (badge == "custom") {
        float r = sz * 0.32f;
        v_line(d, cx, cy - r, cx, cy + r, 1.7f, c);
        v_line(d, cx - r, cy, cx + r, cy, 1.7f, c);
        v_line(d, cx - r * 0.6f, cy - r * 0.6f, cx + r * 0.6f, cy + r * 0.6f, 1.3f, c);
        v_line(d, cx + r * 0.6f, cy - r * 0.6f, cx - r * 0.6f, cy + r * 0.6f, 1.3f, c);
    } else {
        draw_icon_library(d, cx, cy, sz, c);
    }
}

} // namespace

WidgetsUi::WidgetsUi(YtmEngine& engine, SettingsStore& settings, ArtworkCache& artwork,
                     std::function<void()> request_redraw, ResizeTileFn resize_tile,
                     bool has_v4_draw)
    : engine_(engine), settings_(settings), artwork_(artwork),
      request_redraw_(std::move(request_redraw)), resize_tile_(std::move(resize_tile)),
      has_v4_draw_(has_v4_draw) {}

WidgetsUi::~WidgetsUi() {
    alive_.store(false);
    drag_cancel_.store(true);
    if (drag_thread_.joinable()) {
        drag_thread_.join();
    }
}

void WidgetsUi::set_overlay_opacity_state(bool overlay_open, int hidden_opacity_pct) {
    overlay_open_.store(overlay_open);
    hidden_opacity_.store(std::clamp(hidden_opacity_pct, 0, 100));
    if (!overlay_open) {
        list_hovered_atomic_.store(false);
    }
}

void WidgetsUi::on_tile_moved(const char*, double, double) {}

void WidgetsUi::clear_hover_scroll_for_tile(const std::string& tile_id) {
    std::lock_guard<std::mutex> lk(hover_list_mtx_);
    if (hovered_list_.tile_id == tile_id) {
        hovered_list_.tile_id.clear();
        list_hovered_atomic_.store(false);
    }
}

// Lock-free so it is 100% safe to call directly from WH_MOUSE_LL!
bool WidgetsUi::is_list_hovered() const {
    if (!overlay_open_.load() || !list_hovered_atomic_.load()) return false;
    uint64_t last = hovered_last_tick_atomic_.load();
    return (GetTickCount64() - last) <= 12000;
}

bool WidgetsUi::handle_mouse_wheel(int wheel_delta) {
    if (!overlay_open_.load() || wheel_delta == 0) return false;
    uint64_t now = GetTickCount64();
    std::string tid;
    int total = 0;
    int max_rows = 1;
    {
        std::lock_guard<std::mutex> lk(hover_list_mtx_);
        if (hovered_list_.tile_id.empty() ||
            (now - hovered_list_.last_seen_tick) > 12000 ||
            hovered_list_.total_items <= hovered_list_.max_rows) {
            return false;
        }
        hovered_list_.last_seen_tick = now;
        hovered_last_tick_atomic_.store(now);
        tid = hovered_list_.tile_id;
        total = hovered_list_.total_items;
        max_rows = hovered_list_.max_rows;
    }

    int max_off = std::max(0, total - max_rows);
    int notches = std::max(1, std::abs(wheel_delta) / 120);
    int step = notches * (total > 14 ? 2 : 1);
    TileState cur = settings_.get_tile_state(tid, "Studio");
    int clamped_cur = std::clamp(cur.scroll_offset, 0, max_off);
    int next_off = (wheel_delta > 0)
        ? std::max(0, clamped_cur - step)
        : std::min(max_off, clamped_cur + step);

    if (next_off != cur.scroll_offset) {
        settings_.set_tile_scroll(tid, next_off);
        if (request_redraw_) request_redraw_();
        return true;
    }
    return false;
}

WidgetsUi::Palette WidgetsUi::build_palette() const {
    return Palette{};
}

uint32_t WidgetsUi::scale_opacity(uint32_t argb, bool ignore_hidden) const {
    if (ignore_hidden || overlay_open_.load()) return argb;
    int pct = hidden_opacity_.load();
    uint32_t a = (argb >> 24) & 0xFFu;
    uint32_t na = (a * static_cast<uint32_t>(pct)) / 100u;
    return (argb & 0x00FFFFFFu) | (na << 24);
}

bool WidgetsUi::hit_rect(float hx, float hy, float x, float y, float w, float h) {
    return hx >= x && hx <= x + w && hy >= y && hy <= y + h;
}

float WidgetsUi::compute_dt(const std::string& surface_id, const OvergridDrawApi* draw) {
    double now = (draw && draw->now_sec > 0.0) ? draw->now_sec : (static_cast<double>(GetTickCount64()) / 1000.0);
    std::lock_guard<std::mutex> lk(anim_mtx_);
    double prev = last_time_[surface_id];
    last_time_[surface_id] = now;
    if (prev <= 0.0 || now <= prev) return 0.016f;
    return static_cast<float>(std::clamp(now - prev, 0.001, 0.05));
}

float WidgetsUi::step_anim(const std::string& key, bool target_on, float dt, bool& any_anim) {
    float target = target_on ? 1.0f : 0.0f;
    std::lock_guard<std::mutex> lk(anim_mtx_);
    float& cur = hover_t_[key];
    float k = 1.0f - std::exp(-28.0f * dt);
    cur += (target - cur) * k;
    if (std::fabs(cur - target) < 0.004f) {
        cur = target;
    } else {
        any_anim = true;
    }
    return cur;
}

void WidgetsUi::start_slider_drag(DragKind kind, const std::string& surface_id,
                                  float bar_x, float bar_w, double duration, float init_lx) {
    POINT pt{};
    GetCursorPos(&pt);
    float dpi_scale = 1.0f;
    if (HWND hw = WindowFromPoint(pt)) {
        UINT dpi = GetDpiForWindow(hw);
        if (dpi > 0) dpi_scale = static_cast<float>(dpi) / 96.0f;
    }
    float origin_x_px = static_cast<float>(pt.x) - init_lx * dpi_scale;
    float frac = std::clamp((init_lx - bar_x) / std::max(1.0f, bar_w), 0.0f, 1.0f);

    {
        std::lock_guard<std::mutex> lk(drag_mtx_);
        drag_.kind = kind;
        drag_.surface_id = surface_id;
        drag_.origin_x_px = origin_x_px;
        drag_.dpi_scale = dpi_scale;
        drag_.bar_x = bar_x;
        drag_.bar_w = std::max(1.0f, bar_w);
        drag_.duration = duration;
        drag_.preview_frac = frac;
    }

    if (kind == DragKind::Volume) {
        engine_.set_volume(static_cast<int>(std::round(frac * 100.0f)));
    } else if (kind == DragKind::Seek && duration > 0.5) {
        engine_.seek_to(frac * duration);
    }

    drag_cancel_.store(true);
    if (drag_thread_.joinable()) {
        drag_thread_.join();
    }
    drag_cancel_.store(false);

    drag_thread_ = std::thread([this, kind, origin_x_px, dpi_scale, bar_x, bar_w, duration]() {
        uint64_t last_send = GetTickCount64();
        float last_frac = -1.0f;
        while (alive_.load() && !drag_cancel_.load() && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) {
            POINT p{};
            GetCursorPos(&p);
            float lx = (static_cast<float>(p.x) - origin_x_px) / dpi_scale;
            float f = std::clamp((lx - bar_x) / std::max(1.0f, bar_w), 0.0f, 1.0f);
            if (std::fabs(f - last_frac) > 0.004f) {
                last_frac = f;
                {
                    std::lock_guard<std::mutex> lk(drag_mtx_);
                    drag_.preview_frac = f;
                }
                if (request_redraw_) request_redraw_();

                uint64_t now = GetTickCount64();
                if (kind == DragKind::Volume && now - last_send >= 45) {
                    last_send = now;
                    engine_.set_volume(static_cast<int>(std::round(f * 100.0f)));
                }
            }
            Sleep(12);
        }

        float final_f = last_frac;
        {
            std::lock_guard<std::mutex> lk(drag_mtx_);
            if (final_f < 0.0f) final_f = drag_.preview_frac;
            drag_.kind = DragKind::None;
        }
        if (alive_.load() && !drag_cancel_.load() && final_f >= 0.0f) {
            if (kind == DragKind::Seek && duration > 0.5) {
                engine_.seek_to(final_f * duration);
            } else if (kind == DragKind::Volume) {
                engine_.set_volume(static_cast<int>(std::round(final_f * 100.0f)));
            }
            if (request_redraw_) request_redraw_();
        }
    });
}

void WidgetsUi::draw_artwork(const OvergridDrawApi* draw, const Palette& pal,
                             const ArtworkEntry& art, bool is_playing, double now_sec,
                             float x, float y, float size, float radius, bool ignore_hidden) {
    auto col = [&](uint32_t c) { return scale_opacity(c, ignore_hidden); };
    float op = (ignore_hidden || overlay_open_.load()) ? 1.0f : (static_cast<float>(hidden_opacity_.load()) / 100.0f);

    draw->fill_rounded_rect(draw->internal_ctx, x + 1.0f, y + 4.0f, size - 2.0f, size, radius, col(0x55000000));

    if (art.loaded && art.bgra && !art.bgra->empty() && art.image_id != 0 && draw->draw_bgra_image) {
        draw->draw_bgra_image(draw->internal_ctx, art.image_id, art.bgra->data(), art.img_w, art.img_h,
                              x, y, size, size, radius, op);
    } else {
        uint32_t c0 = art.loaded ? art.dominant_argb : 0xFF23232E;
        uint32_t c1 = art.loaded ? with_alpha(art.accent_argb, 255) : 0xFF181820;
        v_grad_rr(draw, x, y, size, size, radius, col(c0), col(c1), false);
        draw_ytm_emblem(draw, x + size * 0.5f, y + size * 0.5f, size * 0.24f, col(pal.accent_top), col(0xFFFFFFFF));
    }

    draw->stroke_rounded_rect(draw->internal_ctx, x + 0.5f, y + 0.5f, size - 1.0f, size - 1.0f, radius, 1.0f,
                              col(0x28FFFFFF));

    if (is_playing && size >= 52.0f) {
        float bw = 22.0f, bh = 16.0f;
        float bx = x + size - bw - 5.0f;
        float by = y + size - bh - 5.0f;
        draw->fill_rounded_rect(draw->internal_ctx, bx, by, bw, bh, 6.0f, col(0xD80D0D12));
        draw->stroke_rounded_rect(draw->internal_ctx, bx, by, bw, bh, 6.0f, 0.8f, col(0x28FFFFFF));
        float p = static_cast<float>(now_sec * 6.5);
        float h1 = 3.5f + 3.8f * (0.5f + 0.5f * std::sin(p));
        float h2 = 4.0f + 4.5f * (0.5f + 0.5f * std::sin(p * 1.35f + 1.8f));
        float h3 = 3.5f + 3.8f * (0.5f + 0.5f * std::sin(p * 0.9f + 3.4f));
        draw->fill_rounded_rect(draw->internal_ctx, bx + 4.5f,  by + bh - 3.0f - h1, 2.8f, h1, 1.4f, col(pal.emerald));
        draw->fill_rounded_rect(draw->internal_ctx, bx + 9.6f,  by + bh - 3.0f - h2, 2.8f, h2, 1.4f, col(pal.emerald));
        draw->fill_rounded_rect(draw->internal_ctx, bx + 14.7f, by + bh - 3.0f - h3, 2.8f, h3, 1.4f, col(pal.emerald));
    }
}

void WidgetsUi::draw_reaction_toast(const OvergridDrawApi* draw, const Palette& pal,
                                    const ReactionToast& toast, float width, float height) {
    if (toast.text.empty()) return;
    auto col = [&](uint32_t c) { return scale_opacity(c); };
    float tw = std::min(width - 28.0f, 250.0f);
    float th_h = 30.0f;
    float tx = (width - tw) * 0.5f;
    float ty = height - th_h - 10.0f;

    uint32_t accent = 0x55FFFFFF;
    if (toast.kind == 1) accent = pal.emerald;
    else if (toast.kind == 2) accent = pal.coral;

    draw->fill_rounded_rect(draw->internal_ctx, tx - 2.0f, ty + 2.0f, tw + 4.0f, th_h, 15.0f, col(0x66000000));
    draw->fill_rounded_rect(draw->internal_ctx, tx, ty, tw, th_h, 15.0f, col(0xF516161C));
    draw->stroke_rounded_rect(draw->internal_ctx, tx, ty, tw, th_h, 15.0f, 1.1f, col(accent));

    if (toast.kind == 1) draw_icon_heart(draw, tx + 18.0f, ty + th_h * 0.5f, 13.0f, true, col(pal.emerald));
    else if (toast.kind == 2) draw_icon_dislike(draw, tx + 18.0f, ty + th_h * 0.5f, 13.0f, col(pal.coral));

    float text_x = (toast.kind != 0) ? (tx + 30.0f) : (tx + 12.0f);
    float text_w = (toast.kind != 0) ? (tw - 42.0f) : (tw - 24.0f);
    draw->draw_text(draw->internal_ctx, toast.text.c_str(), text_x, ty, text_w, th_h,
                    11.5f, 1, 0, 1, 1, col(pal.text_primary));
}

void WidgetsUi::draw_library_panel(const OvergridDrawApi* draw, const Palette& pal,
                                   const std::string& tile_id, const TileState& ts,
                                   const PlayerState& st, float tile_w, float tile_h,
                                   float x, float y, float w, float h,
                                   float hx, float hy, float dt, bool& any_anim, std::vector<HitRegion>& hits) {
    if (w < 150.0f || h < 90.0f) {
        clear_hover_scroll_for_tile(tile_id);
        engine_.clear_queue_drop_zone();
        return;
    }
    auto col = [&](uint32_t c) { return scale_opacity(c); };

    draw->fill_rounded_rect(draw->internal_ctx, x, y, w, h, 14.0f, col(pal.surface_card));
    draw->stroke_rounded_rect(draw->internal_ctx, x, y, w, h, 14.0f, 1.0f, col(pal.border_hair));

    float pad = 10.0f;
    float ty = y + pad;
    float btn_sz = 28.0f;
    float add_x = x + w - pad - btn_sz;
    float ref_x = add_x - 5.0f - btn_sz;
    float seg_w = std::max(90.0f, ref_x - (x + pad) - 8.0f);

    draw->fill_rounded_rect(draw->internal_ctx, x + pad, ty, seg_w, btn_sz, 9.0f, col(pal.surface_dock));
    draw->stroke_rounded_rect(draw->internal_ctx, x + pad, ty, seg_w, btn_sz, 9.0f, 0.8f, col(0x14FFFFFF));

    float tab_w = (seg_w - 4.0f) / 3.0f;
    std::string q_lbl = st.queue.empty() ? "Очередь" : ("Очередь · " + std::to_string(st.queue.size()));
    std::string s_lbl = st.search_results.empty() ? "Поиск" : ("Поиск · " + std::to_string(st.search_results.size()));
    const char* tab_ids[3] = {"playlists", "queue", "search"};
    std::string tab_labels[3] = {"Плейлисты", q_lbl, s_lbl};

    for (int i = 0; i < 3; ++i) {
        float bx = x + pad + 2.0f + i * tab_w;
        bool active = (ts.tab == tab_ids[i]);
        float ht = step_anim(tile_id + ":tab:" + std::to_string(i), hit_rect(hx, hy, bx, ty, tab_w, btn_sz), dt, any_anim);
        if (active) {
            v_grad_rr(draw, bx, ty + 2.0f, tab_w, btn_sz - 4.0f, 7.0f,
                      col(lerp_argb(pal.accent_top, pal.accent_hover, ht)),
                      col(lerp_argb(pal.accent_bot, pal.accent_top, ht)), false);
        } else if (ht > 0.01f) {
            draw->fill_rounded_rect(draw->internal_ctx, bx, ty + 2.0f, tab_w, btn_sz - 4.0f, 7.0f,
                                    col(with_alpha(0x00FFFFFF, static_cast<uint8_t>(std::lround(ht * 28.0f)))));
        }
        uint32_t tc = active ? 0xFFFFFFFF : lerp_argb(pal.text_secondary, pal.text_primary, ht);
        draw->draw_text(draw->internal_ctx, tab_labels[i].c_str(), bx + 2.0f, ty, tab_w - 4.0f, btn_sz,
                        11.0f, active ? 1 : 0, 0, 1, 1, col(tc));
        std::string target_tab = tab_ids[i];
        hits.push_back({bx, ty, tab_w, btn_sz, [this, tile_id, ts, target_tab](float, float) {
            TileState next = ts;
            next.tab = target_tab;
            next.scroll_offset = 0;
            settings_.set_tile_state(tile_id, next);
        }});
    }

    float ref_t = step_anim(tile_id + ":ref", hit_rect(hx, hy, ref_x, ty, btn_sz, btn_sz), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, ref_x, ty, btn_sz, btn_sz, 8.0f,
                            col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, ref_t)));
    draw->stroke_rounded_rect(draw->internal_ctx, ref_x, ty, btn_sz, btn_sz, 8.0f, 0.9f,
                              col(lerp_argb(pal.border_hair, pal.border_hover, ref_t)));
    draw_icon_refresh(draw, ref_x + btn_sz * 0.5f, ty + btn_sz * 0.5f, 14.0f,
                      col(lerp_argb(pal.text_secondary, pal.text_primary, ref_t)));
    hits.push_back({ref_x, ty, btn_sz, btn_sz, [this](float, float) { engine_.refresh_playlists(); }});

    float content_y = ty + btn_sz + 10.0f;
    float content_h = (y + h - pad) - content_y;

    float add_t = step_anim(tile_id + ":add", hit_rect(hx, hy, add_x, ty, btn_sz, btn_sz), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, add_x, ty, btn_sz, btn_sz, 8.0f,
                            col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, add_t)));
    draw->stroke_rounded_rect(draw->internal_ctx, add_x, ty, btn_sz, btn_sz, 8.0f, 0.9f,
                              col(lerp_argb(pal.border_hair, pal.border_hover, add_t)));
    draw_icon_plus(draw, add_x + btn_sz * 0.5f, ty + btn_sz * 0.5f, 14.0f,
                   col(lerp_argb(pal.text_secondary, pal.text_primary, add_t)));
    std::string cur_tab = ts.tab;
    float field_x_btn = x + pad;
    float field_w_btn = w - pad * 2.0f;
    float field_y_btn = content_y;
    hits.push_back({add_x, ty, btn_sz, btn_sz, [this, cur_tab, field_x_btn, field_y_btn, field_w_btn](float lx, float ly) {
        if (cur_tab == "playlists") {
            engine_.show_add_playlist_dialog();
        } else {
            POINT pt{};
            GetCursorPos(&pt);
            float dpi_scale = 1.0f;
            if (HWND hw = WindowFromPoint(pt)) {
                UINT dpi = GetDpiForWindow(hw);
                if (dpi > 0) dpi_scale = static_cast<float>(dpi) / 96.0f;
            }
            int screen_x = static_cast<int>(std::round(pt.x + (field_x_btn - lx) * dpi_scale));
            int screen_y = static_cast<int>(std::round(pt.y + (field_y_btn - ly) * dpi_scale));
            int sw = static_cast<int>(std::round(field_w_btn * dpi_scale));
            int sh = static_cast<int>(std::round(32.0f * dpi_scale));
            if (cur_tab == "queue") engine_.show_inline_queue_input(screen_x, screen_y, sw, sh);
            else engine_.show_inline_search(screen_x, screen_y, sw, sh);
        }
    }});

    if (content_h < 32.0f) {
        clear_hover_scroll_for_tile(tile_id);
        engine_.clear_queue_drop_zone();
        return;
    }

    if (ts.tab != "queue") {
        engine_.clear_queue_drop_zone();
    }

    if (ts.tab == "search") {
        float sb_x = x + pad;
        float sb_w = w - pad * 2.0f;
        float sb_h = 32.0f;
        float sb_t = step_anim(tile_id + ":sbox", hit_rect(hx, hy, sb_x, content_y, sb_w, sb_h), dt, any_anim);
        draw->fill_rounded_rect(draw->internal_ctx, sb_x, content_y, sb_w, sb_h, 9.0f,
                                col(lerp_argb(pal.surface_dock, 0xE01A1A22, sb_t)));
        draw->stroke_rounded_rect(draw->internal_ctx, sb_x, content_y, sb_w, sb_h, 9.0f, 1.0f,
                                  col(lerp_argb(pal.border_hair, with_alpha(pal.accent_top, 195), sb_t)));
        draw_icon_search(draw, sb_x + 15.0f, content_y + sb_h * 0.5f, 13.5f,
                         col(lerp_argb(pal.text_muted, pal.text_primary, sb_t)));
        std::string s_txt = st.last_search_query.empty() ? "Поиск или ссылка YouTube / YT Music..." : st.last_search_query;
        draw->draw_text(draw->internal_ctx, s_txt.c_str(), sb_x + 28.0f, content_y, sb_w - 86.0f, sb_h,
                        11.5f, 0, 0, 0, 1, col(st.last_search_query.empty() ? pal.text_muted : pal.text_primary));
        v_grad_rr(draw, sb_x + sb_w - 56.0f, content_y + 3.0f, 53.0f, sb_h - 6.0f, 7.0f,
                  col(lerp_argb(pal.accent_top, pal.accent_hover, sb_t)), col(pal.accent_bot), false);
        draw->draw_text(draw->internal_ctx, "Найти", sb_x + sb_w - 56.0f, content_y + 3.0f, 53.0f, sb_h - 6.0f,
                        11.0f, 1, 0, 1, 1, col(0xFFFFFFFF));

        hits.push_back({sb_x, content_y, sb_w, sb_h, [this, sb_x, content_y, sb_w, sb_h](float lx, float ly) {
            POINT pt{};
            GetCursorPos(&pt);
            float dpi_scale = 1.0f;
            if (HWND hw = WindowFromPoint(pt)) {
                UINT dpi = GetDpiForWindow(hw);
                if (dpi > 0) dpi_scale = static_cast<float>(dpi) / 96.0f;
            }
            int screen_x = static_cast<int>(std::round(pt.x + (sb_x - lx) * dpi_scale));
            int screen_y = static_cast<int>(std::round(pt.y + (content_y - ly) * dpi_scale));
            engine_.show_inline_search(screen_x, screen_y,
                                       static_cast<int>(std::round(sb_w * dpi_scale)),
                                       static_cast<int>(std::round(sb_h * dpi_scale)));
        }});
        content_y += sb_h + 8.0f;
        content_h -= sb_h + 8.0f;
    } else if (ts.tab == "queue") {
        float qb_x = x + pad;
        float qb_w = w - pad * 2.0f;
        float qb_h = 32.0f;
        engine_.update_queue_drop_zone(tile_w, tile_h, qb_x, content_y, qb_w, qb_h);
        bool drop_hov = engine_.is_queue_drop_hovered();
        float qb_t = step_anim(tile_id + ":qaddbar", drop_hov || hit_rect(hx, hy, qb_x, content_y, qb_w, qb_h), dt, any_anim);
        uint32_t bg_c = drop_hov ? pal.emerald_soft : lerp_argb(pal.surface_dock, 0xE01A1A22, qb_t);
        uint32_t brd_c = drop_hov ? pal.emerald : lerp_argb(pal.border_hair, with_alpha(pal.emerald, 200), qb_t);
        draw->fill_rounded_rect(draw->internal_ctx, qb_x, content_y, qb_w, qb_h, 9.0f, col(bg_c));
        draw->stroke_rounded_rect(draw->internal_ctx, qb_x, content_y, qb_w, qb_h, 9.0f, drop_hov ? 1.5f : 1.0f, col(brd_c));
        draw_icon_plus(draw, qb_x + 15.0f, content_y + qb_h * 0.5f, 13.0f,
                       col(drop_hov ? pal.emerald : lerp_argb(pal.emerald, 0xFFFFFFFF, qb_t)));
        const char* q_placeholder = drop_hov
            ? "Отпустите видео, чтобы добавить в очередь"
            : "Ссылка, название или перетащите видео...";
        draw->draw_text(draw->internal_ctx, q_placeholder,
                        qb_x + 28.0f, content_y, qb_w - 36.0f, qb_h,
                        11.2f, drop_hov ? 1 : 0, 0, 0, 1,
                        col(drop_hov ? 0xFFFFFFFF : lerp_argb(pal.text_muted, pal.text_primary, qb_t)));
        hits.push_back({qb_x, content_y, qb_w, qb_h, [this, qb_x, content_y, qb_w, qb_h](float lx, float ly) {
            POINT pt{};
            GetCursorPos(&pt);
            float dpi_scale = 1.0f;
            if (HWND hw = WindowFromPoint(pt)) {
                UINT dpi = GetDpiForWindow(hw);
                if (dpi > 0) dpi_scale = static_cast<float>(dpi) / 96.0f;
            }
            int screen_x = static_cast<int>(std::round(pt.x + (qb_x - lx) * dpi_scale));
            int screen_y = static_cast<int>(std::round(pt.y + (content_y - ly) * dpi_scale));
            engine_.show_inline_queue_input(screen_x, screen_y,
                                            static_cast<int>(std::round(qb_w * dpi_scale)),
                                            static_cast<int>(std::round(qb_h * dpi_scale)));
        }});
        content_y += qb_h + 7.0f;
        content_h -= qb_h + 7.0f;
    } else if (ts.tab == "playlists" && !st.browsing_playlist_id.empty()) {
        float bh_x = x + pad;
        float bh_w = w - pad * 2.0f;
        float bh_h = 30.0f;
        draw->fill_rounded_rect(draw->internal_ctx, bh_x, content_y, bh_w, bh_h, 9.0f, col(pal.surface_dock));
        draw->stroke_rounded_rect(draw->internal_ctx, bh_x, content_y, bh_w, bh_h, 9.0f, 0.8f, col(0x18FFFFFF));

        float back_t = step_anim(tile_id + ":plbk", hit_rect(hx, hy, bh_x + 3.0f, content_y + 3.0f, 26.0f, 24.0f), dt, any_anim);
        draw->fill_rounded_rect(draw->internal_ctx, bh_x + 3.0f, content_y + 3.0f, 26.0f, 24.0f, 7.0f,
                                col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, back_t)));
        draw_icon_back(draw, bh_x + 16.0f, content_y + 15.0f, 13.0f,
                       col(lerp_argb(pal.text_secondary, 0xFFFFFFFF, back_t)));
        hits.push_back({bh_x + 3.0f, content_y + 3.0f, 26.0f, 24.0f, [this, tile_id](float, float) {
            settings_.set_tile_scroll(tile_id, 0);
            engine_.close_playlist_browser();
        }});

        float all_w = 64.0f;
        float all_x = bh_x + bh_w - all_w - 3.0f;
        float all_t = step_anim(tile_id + ":plall", hit_rect(hx, hy, all_x, content_y + 3.0f, all_w, 24.0f), dt, any_anim);
        v_grad_rr(draw, all_x, content_y + 3.0f, all_w, 24.0f, 7.0f,
                  col(lerp_argb(pal.accent_top, pal.accent_hover, all_t)), col(pal.accent_bot), false);
        draw->draw_text(draw->internal_ctx, "+ Все", all_x, content_y + 3.0f, all_w, 24.0f,
                        10.8f, 1, 0, 1, 1, col(0xFFFFFFFF));
        std::string cur_pid = st.browsing_playlist_id;
        hits.push_back({all_x, content_y + 3.0f, all_w, 24.0f, [this, cur_pid](float, float) {
            engine_.add_playlist_to_queue(cur_pid, false);
        }});

        std::string hdr_title = st.browsing_playlist_title;
        if (!st.playlist_tracks.empty()) {
            hdr_title += " (" + std::to_string(st.playlist_tracks.size()) + ")";
        }
        draw->draw_text(draw->internal_ctx, hdr_title.c_str(),
                        bh_x + 34.0f, content_y, std::max(40.0f, all_x - (bh_x + 38.0f)), bh_h,
                        11.5f, 1, 0, 0, 1, col(pal.text_primary));

        content_y += bh_h + 7.0f;
        content_h -= bh_h + 7.0f;
    }

    float row_h = 42.0f;
    float row_gap = 5.0f;
    int max_rows = std::max(1, static_cast<int>((content_h + row_gap) / (row_h + row_gap)));
    float img_op = overlay_open_.load() ? 1.0f : (static_cast<float>(hidden_opacity_.load()) / 100.0f);

    // Allow smooth mouse-wheel scrolling anywhere over the library panel!
    bool over_list_area = overlay_open_.load() && hit_rect(hx, hy, x, y, w, h);
    auto update_hover_scroll_state = [&](int total_items) {
        if (over_list_area && total_items > max_rows) {
            uint64_t now = GetTickCount64();
            std::lock_guard<std::mutex> lk(hover_list_mtx_);
            hovered_list_.tile_id = tile_id;
            hovered_list_.total_items = total_items;
            hovered_list_.max_rows = max_rows;
            hovered_list_.last_seen_tick = now;
            hovered_last_tick_atomic_.store(now);
            list_hovered_atomic_.store(true);
        } else {
            clear_hover_scroll_for_tile(tile_id);
        }
    };

    auto draw_scroll_controls = [&](int total_items, int offset) {
        if (total_items <= max_rows) return;
        int max_off = std::max(0, total_items - max_rows);
        float sx = x + w - pad - 20.0f;
        float bh = 22.0f;
        float ut = step_anim(tile_id + ":scup", hit_rect(hx, hy, sx, content_y, 20.0f, bh), dt, any_anim);
        draw->fill_rounded_rect(draw->internal_ctx, sx, content_y, 20.0f, bh, 7.0f,
                                col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, ut)));
        draw_icon_chevron(draw, sx + 10.0f, content_y + bh * 0.5f, 11.0f, true,
                          col(offset > 0 ? pal.text_primary : pal.text_muted));
        hits.push_back({sx, content_y, 20.0f, bh, [this, tile_id, offset](float, float) {
            settings_.set_tile_scroll(tile_id, std::max(0, offset - 2));
        }});

        float track_top = content_y + bh + 5.0f;
        float track_bot = content_y + content_h - bh - 5.0f;
        float track_h = track_bot - track_top;
        if (track_h >= 16.0f) {
            float tx = sx + 8.0f;
            draw->fill_rounded_rect(draw->internal_ctx, tx, track_top, 4.0f, track_h, 2.0f, col(0x22FFFFFF));
            float ratio = static_cast<float>(max_rows) / static_cast<float>(total_items);
            float thumb_h = std::clamp(track_h * ratio, 14.0f, track_h);
            float frac = (max_off > 0) ? (static_cast<float>(offset) / static_cast<float>(max_off)) : 0.0f;
            float thumb_y = track_top + (track_h - thumb_h) * frac;
            draw->fill_rounded_rect(draw->internal_ctx, tx, thumb_y, 4.0f, thumb_h, 2.0f,
                                    col(over_list_area ? pal.accent_top : 0x77FFFFFF));
        }

        float dy = content_y + content_h - bh;
        float dt_h = step_anim(tile_id + ":scdn", hit_rect(hx, hy, sx, dy, 20.0f, bh), dt, any_anim);
        draw->fill_rounded_rect(draw->internal_ctx, sx, dy, 20.0f, bh, 7.0f,
                                col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, dt_h)));
        draw_icon_chevron(draw, sx + 10.0f, dy + bh * 0.5f, 11.0f, false,
                          col(offset + max_rows < total_items ? pal.text_primary : pal.text_muted));
        hits.push_back({sx, dy, 20.0f, bh, [this, tile_id, offset, max_off](float, float) {
            settings_.set_tile_scroll(tile_id, std::min(max_off, offset + 2));
        }});
    };

    if (ts.tab == "playlists") {
        if (!st.browsing_playlist_id.empty()) {
            update_hover_scroll_state(static_cast<int>(st.playlist_tracks.size()));
            if (st.is_loading_playlist_tracks) {
                draw->draw_text(draw->internal_ctx, "Загрузка треков плейлиста...", x + pad, content_y + content_h * 0.28f,
                                w - pad * 2.0f, 22.0f, 12.5f, 1, 0, 1, 1, col(pal.text_secondary));
                return;
            }
            if (st.playlist_tracks.empty()) {
                draw->draw_text(draw->internal_ctx, "Треки не найдены", x + pad, content_y + content_h * 0.28f,
                                w - pad * 2.0f, 22.0f, 12.5f, 1, 0, 1, 1, col(pal.text_secondary));
                draw->draw_text(draw->internal_ctx, "Нажмите «←» чтобы вернуться к плейлистам", x + pad, content_y + content_h * 0.28f + 22.0f,
                                w - pad * 2.0f, 18.0f, 10.5f, 0, 0, 1, 1, col(pal.text_muted));
                return;
            }

            int total = static_cast<int>(st.playlist_tracks.size());
            int offset = std::clamp(ts.scroll_offset, 0, std::max(0, total - max_rows));
            float list_w = (total > max_rows) ? (w - pad * 2.0f - 26.0f) : (w - pad * 2.0f);
            draw_scroll_controls(total, offset);

            for (int i = 0; i < max_rows && (offset + i) < total; ++i) {
                const auto& tr = st.playlist_tracks[offset + i];
                float ry = content_y + i * (row_h + row_gap);
                float rt = step_anim(tile_id + ":ptr:" + std::to_string(i), hit_rect(hx, hy, x + pad, ry, list_w, row_h), dt, any_anim);
                draw->fill_rounded_rect(draw->internal_ctx, x + pad, ry, list_w, row_h, 10.0f,
                                        col(lerp_argb(pal.surface_row, pal.ctrl_hover, rt)));
                draw->stroke_rounded_rect(draw->internal_ctx, x + pad, ry, list_w, row_h, 10.0f, 0.8f,
                                          col(lerp_argb(0x12FFFFFF, pal.border_hover, rt)));

                float thumb_x = x + pad + 6.0f;
                ArtworkEntry pt_art = !tr.thumbnail_url.empty() ? artwork_.get_or_fetch(tr.thumbnail_url) : ArtworkEntry{};
                if (pt_art.loaded && pt_art.bgra && !pt_art.bgra->empty() && pt_art.image_id != 0 && draw->draw_bgra_image) {
                    draw->draw_bgra_image(draw->internal_ctx, pt_art.image_id, pt_art.bgra->data(), pt_art.img_w, pt_art.img_h,
                                          thumb_x, ry + 6.0f, 30.0f, 30.0f, 7.0f, img_op);
                    draw->stroke_rounded_rect(draw->internal_ctx, thumb_x, ry + 6.0f, 30.0f, 30.0f, 7.0f, 0.8f, col(0x28FFFFFF));
                    if (rt > 0.05f) {
                        uint8_t sc_a = static_cast<uint8_t>(std::lround(rt * 155.0f));
                        draw->fill_rounded_rect(draw->internal_ctx, thumb_x, ry + 6.0f, 30.0f, 30.0f, 7.0f, col(with_alpha(0x00000000, sc_a)));
                        draw_icon_play(draw, thumb_x + 15.0f, ry + 21.0f, 11.5f, col(0xFFFFFFFF));
                    }
                } else {
                    draw->fill_rounded_rect(draw->internal_ctx, thumb_x, ry + 6.0f, 30.0f, 30.0f, 7.0f, col(pal.accent_soft));
                    draw_icon_play(draw, thumb_x + 15.0f, ry + 21.0f, 11.0f, col(pal.accent_top));
                }

                float qadd_x = x + pad + list_w - 29.0f;
                float qat = step_anim(tile_id + ":ptrq:" + std::to_string(i), hit_rect(hx, hy, qadd_x, ry + 8.0f, 25.0f, 25.0f), dt, any_anim);
                draw->fill_rounded_rect(draw->internal_ctx, qadd_x, ry + 8.0f, 25.0f, 25.0f, 7.0f,
                                        col(lerp_argb(pal.emerald_soft, pal.emerald, qat)));
                draw_icon_plus(draw, qadd_x + 12.5f, ry + 20.5f, 12.0f,
                               col(lerp_argb(pal.emerald, 0xFFFFFFFF, qat)));

                float dur_w = 38.0f;
                float text_x = thumb_x + 36.0f;
                float tw = std::max(40.0f, (qadd_x - dur_w - 4.0f) - text_x);
                draw->draw_text(draw->internal_ctx, tr.title.c_str(), text_x, ry + 5.0f, tw, 18.0f,
                                12.0f, 1, 0, 0, 1, col(lerp_argb(pal.text_primary, 0xFFFFFFFF, rt)));
                draw->draw_text(draw->internal_ctx, tr.artist.c_str(), text_x, ry + 22.0f, tw, 15.0f,
                                10.0f, 0, 0, 0, 1, col(pal.text_muted));
                draw->draw_text(draw->internal_ctx, tr.duration.c_str(), qadd_x - dur_w - 2.0f, ry, dur_w, row_h,
                                10.2f, 0, 1, 1, 1, col(pal.text_muted));

                std::string vid = !tr.video_id.empty() ? tr.video_id : tr.url;
                hits.push_back({qadd_x, ry + 8.0f, 25.0f, 25.0f, [this, vid](float, float) {
                    engine_.add_track_to_queue_by_url(vid, false);
                }});
                hits.push_back({x + pad, ry, std::max(40.0f, qadd_x - (x + pad) - 2.0f), row_h, [this, vid](float, float) {
                    engine_.play_track_by_url(vid);
                }});
            }
            return;
        }

        auto playlists = settings_.build_merged_playlists(st.account_playlists);
        int total = static_cast<int>(playlists.size());
        update_hover_scroll_state(total);

        if (playlists.empty()) {
            float cy = content_y + content_h * 0.16f;
            float cx = x + w * 0.5f;
            v_circle(draw, cx, cy + 14.0f, 18.0f, col(pal.ctrl_idle));
            draw_icon_library(draw, cx, cy + 14.0f, 15.0f, col(pal.text_muted));
            if (!st.is_signed_in) {
                draw->draw_text(draw->internal_ctx, "Войдите в YouTube Music", x + pad, cy + 38.0f,
                                w - pad * 2.0f, 20.0f, 12.5f, 1, 0, 1, 1, col(pal.text_primary));
                draw->draw_text(draw->internal_ctx, "Чтобы загрузить ваши плейлисты из аккаунта", x + pad, cy + 58.0f,
                                w - pad * 2.0f, 18.0f, 10.5f, 0, 0, 1, 1, col(pal.text_muted));
                float bw = 110.0f, bh_b = 28.0f;
                float bx_b = cx - bw * 0.5f, by_b = cy + 84.0f;
                if (by_b + bh_b <= content_y + content_h) {
                    float bt = step_anim(tile_id + ":pl_sign", hit_rect(hx, hy, bx_b, by_b, bw, bh_b), dt, any_anim);
                    v_grad_rr(draw, bx_b, by_b, bw, bh_b, 9.0f,
                              col(lerp_argb(pal.accent_top, pal.accent_hover, bt)), col(pal.accent_bot), false);
                    draw->draw_text(draw->internal_ctx, "Войти", bx_b, by_b, bw, bh_b, 11.5f, 1, 0, 1, 1, col(0xFFFFFFFF));
                    hits.push_back({bx_b, by_b, bw, bh_b, [this](float, float) { engine_.show_panel(true); }});
                }
            } else {
                draw->draw_text(draw->internal_ctx, "Загрузка плейлистов аккаунта...", x + pad, cy + 38.0f,
                                w - pad * 2.0f, 20.0f, 12.5f, 1, 0, 1, 1, col(pal.text_secondary));
                draw->draw_text(draw->internal_ctx, "Нажмите ⟳ для обновления из YouTube Music", x + pad, cy + 58.0f,
                                w - pad * 2.0f, 18.0f, 10.5f, 0, 0, 1, 1, col(pal.text_muted));
            }
            return;
        }

        int offset = std::clamp(ts.scroll_offset, 0, std::max(0, total - max_rows));
        float list_w = (total > max_rows) ? (w - pad * 2.0f - 26.0f) : (w - pad * 2.0f);
        draw_scroll_controls(total, offset);

        for (int i = 0; i < max_rows && (offset + i) < total; ++i) {
            const auto& pl = playlists[offset + i];
            float ry = content_y + i * (row_h + row_gap);
            bool active = (!st.playlist_id.empty() && iequals_ascii(pl.id, st.playlist_id));
            float rt = step_anim(tile_id + ":pl:" + std::to_string(i), hit_rect(hx, hy, x + pad, ry, list_w, row_h), dt, any_anim);

            uint32_t base_bg = active ? with_alpha(pal.accent_top, 38) : pal.surface_row;
            uint32_t hov_bg  = active ? with_alpha(pal.accent_top, 56) : pal.ctrl_hover;
            draw->fill_rounded_rect(draw->internal_ctx, x + pad, ry, list_w, row_h, 10.0f, col(lerp_argb(base_bg, hov_bg, rt)));
            uint32_t brd = active ? with_alpha(pal.accent_top, 160) : lerp_argb(0x12FFFFFF, pal.border_hover, rt);
            draw->stroke_rounded_rect(draw->internal_ctx, x + pad, ry, list_w, row_h, 10.0f, 0.9f, col(brd));

            if (active) {
                draw->fill_rounded_rect(draw->internal_ctx, x + pad + 2.5f, ry + 9.0f, 3.0f, row_h - 18.0f, 1.5f, col(pal.accent_top));
            }

            float bx = x + pad + (active ? 10.0f : 7.0f);
            ArtworkEntry pl_art = !pl.thumbnail_url.empty() ? artwork_.get_or_fetch(pl.thumbnail_url) : ArtworkEntry{};
            if (pl_art.loaded && pl_art.bgra && !pl_art.bgra->empty() && pl_art.image_id != 0 && draw->draw_bgra_image) {
                draw->draw_bgra_image(draw->internal_ctx, pl_art.image_id, pl_art.bgra->data(), pl_art.img_w, pl_art.img_h,
                                      bx, ry + 6.0f, 30.0f, 30.0f, 7.0f, img_op);
                draw->stroke_rounded_rect(draw->internal_ctx, bx, ry + 6.0f, 30.0f, 30.0f, 7.0f, 0.8f, col(0x28FFFFFF));
            } else {
                uint32_t badge_bg = pal.accent_soft;
                uint32_t badge_fg = pal.accent_top;
                if (pl.badge == "liked")       { badge_bg = 0x30FF2E55; badge_fg = 0xFFFF4D6E; }
                else if (pl.badge == "custom") { badge_bg = 0x30A855F7; badge_fg = 0xFFD8B4FE; }
                draw->fill_rounded_rect(draw->internal_ctx, bx, ry + 6.0f, 30.0f, 30.0f, 8.0f, col(badge_bg));
                draw_badge_icon(draw, pl.badge, bx + 15.0f, ry + 21.0f, 14.0f, col(badge_fg));
            }

            float right_btns_w = pl.is_custom ? 112.0f : 86.0f;
            float tx = bx + 38.0f;
            float tw = std::max(40.0f, (x + pad + list_w - right_btns_w - 4.0f) - tx);
            draw->draw_text(draw->internal_ctx, pl.title.c_str(), tx, ry + 5.0f, tw, 18.0f,
                            12.0f, 1, 0, 0, 1, col(lerp_argb(pal.text_primary, 0xFFFFFFFF, rt)));
            draw->draw_text(draw->internal_ctx, pl.subtitle.c_str(), tx, ry + 22.0f, tw, 15.0f,
                            10.0f, 0, 0, 0, 1, col(pal.text_muted));

            float rx_btn = x + pad + list_w - 28.0f;
            if (pl.is_custom) {
                float del_x = rx_btn;
                float dlt = step_anim(tile_id + ":pldl:" + std::to_string(i), hit_rect(hx, hy, del_x, ry + 8.5f, 24.0f, 24.0f), dt, any_anim);
                draw->fill_rounded_rect(draw->internal_ctx, del_x, ry + 8.5f, 24.0f, 24.0f, 7.0f,
                                        col(lerp_argb(pal.coral_soft, pal.coral, dlt)));
                draw_icon_close(draw, del_x + 12.0f, ry + 20.5f, 11.5f,
                                col(lerp_argb(pal.coral, 0xFFFFFFFF, dlt)));
                std::string pl_id = pl.id;
                hits.push_back({del_x, ry + 8.5f, 24.0f, 24.0f, [this, pl_id](float, float) {
                    settings_.remove_custom_playlist(pl_id);
                }});
                rx_btn -= 27.0f;
            }

            // Shuffle playlist button
            float shuf_x = rx_btn;
            float sht = step_anim(tile_id + ":plsh:" + std::to_string(i), hit_rect(hx, hy, shuf_x, ry + 8.5f, 24.0f, 24.0f), dt, any_anim);
            draw->fill_rounded_rect(draw->internal_ctx, shuf_x, ry + 8.5f, 24.0f, 24.0f, 7.0f,
                                    col(lerp_argb(0x0025252E, pal.accent_top, sht)));
            draw_icon_shuffle(draw, shuf_x + 12.0f, ry + 20.5f, 12.5f,
                              col(lerp_argb(pal.text_muted, 0xFFFFFFFF, std::max(sht, rt * 0.5f))));
            std::string pl_url = pl.url;
            hits.push_back({shuf_x, ry + 8.5f, 24.0f, 24.0f, [this, pl_url](float, float) {
                engine_.open_playlist(pl_url, true);
            }});
            rx_btn -= 27.0f;

            // Add whole playlist to queue button (+)
            float qadd_x = rx_btn;
            float qat = step_anim(tile_id + ":plqa:" + std::to_string(i), hit_rect(hx, hy, qadd_x, ry + 8.5f, 24.0f, 24.0f), dt, any_anim);
            draw->fill_rounded_rect(draw->internal_ctx, qadd_x, ry + 8.5f, 24.0f, 24.0f, 7.0f,
                                    col(lerp_argb(0x0025252E, pal.emerald, qat)));
            draw_icon_plus(draw, qadd_x + 12.0f, ry + 20.5f, 12.0f,
                           col(lerp_argb(pal.text_muted, 0xFFFFFFFF, std::max(qat, rt * 0.55f))));
            std::string pl_id_q = pl.id;
            hits.push_back({qadd_x, ry + 8.5f, 24.0f, 24.0f, [this, pl_id_q](float, float) {
                engine_.add_playlist_to_queue(pl_id_q, false);
            }});
            rx_btn -= 27.0f;

            // Browse tracks inside playlist button (≡)
            float brw_x = rx_btn;
            float brt = step_anim(tile_id + ":plbr:" + std::to_string(i), hit_rect(hx, hy, brw_x, ry + 8.5f, 24.0f, 24.0f), dt, any_anim);
            draw->fill_rounded_rect(draw->internal_ctx, brw_x, ry + 8.5f, 24.0f, 24.0f, 7.0f,
                                    col(lerp_argb(0x0025252E, pal.ctrl_hover, brt)));
            draw_icon_library(draw, brw_x + 12.0f, ry + 20.5f, 12.5f,
                              col(lerp_argb(pal.text_muted, 0xFFFFFFFF, std::max(brt, rt * 0.55f))));
            std::string pl_title_b = pl.title;
            hits.push_back({brw_x, ry + 8.5f, 24.0f, 24.0f, [this, tile_id, pl_id_q, pl_title_b](float, float) {
                settings_.set_tile_scroll(tile_id, 0);
                engine_.browse_playlist_tracks(pl_id_q, pl_title_b);
            }});

            hits.push_back({x + pad, ry, std::max(40.0f, brw_x - (x + pad) - 2.0f), row_h, [this, pl_url](float, float) {
                engine_.open_playlist(pl_url, false);
            }});
        }
    } else if (ts.tab == "queue") {
        update_hover_scroll_state(static_cast<int>(st.queue.size()));
        if (st.queue.empty()) {
            float cy = content_y + content_h * 0.24f;
            float cx = x + w * 0.5f;
            v_circle(draw, cx, cy + 12.0f, 20.0f, col(pal.ctrl_idle));
            draw_icon_library(draw, cx, cy + 12.0f, 16.0f, col(pal.text_muted));
            draw->draw_text(draw->internal_ctx, "Очередь пуста", x + pad, cy + 40.0f,
                            w - pad * 2.0f, 20.0f, 12.5f, 1, 0, 1, 1, col(pal.text_secondary));
            draw->draw_text(draw->internal_ctx, "Выберите плейлист или найдите трек", x + pad, cy + 60.0f,
                            w - pad * 2.0f, 18.0f, 10.5f, 0, 0, 1, 1, col(pal.text_muted));
        } else {
            int total = static_cast<int>(st.queue.size());
            int offset = std::clamp(ts.scroll_offset, 0, std::max(0, total - max_rows));
            float list_w = (total > max_rows) ? (w - pad * 2.0f - 26.0f) : (w - pad * 2.0f);
            draw_scroll_controls(total, offset);

            for (int i = 0; i < max_rows && (offset + i) < total; ++i) {
                const auto& tr = st.queue[offset + i];
                float ry = content_y + i * (row_h + row_gap);
                float rt = step_anim(tile_id + ":q:" + std::to_string(i), hit_rect(hx, hy, x + pad, ry, list_w, row_h), dt, any_anim);
                uint32_t bg = tr.is_selected ? with_alpha(pal.accent_top, 38) : pal.surface_row;
                uint32_t hbg = tr.is_selected ? with_alpha(pal.accent_top, 56) : pal.ctrl_hover;
                draw->fill_rounded_rect(draw->internal_ctx, x + pad, ry, list_w, row_h, 10.0f, col(lerp_argb(bg, hbg, rt)));
                if (tr.is_selected) {
                    draw->fill_rounded_rect(draw->internal_ctx, x + pad + 2.5f, ry + 9.0f, 3.0f, row_h - 18.0f, 1.5f, col(pal.accent_top));
                }

                float thumb_x = x + pad + (tr.is_selected ? 10.0f : 7.0f);
                ArtworkEntry q_art = !tr.thumbnail_url.empty() ? artwork_.get_or_fetch(tr.thumbnail_url) : ArtworkEntry{};
                if (q_art.loaded && q_art.bgra && !q_art.bgra->empty() && q_art.image_id != 0 && draw->draw_bgra_image) {
                    draw->draw_bgra_image(draw->internal_ctx, q_art.image_id, q_art.bgra->data(), q_art.img_w, q_art.img_h,
                                          thumb_x, ry + 6.0f, 30.0f, 30.0f, 7.0f, img_op);
                    draw->stroke_rounded_rect(draw->internal_ctx, thumb_x, ry + 6.0f, 30.0f, 30.0f, 7.0f, 0.8f, col(0x28FFFFFF));
                    if (tr.is_selected || rt > 0.05f) {
                        uint8_t sc_a = tr.is_selected ? 150 : static_cast<uint8_t>(std::lround(rt * 150.0f));
                        draw->fill_rounded_rect(draw->internal_ctx, thumb_x, ry + 6.0f, 30.0f, 30.0f, 7.0f, col(with_alpha(0x00000000, sc_a)));
                        draw_icon_play(draw, thumb_x + 15.0f, ry + 21.0f, 11.0f, col(tr.is_selected ? pal.accent_top : 0xFFFFFFFF));
                    }
                } else if (tr.is_selected) {
                    draw_icon_play(draw, thumb_x + 14.0f, ry + row_h * 0.5f, 11.0f, col(pal.accent_top));
                } else {
                    std::string num = std::to_string(offset + i + 1);
                    draw->draw_text(draw->internal_ctx, num.c_str(), thumb_x, ry, 28.0f, row_h,
                                    10.5f, 0, 1, 1, 1, col(lerp_argb(pal.text_muted, pal.text_primary, rt)));
                }

                float rem_x = x + pad + list_w - 28.0f;
                float rmt = step_anim(tile_id + ":qrm:" + std::to_string(i), hit_rect(hx, hy, rem_x, ry + 8.5f, 24.0f, 24.0f), dt, any_anim);
                draw->fill_rounded_rect(draw->internal_ctx, rem_x, ry + 8.5f, 24.0f, 24.0f, 7.0f,
                                        col(lerp_argb(0x0025252E, pal.coral, rmt)));
                draw_icon_close(draw, rem_x + 12.0f, ry + 20.5f, 11.5f,
                                col(lerp_argb(pal.text_muted, 0xFFFFFFFF, std::max(rmt, rt * 0.5f))));

                float dur_w = 38.0f;
                float text_x = thumb_x + 36.0f;
                float tw = std::max(40.0f, (rem_x - dur_w - 4.0f) - text_x);
                draw->draw_text(draw->internal_ctx, tr.title.c_str(), text_x, ry + 5.0f, tw, 18.0f,
                                12.0f, 1, 0, 0, 1, col(tr.is_selected ? 0xFFFFFFFF : lerp_argb(pal.text_primary, 0xFFFFFFFF, rt)));
                draw->draw_text(draw->internal_ctx, tr.artist.c_str(), text_x, ry + 22.0f, tw, 15.0f,
                                10.0f, 0, 0, 0, 1, col(pal.text_muted));
                draw->draw_text(draw->internal_ctx, tr.duration.c_str(), rem_x - dur_w - 2.0f, ry, dur_w, row_h,
                                10.2f, 0, 1, 1, 1, col(pal.text_muted));

                int q_idx = tr.index;
                hits.push_back({rem_x, ry + 8.5f, 24.0f, 24.0f, [this, q_idx](float, float) {
                    engine_.remove_from_queue(q_idx);
                }});
                hits.push_back({x + pad, ry, std::max(40.0f, rem_x - (x + pad) - 2.0f), row_h, [this, q_idx](float, float) {
                    engine_.play_queue_index(q_idx);
                }});
            }
        }
    } else {
        update_hover_scroll_state(static_cast<int>(st.search_results.size()));
        if (st.is_searching) {
            std::string msg = "Ищем «" + st.last_search_query + "»";
            draw->draw_text(draw->internal_ctx, msg.c_str(), x + pad, content_y + content_h * 0.25f,
                            w - pad * 2.0f, 22.0f, 12.5f, 1, 0, 1, 1, col(pal.text_primary));
            draw->draw_text(draw->internal_ctx, "Загружаем результаты из YouTube Music...",
                            x + pad, content_y + content_h * 0.25f + 22.0f,
                            w - pad * 2.0f, 18.0f, 10.5f, 0, 0, 1, 1, col(pal.text_muted));
        } else if (st.search_results.empty()) {
            float cy = content_y + content_h * 0.20f;
            float cx = x + w * 0.5f;
            v_circle(draw, cx, cy + 12.0f, 18.0f, col(pal.ctrl_idle));
            draw_icon_search(draw, cx, cy + 12.0f, 15.0f, col(pal.text_muted));
            draw->draw_text(draw->internal_ctx, "Поиск YouTube Music", x + pad, cy + 38.0f,
                            w - pad * 2.0f, 20.0f, 12.5f, 1, 0, 1, 1, col(pal.text_secondary));
            draw->draw_text(draw->internal_ctx, "Кликните по строке выше и нажмите Enter", x + pad, cy + 58.0f,
                            w - pad * 2.0f, 18.0f, 10.5f, 0, 0, 1, 1, col(pal.text_muted));
        } else {
            int total = static_cast<int>(st.search_results.size());
            int offset = std::clamp(ts.scroll_offset, 0, std::max(0, total - max_rows));
            float list_w = (total > max_rows) ? (w - pad * 2.0f - 26.0f) : (w - pad * 2.0f);
            draw_scroll_controls(total, offset);

            for (int i = 0; i < max_rows && (offset + i) < total; ++i) {
                const auto& sr = st.search_results[offset + i];
                float ry = content_y + i * (row_h + row_gap);
                float rt = step_anim(tile_id + ":sr:" + std::to_string(i), hit_rect(hx, hy, x + pad, ry, list_w, row_h), dt, any_anim);
                draw->fill_rounded_rect(draw->internal_ctx, x + pad, ry, list_w, row_h, 10.0f,
                                        col(lerp_argb(pal.surface_row, pal.ctrl_hover, rt)));
                draw->stroke_rounded_rect(draw->internal_ctx, x + pad, ry, list_w, row_h, 10.0f, 0.8f,
                                          col(lerp_argb(0x12FFFFFF, pal.border_hover, rt)));

                float thumb_x = x + pad + 6.0f;
                float thumb_y = ry + 6.0f;
                float thumb_sz = 30.0f;
                ArtworkEntry sr_art = !sr.thumbnail_url.empty() ? artwork_.get_or_fetch(sr.thumbnail_url) : ArtworkEntry{};
                if (sr_art.loaded && sr_art.bgra && !sr_art.bgra->empty() && sr_art.image_id != 0 && draw->draw_bgra_image) {
                    draw->draw_bgra_image(draw->internal_ctx, sr_art.image_id, sr_art.bgra->data(), sr_art.img_w, sr_art.img_h,
                                          thumb_x, thumb_y, thumb_sz, thumb_sz, 7.0f, img_op);
                    draw->stroke_rounded_rect(draw->internal_ctx, thumb_x, thumb_y, thumb_sz, thumb_sz, 7.0f, 0.8f, col(0x28FFFFFF));
                    if (rt > 0.05f) {
                        uint8_t sc_a = static_cast<uint8_t>(std::lround(rt * 155.0f));
                        draw->fill_rounded_rect(draw->internal_ctx, thumb_x, thumb_y, thumb_sz, thumb_sz, 7.0f, col(with_alpha(0x00000000, sc_a)));
                        if (sr.item_type == "playlist") {
                            draw_icon_library(draw, thumb_x + thumb_sz * 0.5f, thumb_y + thumb_sz * 0.5f, 13.0f, col(0xFFFFFFFF));
                        } else {
                            draw_icon_play(draw, thumb_x + thumb_sz * 0.5f, thumb_y + thumb_sz * 0.5f, 12.0f, col(0xFFFFFFFF));
                        }
                    }
                } else {
                    draw->fill_rounded_rect(draw->internal_ctx, thumb_x, thumb_y, thumb_sz, thumb_sz, 7.0f, col(pal.accent_soft));
                    if (sr.item_type == "playlist") {
                        draw_icon_library(draw, thumb_x + thumb_sz * 0.5f, thumb_y + thumb_sz * 0.5f, 13.0f, col(pal.accent_top));
                    } else {
                        draw_icon_play(draw, thumb_x + thumb_sz * 0.5f, thumb_y + thumb_sz * 0.5f, 11.0f, col(pal.accent_top));
                    }
                }

                float qadd_x = x + pad + list_w - 28.0f;
                float qat = step_anim(tile_id + ":srq:" + std::to_string(i), hit_rect(hx, hy, qadd_x, ry + 8.5f, 24.0f, 24.0f), dt, any_anim);
                draw->fill_rounded_rect(draw->internal_ctx, qadd_x, ry + 8.5f, 24.0f, 24.0f, 7.0f,
                                        col(lerp_argb(0x0025252E, pal.emerald, qat)));
                draw_icon_plus(draw, qadd_x + 12.0f, ry + 20.5f, 12.0f,
                               col(lerp_argb(pal.text_muted, 0xFFFFFFFF, std::max(qat, rt * 0.55f))));

                float dur_w = 38.0f;
                float text_x = thumb_x + thumb_sz + 8.0f;
                float tw = std::max(40.0f, (qadd_x - dur_w - 4.0f) - text_x);
                draw->draw_text(draw->internal_ctx, sr.title.c_str(), text_x, ry + 5.0f, tw, 18.0f,
                                12.0f, 1, 0, 0, 1, col(lerp_argb(pal.text_primary, 0xFFFFFFFF, rt)));
                draw->draw_text(draw->internal_ctx, sr.artist.c_str(), text_x, ry + 22.0f, tw, 15.0f,
                                10.0f, 0, 0, 0, 1, col(pal.text_muted));
                draw->draw_text(draw->internal_ctx, sr.duration.c_str(), qadd_x - dur_w - 2.0f, ry, dur_w, row_h,
                                10.2f, 0, 1, 1, 1, col(pal.text_muted));

                int s_idx = offset + i;
                hits.push_back({qadd_x, ry + 8.5f, 24.0f, 24.0f, [this, s_idx](float, float) {
                    engine_.add_search_result_to_queue(s_idx, false);
                }});
                hits.push_back({x + pad, ry, std::max(40.0f, qadd_x - (x + pad) - 2.0f), row_h, [this, s_idx](float, float) {
                    engine_.play_search_result(s_idx);
                }});
            }
        }
    }
}

void WidgetsUi::render_studio(const OvergridDrawApi* draw, const Palette& pal,
                              const std::string& tile_id, const TileState& ts,
                              const PlayerState& st, const ArtworkEntry& art,
                              float w, float h, float hx, float hy, float dt, double now_sec,
                              bool& any_anim, std::vector<HitRegion>& hits) {
    auto col = [&](uint32_t c) { return scale_opacity(c); };

    draw->fill_rounded_rect(draw->internal_ctx, 0, 0, w, h, 14.0f, col(pal.canvas_base));
    uint32_t ambient = art.loaded ? art.accent_argb : pal.accent_top;
    v_grad_rr(draw, 0, 0, w, std::min(h * 0.52f, 180.0f), 14.0f,
              col(with_alpha(ambient, 34)), col(with_alpha(ambient, 0)), false);
    draw->stroke_rounded_rect(draw->internal_ctx, 0.5f, 0.5f, w - 1.0f, h - 1.0f, 14.0f, 1.0f, col(pal.border_hair));

    float pad = 14.0f;
    float hdr_h = 28.0f;
    float hdr_right = w - kHostCapsuleSafeRight - 4.0f;

    draw_ytm_emblem(draw, pad + 11.0f, pad + hdr_h * 0.5f, 10.5f, col(pal.accent_top), col(0xFFFFFFFF));
    float st_x = pad + 28.0f;
    float st_w = std::min(168.0f, std::max(84.0f, hdr_right - st_x - 160.0f));
    draw->fill_rounded_rect(draw->internal_ctx, st_x, pad + 2.0f, st_w, hdr_h - 4.0f, 12.0f, col(pal.surface_dock));
    draw->stroke_rounded_rect(draw->internal_ctx, st_x, pad + 2.0f, st_w, hdr_h - 4.0f, 12.0f, 0.8f, col(0x16FFFFFF));
    uint32_t dot_c = st.is_playing ? pal.emerald : (st.is_ready ? pal.accent_top : pal.text_muted);
    if (st.is_playing) {
        v_circle(draw, st_x + 11.0f, pad + hdr_h * 0.5f, 5.2f, col(with_alpha(pal.emerald, 65)));
    }
    v_circle(draw, st_x + 11.0f, pad + hdr_h * 0.5f, 3.0f, col(dot_c));
    draw->draw_text(draw->internal_ctx, st.status_text.c_str(), st_x + 21.0f, pad + 2.0f, st_w - 28.0f, hdr_h - 4.0f,
                    11.0f, 1, 0, 0, 1, col(pal.text_secondary));

    float cur_x = hdr_right;
    float open_w = 32.0f;
    cur_x -= open_w;
    float op_t = step_anim(tile_id + ":open", hit_rect(hx, hy, cur_x, pad, open_w, hdr_h), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, cur_x, pad, open_w, hdr_h, 9.0f,
                            col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, op_t)));
    draw->stroke_rounded_rect(draw->internal_ctx, cur_x, pad, open_w, hdr_h, 9.0f, 0.9f,
                              col(lerp_argb(pal.border_hair, pal.border_hover, op_t)));
    draw_icon_external(draw, cur_x + open_w * 0.5f, pad + hdr_h * 0.5f, 14.0f,
                       col(lerp_argb(pal.text_secondary, pal.text_primary, op_t)));
    hits.push_back({cur_x, pad, open_w, hdr_h, [this](float, float) { engine_.show_panel(false); }});

    float mini_w = 72.0f;
    cur_x -= (mini_w + 6.0f);
    float mn_t = step_anim(tile_id + ":mini", hit_rect(hx, hy, cur_x, pad, mini_w, hdr_h), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, cur_x, pad, mini_w, hdr_h, 9.0f,
                            col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, mn_t)));
    draw->stroke_rounded_rect(draw->internal_ctx, cur_x, pad, mini_w, hdr_h, 9.0f, 0.9f,
                              col(lerp_argb(pal.border_hair, pal.border_hover, mn_t)));
    uint32_t mn_fg = lerp_argb(pal.text_secondary, pal.text_primary, mn_t);
    draw_icon_layout_mini(draw, cur_x + 16.0f, pad + hdr_h * 0.5f, 14.0f, col(mn_fg));
    draw->draw_text(draw->internal_ctx, "Мини", cur_x + 28.0f, pad, mini_w - 32.0f, hdr_h,
                    11.0f, 1, 0, 0, 1, col(mn_fg));
    hits.push_back({cur_x, pad, mini_w, hdr_h, [this, tile_id, ts](float, float) {
        TileState next = ts;
        next.style = "Compact";
        next.drawer_open = false;
        settings_.set_tile_state(tile_id, next);
        if (resize_tile_) resize_tile_(tile_id, kMiniDefaultW, kMiniDefaultH);
    }});

    if (!st.is_signed_in) {
        float sign_w = 66.0f;
        cur_x -= (sign_w + 6.0f);
        float sg_t = step_anim(tile_id + ":signin", hit_rect(hx, hy, cur_x, pad, sign_w, hdr_h), dt, any_anim);
        v_grad_rr(draw, cur_x, pad, sign_w, hdr_h, 9.0f,
                  col(lerp_argb(pal.accent_top, pal.accent_hover, sg_t)), col(pal.accent_bot), false);
        draw->draw_text(draw->internal_ctx, "Войти", cur_x, pad, sign_w, hdr_h, 11.0f, 1, 0, 1, 1, col(0xFFFFFFFF));
        hits.push_back({cur_x, pad, sign_w, hdr_h, [this](float, float) { engine_.show_panel(true); }});
    }

    float body_y = pad + hdr_h + 14.0f;
    float body_h = h - body_y - pad;
    float left_w = std::floor((w - pad * 3.0f) * 0.435f);
    float right_x = pad * 2.0f + left_w;
    float right_w = w - right_x - pad;

    float art_sz = 92.0f;
    draw_artwork(draw, pal, art, st.is_playing, now_sec, pad, body_y, art_sz, 14.0f);

    float meta_x = pad + art_sz + 14.0f;
    float meta_w = std::max(60.0f, left_w - art_sz - 14.0f);
    draw->draw_text(draw->internal_ctx, st.title.c_str(), meta_x, body_y + 2.0f, meta_w, 24.0f,
                    15.0f, 1, 0, 0, 1, col(pal.text_primary));
    std::string sub = st.album.empty() ? st.artist : (st.artist + " · " + st.album);
    draw->draw_text(draw->internal_ctx, sub.c_str(), meta_x, body_y + 28.0f, meta_w, 19.0f,
                    11.5f, 0, 0, 0, 1, col(pal.text_secondary));

    float react_y = body_y + art_sz - 30.0f;
    bool is_like = (st.like_status == LikeStatus::Like);
    bool is_dislike = (st.like_status == LikeStatus::Dislike);

    float lk_t = step_anim(tile_id + ":like", hit_rect(hx, hy, meta_x, react_y, 32.0f, 30.0f), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, meta_x, react_y, 32.0f, 30.0f, 9.0f,
                            col(is_like ? lerp_argb(pal.emerald_soft, with_alpha(pal.emerald, 75), lk_t)
                                        : lerp_argb(pal.ctrl_idle, pal.ctrl_hover, lk_t)));
    draw->stroke_rounded_rect(draw->internal_ctx, meta_x, react_y, 32.0f, 30.0f, 9.0f, 0.9f,
                              col(is_like ? pal.emerald : lerp_argb(pal.border_hair, pal.border_hover, lk_t)));
    draw_icon_heart(draw, meta_x + 16.0f, react_y + 15.0f, 15.0f, is_like,
                    col(is_like ? pal.emerald : lerp_argb(pal.text_secondary, pal.text_primary, lk_t)));
    hits.push_back({meta_x, react_y, 32.0f, 30.0f, [this](float, float) { engine_.toggle_like(); }});

    float dl_x = meta_x + 38.0f;
    float dl_t = step_anim(tile_id + ":dislike", hit_rect(hx, hy, dl_x, react_y, 32.0f, 30.0f), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, dl_x, react_y, 32.0f, 30.0f, 9.0f,
                            col(is_dislike ? lerp_argb(pal.coral_soft, with_alpha(pal.coral, 75), dl_t)
                                           : lerp_argb(pal.ctrl_idle, pal.ctrl_hover, dl_t)));
    draw->stroke_rounded_rect(draw->internal_ctx, dl_x, react_y, 32.0f, 30.0f, 9.0f, 0.9f,
                              col(is_dislike ? pal.coral : lerp_argb(pal.border_hair, pal.border_hover, dl_t)));
    draw_icon_dislike(draw, dl_x + 16.0f, react_y + 15.0f, 15.0f,
                      col(is_dislike ? pal.coral : lerp_argb(pal.text_secondary, pal.text_primary, dl_t)));
    hits.push_back({dl_x, react_y, 32.0f, 30.0f, [this](float, float) { engine_.toggle_dislike(); }});

    DragState dsnap;
    { std::lock_guard<std::mutex> lk(drag_mtx_); dsnap = drag_; }
    bool dragging_seek = (dsnap.kind == DragKind::Seek && dsnap.surface_id == tile_id);

    float seek_y = body_y + art_sz + 22.0f;
    float prog = dragging_seek
        ? dsnap.preview_frac
        : ((st.duration > 0.01) ? static_cast<float>(std::clamp(st.current_time / st.duration, 0.0, 1.0)) : 0.0f);
    float sk_t = step_anim(tile_id + ":seek", dragging_seek || hit_rect(hx, hy, pad, seek_y - 9.0f, left_w, 24.0f), dt, any_anim);
    float track_h = 4.0f + 2.0f * sk_t;
    float track_y = seek_y + (6.0f - track_h) * 0.5f;
    draw->fill_rounded_rect(draw->internal_ctx, pad, track_y, left_w, track_h, track_h * 0.5f, col(0x33FFFFFF));
    if (prog > 0.0f) {
        v_grad_rr(draw, pad, track_y, std::max(track_h, left_w * prog), track_h, track_h * 0.5f,
                  col(pal.accent_top), col(lerp_argb(pal.accent_top, pal.accent_hover, sk_t)), true);
    }
    float thumb_cx = std::clamp(pad + left_w * prog, pad + 6.0f, pad + left_w - 6.0f);
    if (sk_t > 0.01f) {
        v_circle(draw, thumb_cx, seek_y + 3.0f, 5.5f + 3.5f * sk_t, col(with_alpha(pal.accent_top, static_cast<uint8_t>(std::lround(75.0f * sk_t)))));
    }
    v_circle(draw, thumb_cx, seek_y + 3.0f, 4.2f + 1.8f * sk_t, col(0xFFFFFFFF));

    double dur = st.duration;
    hits.push_back({pad, seek_y - 9.0f, left_w, 24.0f, [this, tile_id, pad, left_w, dur](float lx, float) {
        start_slider_drag(DragKind::Seek, tile_id, pad, left_w, dur, lx);
    }});

    double disp_time = dragging_seek ? (prog * st.duration) : st.current_time;
    std::string t_left = format_time(disp_time, false, st.duration);
    std::string t_right = ts.remaining_time
        ? format_time(disp_time, true, st.duration)
        : format_time(st.duration, false, st.duration);
    draw->draw_text(draw->internal_ctx, t_left.c_str(), pad, seek_y + 11.0f, 64.0f, 16.0f, 10.5f, 0, 1, 0, 1, col(pal.text_muted));
    float tr_t = step_anim(tile_id + ":trem", hit_rect(hx, hy, pad + left_w - 68.0f, seek_y + 9.0f, 68.0f, 20.0f), dt, any_anim);
    draw->draw_text(draw->internal_ctx, t_right.c_str(), pad + left_w - 68.0f, seek_y + 11.0f, 68.0f, 16.0f, 10.5f, 0, 1, 1, 1,
                    col(lerp_argb(pal.text_muted, pal.text_primary, tr_t)));
    hits.push_back({pad + left_w - 68.0f, seek_y + 9.0f, 68.0f, 20.0f, [this, tile_id, ts](float, float) {
        TileState next = ts;
        next.remaining_time = !next.remaining_time;
        settings_.set_tile_state(tile_id, next);
    }});

    float tr_y = seek_y + 38.0f;
    float cx = pad + left_w * 0.5f;

    float pp_t = step_anim(tile_id + ":pp", hit_rect(hx, hy, cx - 24.0f, tr_y, 48.0f, 48.0f), dt, any_anim);
    v_circle(draw, cx, tr_y + 24.0f, 26.0f + 3.0f * pp_t,
             col(with_alpha(pal.accent_top, static_cast<uint8_t>(std::lround(42.0f + 48.0f * pp_t)))));
    v_grad_rr(draw, cx - 24.0f, tr_y, 48.0f, 48.0f, 24.0f,
              col(lerp_argb(pal.accent_top, pal.accent_hover, pp_t)), col(pal.accent_bot), false);
    if (st.is_playing) draw_icon_pause(draw, cx, tr_y + 24.0f, 18.0f, col(0xFFFFFFFF));
    else               draw_icon_play(draw, cx, tr_y + 24.0f, 19.0f, col(0xFFFFFFFF));
    hits.push_back({cx - 24.0f, tr_y, 48.0f, 48.0f, [this](float, float) { engine_.toggle_play_pause(); }});

    float pv_t = step_anim(tile_id + ":prev", hit_rect(hx, hy, cx - 70.0f, tr_y + 6.0f, 36.0f, 36.0f), dt, any_anim);
    v_circle(draw, cx - 52.0f, tr_y + 24.0f, 18.0f, col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, pv_t)));
    v_scircle(draw, cx - 52.0f, tr_y + 24.0f, 18.0f, 0.9f, col(lerp_argb(pal.border_hair, pal.border_hover, pv_t)));
    draw_icon_prev(draw, cx - 52.0f, tr_y + 24.0f, 15.0f, col(lerp_argb(pal.text_primary, 0xFFFFFFFF, pv_t)));
    hits.push_back({cx - 70.0f, tr_y + 6.0f, 36.0f, 36.0f, [this](float, float) { engine_.prev_track(); }});

    float nx_t = step_anim(tile_id + ":next", hit_rect(hx, hy, cx + 34.0f, tr_y + 6.0f, 36.0f, 36.0f), dt, any_anim);
    v_circle(draw, cx + 52.0f, tr_y + 24.0f, 18.0f, col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, nx_t)));
    v_scircle(draw, cx + 52.0f, tr_y + 24.0f, 18.0f, 0.9f, col(lerp_argb(pal.border_hair, pal.border_hover, nx_t)));
    draw_icon_next(draw, cx + 52.0f, tr_y + 24.0f, 15.0f, col(lerp_argb(pal.text_primary, 0xFFFFFFFF, nx_t)));
    hits.push_back({cx + 34.0f, tr_y + 6.0f, 36.0f, 36.0f, [this](float, float) { engine_.next_track(); }});

    float sh_t = step_anim(tile_id + ":shuf", hit_rect(hx, hy, cx - 110.0f, tr_y + 8.0f, 32.0f, 32.0f), dt, any_anim);
    uint32_t sh_bg = st.is_shuffled ? lerp_argb(pal.accent_soft, with_alpha(pal.accent_top, 70), sh_t)
                                    : with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(sh_t * 220.0f)));
    if ((sh_bg >> 24) > 2) v_circle(draw, cx - 94.0f, tr_y + 24.0f, 16.0f, col(sh_bg));
    draw_icon_shuffle(draw, cx - 94.0f, tr_y + 24.0f, 15.0f,
                      col(st.is_shuffled ? pal.accent_top : lerp_argb(pal.text_muted, pal.text_primary, sh_t)));
    if (st.is_shuffled) v_circle(draw, cx - 94.0f, tr_y + 44.0f, 2.0f, col(pal.accent_top));
    hits.push_back({cx - 110.0f, tr_y + 8.0f, 32.0f, 32.0f, [this](float, float) { engine_.toggle_shuffle(); }});

    bool rep_active = (st.repeat_mode != RepeatMode::None);
    float rp_t = step_anim(tile_id + ":rep", hit_rect(hx, hy, cx + 78.0f, tr_y + 8.0f, 32.0f, 32.0f), dt, any_anim);
    uint32_t rp_bg = rep_active ? lerp_argb(pal.accent_soft, with_alpha(pal.accent_top, 70), rp_t)
                                : with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(rp_t * 220.0f)));
    if ((rp_bg >> 24) > 2) v_circle(draw, cx + 94.0f, tr_y + 24.0f, 16.0f, col(rp_bg));
    draw_icon_repeat(draw, cx + 94.0f, tr_y + 24.0f, 16.0f, st.repeat_mode == RepeatMode::One,
                     col(rep_active ? pal.accent_top : lerp_argb(pal.text_muted, pal.text_primary, rp_t)));
    if (rep_active) v_circle(draw, cx + 94.0f, tr_y + 44.0f, 2.0f, col(pal.accent_top));
    hits.push_back({cx + 78.0f, tr_y + 8.0f, 32.0f, 32.0f, [this](float, float) { engine_.cycle_repeat(); }});

    bool dragging_vol = (dsnap.kind == DragKind::Volume && dsnap.surface_id == tile_id);
    float vol_y = h - pad - 30.0f;
    draw->fill_rounded_rect(draw->internal_ctx, pad, vol_y, left_w, 30.0f, 10.0f, col(pal.surface_dock));
    draw->stroke_rounded_rect(draw->internal_ctx, pad, vol_y, left_w, 30.0f, 10.0f, 0.8f, col(0x14FFFFFF));

    int eff_vol = dragging_vol ? static_cast<int>(std::round(dsnap.preview_frac * 100.0f))
                               : (st.is_muted ? 0 : st.volume);
    float mt_t = step_anim(tile_id + ":mute", hit_rect(hx, hy, pad, vol_y, 32.0f, 30.0f), dt, any_anim);
    if (mt_t > 0.01f) {
        draw->fill_rounded_rect(draw->internal_ctx, pad + 3.0f, vol_y + 3.0f, 26.0f, 24.0f, 7.0f,
                                col(with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(mt_t * 220.0f)))));
    }
    draw_icon_volume(draw, pad + 16.0f, vol_y + 15.0f, 14.5f, eff_vol,
                     col(lerp_argb(pal.text_secondary, pal.text_primary, mt_t)));
    hits.push_back({pad, vol_y, 32.0f, 30.0f, [this](float, float) { engine_.toggle_mute(); }});

    float pct_w = 38.0f;
    float sl_x = pad + 36.0f;
    float sl_w = std::max(40.0f, left_w - 36.0f - pct_w - 8.0f);
    float vl_t = step_anim(tile_id + ":vol", dragging_vol || hit_rect(hx, hy, sl_x, vol_y, sl_w, 30.0f), dt, any_anim);
    float vh = 4.0f + 1.8f * vl_t;
    float vy = vol_y + (30.0f - vh) * 0.5f;
    draw->fill_rounded_rect(draw->internal_ctx, sl_x, vy, sl_w, vh, vh * 0.5f, col(0x33FFFFFF));
    float vfrac = static_cast<float>(eff_vol) / 100.0f;
    if (vfrac > 0.0f) {
        draw->fill_rounded_rect(draw->internal_ctx, sl_x, vy, std::max(vh, sl_w * vfrac), vh, vh * 0.5f,
                                col(lerp_argb(pal.accent_top, pal.accent_hover, vl_t)));
    }
    float vcx = std::clamp(sl_x + sl_w * vfrac, sl_x + 5.0f, sl_x + sl_w - 5.0f);
    v_circle(draw, vcx, vol_y + 15.0f, 3.8f + 1.6f * vl_t, col(0xFFFFFFFF));
    hits.push_back({sl_x, vol_y, sl_w, 30.0f, [this, tile_id, sl_x, sl_w](float lx, float) {
        start_slider_drag(DragKind::Volume, tile_id, sl_x, sl_w, 0.0, lx);
    }});

    std::string pct = std::to_string(eff_vol) + "%";
    draw->draw_text(draw->internal_ctx, pct.c_str(), pad + left_w - pct_w - 4.0f, vol_y, pct_w, 30.0f,
                    10.5f, 0, 1, 1, 1, col(pal.text_muted));

    draw_library_panel(draw, pal, tile_id, ts, st, w, h, right_x, body_y, right_w, body_h, hx, hy, dt, any_anim, hits);
}

void WidgetsUi::render_compact(const OvergridDrawApi* draw, const Palette& pal,
                               const std::string& tile_id, const TileState& ts,
                               const PlayerState& st, const ArtworkEntry& art,
                               float w, float h, float hx, float hy, float dt, double now_sec,
                               bool& any_anim, std::vector<HitRegion>& hits) {
    auto col = [&](uint32_t c) { return scale_opacity(c); };

    draw->fill_rounded_rect(draw->internal_ctx, 0, 0, w, h, 14.0f, col(pal.canvas_base));
    uint32_t ambient = art.loaded ? art.accent_argb : pal.accent_top;
    v_grad_rr(draw, 0, 0, w, std::min(h, 80.0f), 14.0f,
              col(with_alpha(ambient, 32)), col(with_alpha(ambient, 0)), false);
    draw->stroke_rounded_rect(draw->internal_ctx, 0.5f, 0.5f, w - 1.0f, h - 1.0f, 14.0f, 1.0f, col(pal.border_hair));

    float pad = 10.0f;
    float art_sz = 56.0f;
    draw_artwork(draw, pal, art, st.is_playing, now_sec, pad, pad, art_sz, 10.0f);

    float tx = pad + art_sz + 12.0f;
    float tw = std::max(60.0f, w - tx - kHostCapsuleSafeRight);
    draw->draw_text(draw->internal_ctx, st.title.c_str(), tx, pad + 1.0f, tw, 18.0f, 13.5f, 1, 0, 0, 1, col(pal.text_primary));
    draw->draw_text(draw->internal_ctx, st.artist.c_str(), tx, pad + 19.0f, tw, 15.0f, 11.0f, 0, 0, 0, 1, col(pal.text_secondary));

    DragState dsnap;
    { std::lock_guard<std::mutex> lk(drag_mtx_); dsnap = drag_; }
    bool dragging_seek = (dsnap.kind == DragKind::Seek && dsnap.surface_id == tile_id);
    bool dragging_vol  = (dsnap.kind == DragKind::Volume && dsnap.surface_id == tile_id);

    float sy = pad + 40.0f;
    float seek_right = w - pad;
    float t_w = 36.0f;
    float prog = dragging_seek
        ? dsnap.preview_frac
        : ((st.duration > 0.01) ? static_cast<float>(std::clamp(st.current_time / st.duration, 0.0, 1.0)) : 0.0f);
    double disp_t = dragging_seek ? (prog * st.duration) : st.current_time;

    std::string tl = format_time(disp_t, false, st.duration);
    std::string tr = ts.remaining_time
        ? format_time(disp_t, true, st.duration)
        : format_time(st.duration, false, st.duration);
    draw->draw_text(draw->internal_ctx, tl.c_str(), tx, sy, t_w, 16.0f, 10.0f, 0, 1, 0, 1, col(pal.text_muted));
    draw->draw_text(draw->internal_ctx, tr.c_str(), seek_right - t_w, sy, t_w, 16.0f, 10.0f, 0, 1, 1, 1, col(pal.text_muted));
    hits.push_back({seek_right - t_w, sy - 2.0f, t_w, 20.0f, [this, tile_id, ts](float, float) {
        TileState next = ts;
        next.remaining_time = !next.remaining_time;
        settings_.set_tile_state(tile_id, next);
    }});

    float bar_x = tx + t_w + 4.0f;
    float bar_w = std::max(30.0f, (seek_right - t_w - 4.0f) - bar_x);
    float sk_t = step_anim(tile_id + ":m_seek", dragging_seek || hit_rect(hx, hy, bar_x, sy - 4.0f, bar_w, 22.0f), dt, any_anim);
    float bh = 3.5f + 1.8f * sk_t;
    float by = sy + (16.0f - bh) * 0.5f;
    draw->fill_rounded_rect(draw->internal_ctx, bar_x, by, bar_w, bh, bh * 0.5f, col(0x33FFFFFF));
    if (prog > 0.0f) {
        draw->fill_rounded_rect(draw->internal_ctx, bar_x, by, std::max(bh, bar_w * prog), bh, bh * 0.5f,
                                col(lerp_argb(pal.accent_top, pal.accent_hover, sk_t)));
    }
    if (sk_t > 0.02f) {
        float tcx = std::clamp(bar_x + bar_w * prog, bar_x + 4.0f, bar_x + bar_w - 4.0f);
        v_circle(draw, tcx, sy + 8.0f, 3.5f + 1.5f * sk_t, col(0xFFFFFFFF));
    }
    double dur = st.duration;
    hits.push_back({bar_x, sy - 4.0f, bar_w, 22.0f, [this, tile_id, bar_x, bar_w, dur](float lx, float) {
        start_slider_drag(DragKind::Seek, tile_id, bar_x, bar_w, dur, lx);
    }});

    float cy = pad + art_sz + 10.0f;
    float dock_h = 38.0f;
    draw->fill_rounded_rect(draw->internal_ctx, pad, cy, w - pad * 2.0f, dock_h, 11.0f, col(pal.surface_dock));
    draw->stroke_rounded_rect(draw->internal_ctx, pad, cy, w - pad * 2.0f, dock_h, 11.0f, 0.8f, col(0x14FFFFFF));

    float x = pad + 6.0f;
    float mid_y = cy + dock_h * 0.5f;

    float pv_t = step_anim(tile_id + ":m_prev", hit_rect(hx, hy, x, cy + 4.0f, 28.0f, 30.0f), dt, any_anim);
    if (pv_t > 0.01f) draw->fill_rounded_rect(draw->internal_ctx, x, cy + 5.0f, 28.0f, 28.0f, 8.0f, col(with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(pv_t * 230.0f)))));
    draw_icon_prev(draw, x + 14.0f, mid_y, 13.0f, col(lerp_argb(pal.text_secondary, 0xFFFFFFFF, pv_t)));
    hits.push_back({x, cy, 28.0f, dock_h, [this](float, float) { engine_.prev_track(); }});
    x += 31.0f;

    float pp_t = step_anim(tile_id + ":m_pp", hit_rect(hx, hy, x, cy + 3.0f, 32.0f, 32.0f), dt, any_anim);
    v_grad_rr(draw, x, cy + 3.0f, 32.0f, 32.0f, 16.0f,
              col(lerp_argb(pal.accent_top, pal.accent_hover, pp_t)), col(pal.accent_bot), false);
    if (st.is_playing) draw_icon_pause(draw, x + 16.0f, mid_y, 13.0f, col(0xFFFFFFFF));
    else               draw_icon_play(draw, x + 16.0f, mid_y, 14.0f, col(0xFFFFFFFF));
    hits.push_back({x, cy, 32.0f, dock_h, [this](float, float) { engine_.toggle_play_pause(); }});
    x += 35.0f;

    float nx_t = step_anim(tile_id + ":m_next", hit_rect(hx, hy, x, cy + 4.0f, 28.0f, 30.0f), dt, any_anim);
    if (nx_t > 0.01f) draw->fill_rounded_rect(draw->internal_ctx, x, cy + 5.0f, 28.0f, 28.0f, 8.0f, col(with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(nx_t * 230.0f)))));
    draw_icon_next(draw, x + 14.0f, mid_y, 13.0f, col(lerp_argb(pal.text_secondary, 0xFFFFFFFF, nx_t)));
    hits.push_back({x, cy, 28.0f, dock_h, [this](float, float) { engine_.next_track(); }});
    x += 32.0f;

    draw->fill_rounded_rect(draw->internal_ctx, x, cy + 10.0f, 1.0f, 18.0f, 0.5f, col(0x1EFFFFFF));
    x += 6.0f;

    bool is_like = (st.like_status == LikeStatus::Like);
    bool is_dislike = (st.like_status == LikeStatus::Dislike);
    float lk_t = step_anim(tile_id + ":m_lk", hit_rect(hx, hy, x, cy + 5.0f, 26.0f, 28.0f), dt, any_anim);
    uint32_t lk_bg = is_like ? pal.emerald_soft : with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(lk_t * 210.0f)));
    if ((lk_bg >> 24) > 2) draw->fill_rounded_rect(draw->internal_ctx, x, cy + 5.0f, 26.0f, 28.0f, 8.0f, col(lk_bg));
    draw_icon_heart(draw, x + 13.0f, mid_y, 13.5f, is_like, col(is_like ? pal.emerald : lerp_argb(pal.text_muted, pal.text_primary, lk_t)));
    hits.push_back({x, cy, 26.0f, dock_h, [this](float, float) { engine_.toggle_like(); }});
    x += 28.0f;

    float dl_t = step_anim(tile_id + ":m_dl", hit_rect(hx, hy, x, cy + 5.0f, 26.0f, 28.0f), dt, any_anim);
    uint32_t dl_bg = is_dislike ? pal.coral_soft : with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(dl_t * 210.0f)));
    if ((dl_bg >> 24) > 2) draw->fill_rounded_rect(draw->internal_ctx, x, cy + 5.0f, 26.0f, 28.0f, 8.0f, col(dl_bg));
    draw_icon_dislike(draw, x + 13.0f, mid_y, 13.5f, col(is_dislike ? pal.coral : lerp_argb(pal.text_muted, pal.text_primary, dl_t)));
    hits.push_back({x, cy, 26.0f, dock_h, [this](float, float) { engine_.toggle_dislike(); }});
    x += 30.0f;

    int eff_vol = dragging_vol ? static_cast<int>(std::round(dsnap.preview_frac * 100.0f))
                               : (st.is_muted ? 0 : st.volume);
    float mt_t = step_anim(tile_id + ":m_mt", hit_rect(hx, hy, x, cy + 5.0f, 24.0f, 28.0f), dt, any_anim);
    if (mt_t > 0.01f) draw->fill_rounded_rect(draw->internal_ctx, x, cy + 5.0f, 24.0f, 28.0f, 7.0f, col(with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(mt_t * 210.0f)))));
    draw_icon_volume(draw, x + 12.0f, mid_y, 13.5f, eff_vol, col(lerp_argb(pal.text_secondary, 0xFFFFFFFF, mt_t)));
    hits.push_back({x, cy, 24.0f, dock_h, [this](float, float) { engine_.toggle_mute(); }});
    x += 27.0f;

    float util_total = 3.0f * 28.0f + 16.0f;
    float vol_w = std::clamp((w - pad - util_total) - x - 6.0f, 26.0f, 74.0f);
    if (vol_w >= 26.0f) {
        float vl_t = step_anim(tile_id + ":m_vl", dragging_vol || hit_rect(hx, hy, x, cy, vol_w, dock_h), dt, any_anim);
        float vh = 3.5f + 1.5f * vl_t;
        float vy = mid_y - vh * 0.5f;
        draw->fill_rounded_rect(draw->internal_ctx, x, vy, vol_w, vh, vh * 0.5f, col(0x33FFFFFF));
        float vf = static_cast<float>(eff_vol) / 100.0f;
        if (vf > 0.0f) {
            draw->fill_rounded_rect(draw->internal_ctx, x, vy, std::max(vh, vol_w * vf), vh, vh * 0.5f,
                                    col(lerp_argb(pal.accent_top, pal.accent_hover, vl_t)));
        }
        if (vl_t > 0.02f) {
            float vcx = std::clamp(x + vol_w * vf, x + 4.0f, x + vol_w - 4.0f);
            v_circle(draw, vcx, mid_y, 3.5f + 1.2f * vl_t, col(0xFFFFFFFF));
        }
        float vx = x;
        hits.push_back({vx, cy, vol_w, dock_h, [this, tile_id, vx, vol_w](float lx, float) {
            start_slider_drag(DragKind::Volume, tile_id, vx, vol_w, 0.0, lx);
        }});
    }

    float ux = w - pad - 33.0f;
    float u1 = step_anim(tile_id + ":m_u1", hit_rect(hx, hy, ux, cy + 5.0f, 28.0f, 28.0f), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, ux, cy + 5.0f, 28.0f, 28.0f, 8.0f, col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, u1)));
    draw_icon_external(draw, ux + 14.0f, mid_y, 13.0f, col(lerp_argb(pal.text_secondary, 0xFFFFFFFF, u1)));
    hits.push_back({ux, cy + 5.0f, 28.0f, 28.0f, [this](float, float) { engine_.show_panel(false); }});

    ux -= 32.0f;
    float u2 = step_anim(tile_id + ":m_u2", hit_rect(hx, hy, ux, cy + 5.0f, 28.0f, 28.0f), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, ux, cy + 5.0f, 28.0f, 28.0f, 8.0f, col(lerp_argb(pal.ctrl_idle, pal.ctrl_hover, u2)));
    draw_icon_layout_studio(draw, ux + 14.0f, mid_y, 13.5f, col(lerp_argb(pal.text_secondary, 0xFFFFFFFF, u2)));
    hits.push_back({ux, cy + 5.0f, 28.0f, 28.0f, [this, tile_id, ts](float, float) {
        TileState next = ts;
        next.style = "Studio";
        next.drawer_open = false;
        settings_.set_tile_state(tile_id, next);
        if (resize_tile_) resize_tile_(tile_id, kStudioDefaultW, kStudioDefaultH);
    }});

    ux -= 32.0f;
    float u3 = step_anim(tile_id + ":m_u3", hit_rect(hx, hy, ux, cy + 5.0f, 28.0f, 28.0f), dt, any_anim);
    uint32_t d_bg = ts.drawer_open ? lerp_argb(pal.accent_top, pal.accent_hover, u3)
                                   : lerp_argb(pal.ctrl_idle, pal.ctrl_hover, u3);
    draw->fill_rounded_rect(draw->internal_ctx, ux, cy + 5.0f, 28.0f, 28.0f, 8.0f, col(d_bg));
    draw_icon_library(draw, ux + 14.0f, mid_y, 13.5f,
                      col(ts.drawer_open ? 0xFFFFFFFF : lerp_argb(pal.text_secondary, 0xFFFFFFFF, u3)));
    hits.push_back({ux, cy + 5.0f, 28.0f, 28.0f, [this, tile_id, ts, w](float, float) {
        TileState next = ts;
        next.drawer_open = !next.drawer_open;
        settings_.set_tile_state(tile_id, next);
        if (resize_tile_) {
            double target_w = std::max(static_cast<double>(w), kMiniDefaultW);
            resize_tile_(tile_id, target_w, next.drawer_open ? kMiniDrawerH : kMiniDefaultH);
        }
    }});

    float lib_y = cy + dock_h + 10.0f;
    if (ts.drawer_open && (h - lib_y - pad) >= 92.0f) {
        draw_library_panel(draw, pal, tile_id, ts, st, w, h, pad, lib_y, w - pad * 2.0f, h - lib_y - pad, hx, hy, dt, any_anim, hits);
    } else {
        clear_hover_scroll_for_tile(tile_id);
        engine_.clear_queue_drop_zone();
    }
}

void WidgetsUi::render_dock_icon(float width, float height, bool is_active, bool is_hovered,
                                 const OvergridDrawApi* draw) {
    if (!draw) return;
    PlayerState st = engine_.state_snapshot();
    Palette pal = build_palette();

    float cx = width * 0.5f;
    float cy = height * 0.5f;
    uint32_t bg = (is_active || st.is_playing) ? pal.accent_top : (is_hovered ? pal.accent_hover : 0xFF343442);
    uint32_t fg = (is_active || is_hovered || st.is_playing) ? 0xFFFFFFFF : pal.text_secondary;
    draw_ytm_emblem(draw, cx, cy, 9.5f, bg, fg);

    if (st.is_playing) {
        v_circle(draw, width - 7.5f, height - 7.5f, 3.6f, 0xFF141418);
        v_circle(draw, width - 7.5f, height - 7.5f, 2.5f, pal.emerald);
    }
}

void WidgetsUi::render_dock_drawer(float w, float h, const OvergridDrawApi* draw) {
    if (!draw || w < 120.0f || h < 80.0f) return;

    const std::string sid = "__dock_drawer__";
    float dt = compute_dt(sid, draw);
    double now_sec = (draw->now_sec > 0.0) ? draw->now_sec : (static_cast<double>(GetTickCount64()) / 1000.0);
    float hx = draw->hover_x;
    float hy = draw->hover_y;
    bool any_anim = false;

    PlayerState st = engine_.state_snapshot();
    ArtworkEntry art = artwork_.get_or_fetch(st.artwork_url);
    Palette pal = build_palette();
    std::vector<HitRegion> hits;
    hits.reserve(24);

    draw->fill_rounded_rect(draw->internal_ctx, 0, 0, w, h, 14.0f, pal.surface_card);
    uint32_t ambient = art.loaded ? art.accent_argb : pal.accent_top;
    v_grad_rr(draw, 0, 0, w, h * 0.58f, 14.0f, with_alpha(ambient, 32), with_alpha(ambient, 0), false);
    draw->stroke_rounded_rect(draw->internal_ctx, 0.5f, 0.5f, w - 1.0f, h - 1.0f, 14.0f, 1.0f, pal.border_hair);

    float pad = 12.0f;
    float art_sz = 72.0f;
    draw_artwork(draw, pal, art, st.is_playing, now_sec, pad, pad, art_sz, 12.0f, true);

    float rx = w - pad;
    float open_w = 104.0f;
    rx -= open_w;
    float op_t = step_anim(sid + ":open", hit_rect(hx, hy, rx, pad, open_w, 28.0f), dt, any_anim);
    draw->fill_rounded_rect(draw->internal_ctx, rx, pad, open_w, 28.0f, 8.0f, lerp_argb(pal.ctrl_idle, pal.ctrl_hover, op_t));
    draw->stroke_rounded_rect(draw->internal_ctx, rx, pad, open_w, 28.0f, 8.0f, 0.9f, lerp_argb(pal.border_hair, pal.border_hover, op_t));
    draw_icon_external(draw, rx + 15.0f, pad + 14.0f, 13.0f, lerp_argb(pal.text_secondary, pal.text_primary, op_t));
    draw->draw_text(draw->internal_ctx, "YT Music", rx + 26.0f, pad, open_w - 30.0f, 28.0f, 11.5f, 1, 0, 0, 1,
                    lerp_argb(pal.text_secondary, pal.text_primary, op_t));
    hits.push_back({rx, pad, open_w, 28.0f, [this](float, float) { engine_.show_panel(false); }});

    if (!st.is_signed_in) {
        float sg_w = 64.0f;
        rx -= (sg_w + 6.0f);
        float sg_t = step_anim(sid + ":signin", hit_rect(hx, hy, rx, pad, sg_w, 28.0f), dt, any_anim);
        v_grad_rr(draw, rx, pad, sg_w, 28.0f, 8.0f, lerp_argb(pal.accent_top, pal.accent_hover, sg_t), pal.accent_bot, false);
        draw->draw_text(draw->internal_ctx, "Войти", rx, pad, sg_w, 28.0f, 11.0f, 1, 0, 1, 1, 0xFFFFFFFF);
        hits.push_back({rx, pad, sg_w, 28.0f, [this](float, float) { engine_.show_panel(true); }});
    }

    float mx = pad + art_sz + 14.0f;
    float mw = std::max(80.0f, rx - mx - 10.0f);
    draw->draw_text(draw->internal_ctx, st.title.c_str(), mx, pad + 2.0f, mw, 22.0f, 14.5f, 1, 0, 0, 1, pal.text_primary);
    std::string sub = st.album.empty() ? st.artist : (st.artist + " · " + st.album);
    draw->draw_text(draw->internal_ctx, sub.c_str(), mx, pad + 24.0f, mw, 18.0f, 11.5f, 0, 0, 0, 1, pal.text_secondary);

    DragState dsnap;
    { std::lock_guard<std::mutex> lk(drag_mtx_); dsnap = drag_; }
    bool dragging_seek = (dsnap.kind == DragKind::Seek && dsnap.surface_id == sid);
    bool dragging_vol  = (dsnap.kind == DragKind::Volume && dsnap.surface_id == sid);

    float sy = pad + art_sz - 18.0f;
    float tw_time = 38.0f;
    float prog = dragging_seek
        ? dsnap.preview_frac
        : ((st.duration > 0.01) ? static_cast<float>(std::clamp(st.current_time / st.duration, 0.0, 1.0)) : 0.0f);
    double disp_t = dragging_seek ? (prog * st.duration) : st.current_time;
    std::string tl = format_time(disp_t, false, st.duration);
    std::string tr = format_time(st.duration, false, st.duration);
    draw->draw_text(draw->internal_ctx, tl.c_str(), mx, sy, tw_time, 16.0f, 10.0f, 0, 1, 0, 1, pal.text_muted);
    draw->draw_text(draw->internal_ctx, tr.c_str(), w - pad - tw_time, sy, tw_time, 16.0f, 10.0f, 0, 1, 1, 1, pal.text_muted);

    float sbar_x = mx + tw_time + 6.0f;
    float sbar_w = std::max(40.0f, (w - pad - tw_time - 6.0f) - sbar_x);
    float sk_t = step_anim(sid + ":seek", dragging_seek || hit_rect(hx, hy, sbar_x, sy - 4.0f, sbar_w, 24.0f), dt, any_anim);
    float sbh = 4.0f + 1.8f * sk_t;
    float sby = sy + (16.0f - sbh) * 0.5f;
    draw->fill_rounded_rect(draw->internal_ctx, sbar_x, sby, sbar_w, sbh, sbh * 0.5f, 0x33FFFFFF);
    if (prog > 0.0f) {
        v_grad_rr(draw, sbar_x, sby, std::max(sbh, sbar_w * prog), sbh, sbh * 0.5f,
                  pal.accent_top, lerp_argb(pal.accent_top, pal.accent_hover, sk_t), true);
    }
    float tcx = std::clamp(sbar_x + sbar_w * prog, sbar_x + 4.0f, sbar_x + sbar_w - 4.0f);
    v_circle(draw, tcx, sy + 8.0f, 3.8f + 1.5f * sk_t, 0xFFFFFFFF);
    double dur = st.duration;
    hits.push_back({sbar_x, sy - 4.0f, sbar_w, 24.0f, [this, sid, sbar_x, sbar_w, dur](float lx, float) {
        start_slider_drag(DragKind::Seek, sid, sbar_x, sbar_w, dur, lx);
    }});

    float cy = pad + art_sz + 12.0f;
    float ch = 44.0f;
    draw->fill_rounded_rect(draw->internal_ctx, pad, cy, w - pad * 2.0f, ch, 12.0f, pal.surface_dock);
    draw->stroke_rounded_rect(draw->internal_ctx, pad, cy, w - pad * 2.0f, ch, 12.0f, 0.8f, 0x14FFFFFF);

    float x = pad + 8.0f;
    float mid_y = cy + ch * 0.5f;

    float sh_t = step_anim(sid + ":sh", hit_rect(hx, hy, x, cy + 7.0f, 30.0f, 30.0f), dt, any_anim);
    if (st.is_shuffled || sh_t > 0.01f) {
        uint32_t bg = st.is_shuffled ? pal.accent_soft : with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(sh_t * 210.0f)));
        draw->fill_rounded_rect(draw->internal_ctx, x, cy + 7.0f, 30.0f, 30.0f, 9.0f, bg);
    }
    draw_icon_shuffle(draw, x + 15.0f, mid_y, 14.0f, st.is_shuffled ? pal.accent_top : lerp_argb(pal.text_muted, 0xFFFFFFFF, sh_t));
    hits.push_back({x, cy, 30.0f, ch, [this](float, float) { engine_.toggle_shuffle(); }});
    x += 34.0f;

    float pv_t = step_anim(sid + ":pv", hit_rect(hx, hy, x, cy + 7.0f, 30.0f, 30.0f), dt, any_anim);
    if (pv_t > 0.01f) draw->fill_rounded_rect(draw->internal_ctx, x, cy + 7.0f, 30.0f, 30.0f, 9.0f, with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(pv_t * 220.0f))));
    draw_icon_prev(draw, x + 15.0f, mid_y, 14.0f, lerp_argb(pal.text_primary, 0xFFFFFFFF, pv_t));
    hits.push_back({x, cy, 30.0f, ch, [this](float, float) { engine_.prev_track(); }});
    x += 35.0f;

    float pp_t = step_anim(sid + ":pp", hit_rect(hx, hy, x, cy + 4.0f, 36.0f, 36.0f), dt, any_anim);
    v_grad_rr(draw, x, cy + 4.0f, 36.0f, 36.0f, 18.0f, lerp_argb(pal.accent_top, pal.accent_hover, pp_t), pal.accent_bot, false);
    if (st.is_playing) draw_icon_pause(draw, x + 18.0f, mid_y, 14.0f, 0xFFFFFFFF);
    else               draw_icon_play(draw, x + 18.0f, mid_y, 15.0f, 0xFFFFFFFF);
    hits.push_back({x, cy, 36.0f, ch, [this](float, float) { engine_.toggle_play_pause(); }});
    x += 41.0f;

    float nx_t = step_anim(sid + ":nx", hit_rect(hx, hy, x, cy + 7.0f, 30.0f, 30.0f), dt, any_anim);
    if (nx_t > 0.01f) draw->fill_rounded_rect(draw->internal_ctx, x, cy + 7.0f, 30.0f, 30.0f, 9.0f, with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(nx_t * 220.0f))));
    draw_icon_next(draw, x + 15.0f, mid_y, 14.0f, lerp_argb(pal.text_primary, 0xFFFFFFFF, nx_t));
    hits.push_back({x, cy, 30.0f, ch, [this](float, float) { engine_.next_track(); }});
    x += 34.0f;

    bool rep_act = (st.repeat_mode != RepeatMode::None);
    float rp_t = step_anim(sid + ":rp", hit_rect(hx, hy, x, cy + 7.0f, 30.0f, 30.0f), dt, any_anim);
    if (rep_act || rp_t > 0.01f) {
        uint32_t bg = rep_act ? pal.accent_soft : with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(rp_t * 210.0f)));
        draw->fill_rounded_rect(draw->internal_ctx, x, cy + 7.0f, 30.0f, 30.0f, 9.0f, bg);
    }
    draw_icon_repeat(draw, x + 15.0f, mid_y, 15.0f, st.repeat_mode == RepeatMode::One,
                     rep_act ? pal.accent_top : lerp_argb(pal.text_muted, 0xFFFFFFFF, rp_t));
    hits.push_back({x, cy, 30.0f, ch, [this](float, float) { engine_.cycle_repeat(); }});
    x += 36.0f;

    draw->fill_rounded_rect(draw->internal_ctx, x, cy + 11.0f, 1.0f, 22.0f, 0.5f, 0x1EFFFFFF);
    x += 8.0f;

    bool is_like = (st.like_status == LikeStatus::Like);
    bool is_dislike = (st.like_status == LikeStatus::Dislike);
    float lk_t = step_anim(sid + ":lk", hit_rect(hx, hy, x, cy + 7.0f, 30.0f, 30.0f), dt, any_anim);
    if (is_like || lk_t > 0.01f) {
        draw->fill_rounded_rect(draw->internal_ctx, x, cy + 7.0f, 30.0f, 30.0f, 9.0f,
                                is_like ? pal.emerald_soft : with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(lk_t * 210.0f))));
    }
    draw_icon_heart(draw, x + 15.0f, mid_y, 14.5f, is_like, is_like ? pal.emerald : lerp_argb(pal.text_muted, 0xFFFFFFFF, lk_t));
    hits.push_back({x, cy, 30.0f, ch, [this](float, float) { engine_.toggle_like(); }});
    x += 34.0f;

    float dl_t = step_anim(sid + ":dl", hit_rect(hx, hy, x, cy + 7.0f, 30.0f, 30.0f), dt, any_anim);
    if (is_dislike || dl_t > 0.01f) {
        draw->fill_rounded_rect(draw->internal_ctx, x, cy + 7.0f, 30.0f, 30.0f, 9.0f,
                                is_dislike ? pal.coral_soft : with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(dl_t * 210.0f))));
    }
    draw_icon_dislike(draw, x + 15.0f, mid_y, 14.5f, is_dislike ? pal.coral : lerp_argb(pal.text_muted, 0xFFFFFFFF, dl_t));
    hits.push_back({x, cy, 30.0f, ch, [this](float, float) { engine_.toggle_dislike(); }});
    x += 36.0f;

    int eff_vol = dragging_vol ? static_cast<int>(std::round(dsnap.preview_frac * 100.0f))
                               : (st.is_muted ? 0 : st.volume);
    float mt_t = step_anim(sid + ":mt", hit_rect(hx, hy, x, cy + 7.0f, 28.0f, 30.0f), dt, any_anim);
    if (mt_t > 0.01f) draw->fill_rounded_rect(draw->internal_ctx, x, cy + 7.0f, 28.0f, 30.0f, 8.0f, with_alpha(pal.ctrl_hover, static_cast<uint8_t>(std::lround(mt_t * 210.0f))));
    draw_icon_volume(draw, x + 14.0f, mid_y, 14.5f, eff_vol, lerp_argb(pal.text_secondary, 0xFFFFFFFF, mt_t));
    hits.push_back({x, cy, 28.0f, ch, [this](float, float) { engine_.toggle_mute(); }});
    x += 32.0f;

    float pct_w = 36.0f;
    float vol_w = std::max(40.0f, (w - pad - 8.0f - pct_w) - x - 6.0f);
    float vl_t = step_anim(sid + ":vl", dragging_vol || hit_rect(hx, hy, x, cy, vol_w, ch), dt, any_anim);
    float vh = 4.0f + 1.6f * vl_t;
    draw->fill_rounded_rect(draw->internal_ctx, x, mid_y - vh * 0.5f, vol_w, vh, vh * 0.5f, 0x33FFFFFF);
    float vf = static_cast<float>(eff_vol) / 100.0f;
    if (vf > 0.0f) {
        draw->fill_rounded_rect(draw->internal_ctx, x, mid_y - vh * 0.5f, std::max(vh, vol_w * vf), vh, vh * 0.5f,
                                lerp_argb(pal.accent_top, pal.accent_hover, vl_t));
    }
    float vcx = std::clamp(x + vol_w * vf, x + 4.0f, x + vol_w - 4.0f);
    v_circle(draw, vcx, mid_y, 3.8f + 1.4f * vl_t, 0xFFFFFFFF);
    float vx = x;
    hits.push_back({vx, cy, vol_w, ch, [this, sid, vx, vol_w](float lx, float) {
        start_slider_drag(DragKind::Volume, sid, vx, vol_w, 0.0, lx);
    }});

    std::string pct = std::to_string(eff_vol) + "%";
    draw->draw_text(draw->internal_ctx, pct.c_str(), w - pad - pct_w - 4.0f, cy, pct_w, ch, 10.5f, 0, 1, 1, 1, pal.text_muted);

    if (any_anim && draw->request_anim_frame) {
        draw->request_anim_frame(draw->internal_ctx);
    }

    std::lock_guard<std::mutex> lk(hit_mtx_);
    hit_regions_[sid] = std::move(hits);
}

int WidgetsUi::handle_dock_drawer_click(float x, float y, float, float) {
    const std::string sid = "__dock_drawer__";
    std::function<void(float, float)> matched;
    {
        std::lock_guard<std::mutex> lk(hit_mtx_);
        auto it = hit_regions_.find(sid);
        if (it != hit_regions_.end()) {
            for (const auto& r : it->second) {
                if (x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h) {
                    matched = r.action;
                    break;
                }
            }
        }
    }
    if (matched) {
        matched(x, y);
        if (request_redraw_) request_redraw_();
        return 1;
    }
    return 0;
}

void WidgetsUi::render_widget(const char* tile_id, const char* default_style,
                              float width, float height, const OvergridDrawApi* raw_draw) {
    if (!raw_draw || width < 40.0f || height < 40.0f) return;

    OvergridDrawApi safe_draw{};
    const OvergridDrawApi* draw = raw_draw;
    if (!has_v4_draw_) {
        safe_draw.internal_ctx        = raw_draw->internal_ctx;
        safe_draw.fill_rounded_rect   = raw_draw->fill_rounded_rect;
        safe_draw.stroke_rounded_rect = raw_draw->stroke_rounded_rect;
        safe_draw.draw_text           = raw_draw->draw_text;
        safe_draw.get_theme_color     = raw_draw->get_theme_color;
        safe_draw.hover_x             = -10000.0f;
        safe_draw.hover_y             = -10000.0f;
        safe_draw.now_sec             = static_cast<double>(GetTickCount64()) / 1000.0;
        draw = &safe_draw;
    }

    std::string tid = tile_id ? tile_id : "default";
    std::string def_style = default_style ? default_style : "Studio";

    float dt = compute_dt(tid, draw);
    double now_sec = (draw->now_sec > 0.0) ? draw->now_sec : (static_cast<double>(GetTickCount64()) / 1000.0);
    float hx = overlay_open_.load() ? draw->hover_x : -10000.0f;
    float hy = overlay_open_.load() ? draw->hover_y : -10000.0f;
    bool any_anim = false;

    TileState ts = settings_.get_tile_state(tid, def_style);
    PlayerState st = engine_.state_snapshot();
    ArtworkEntry art = artwork_.get_or_fetch(st.artwork_url);
    Palette pal = build_palette();

    std::vector<HitRegion> hits;
    hits.reserve(36);

    bool use_studio = (ts.style == "Studio") && (width >= 490.0f && height >= 200.0f);
    if (use_studio) {
        render_studio(draw, pal, tid, ts, st, art, width, height, hx, hy, dt, now_sec, any_anim, hits);
    } else {
        render_compact(draw, pal, tid, ts, st, art, width, height, hx, hy, dt, now_sec, any_anim, hits);
    }

    ReactionToast toast = engine_.reaction_toast();
    if (!toast.text.empty()) {
        draw_reaction_toast(draw, pal, toast, width, height);
    }

    if (any_anim && draw->request_anim_frame) {
        draw->request_anim_frame(draw->internal_ctx);
    }

    std::lock_guard<std::mutex> lk(hit_mtx_);
    hit_regions_[tid] = std::move(hits);
}

int WidgetsUi::handle_click(const char* tile_id, const char*,
                            float x, float y, float, float) {
    std::string tid = tile_id ? tile_id : "default";

    std::function<void(float, float)> matched;
    {
        std::lock_guard<std::mutex> lk(hit_mtx_);
        auto it = hit_regions_.find(tid);
        if (it != hit_regions_.end()) {
            for (const auto& r : it->second) {
                if (x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h) {
                    matched = r.action;
                    break;
                }
            }
        }
    }
    if (matched) {
        matched(x, y);
        return 1;
    }
    return 0;
}

} // namespace ytm
