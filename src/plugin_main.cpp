#include "overgrid_plugin_sdk.h"
#include "settings.hpp"
#include "artwork_cache.hpp"
#include "ytm_engine.hpp"
#include "widgets_ui.hpp"

#include <memory>
#include <string>

namespace {

struct PluginRuntime {
    OvergridHostApi host{};
    int host_abi = 3;
    std::string plugin_id;
    std::unique_ptr<ytm::SettingsStore> settings;
    std::unique_ptr<ytm::ArtworkCache> artwork;
    std::unique_ptr<ytm::YtmEngine> engine;
    std::unique_ptr<ytm::WidgetsUi> widgets;
};

std::unique_ptr<PluginRuntime> g_rt;

void request_host_redraw() {
    if (g_rt && g_rt->host.request_redraw && g_rt->host.host_handle) {
        g_rt->host.request_redraw(g_rt->host.host_handle);
    }
}

void resize_host_tile(const std::string& tile_id, double w, double h) {
    if (g_rt && g_rt->host.resize_tile && g_rt->host.host_handle && !tile_id.empty()) {
        g_rt->host.resize_tile(g_rt->host.host_handle, tile_id.c_str(), w, h);
    }
}

void dock_tab_render_icon(float w, float h, int is_active, int is_hovered, const OvergridDrawApi* draw, void*) {
    try {
        if (g_rt && g_rt->widgets) g_rt->widgets->render_dock_icon(w, h, is_active != 0, is_hovered != 0, draw);
    } catch (...) {}
}

void dock_tab_render_drawer(float w, float h, const OvergridDrawApi* draw, void*) {
    try {
        if (g_rt && g_rt->widgets) g_rt->widgets->render_dock_drawer(w, h, draw);
    } catch (...) {}
}

int dock_tab_click_drawer(float lx, float ly, float w, float h, void*) {
    try {
        if (g_rt && g_rt->widgets) {
            int handled = g_rt->widgets->handle_dock_drawer_click(lx, ly, w, h);
            if (handled) request_host_redraw();
            return handled;
        }
    } catch (...) {}
    return 0;
}

void log_to_host(bool is_error, const std::string& msg) {
    if (!g_rt || !g_rt->host.host_handle) return;
    if (is_error && g_rt->host.log_error) {
        g_rt->host.log_error(g_rt->host.host_handle, g_rt->plugin_id.c_str(), msg.c_str());
    } else if (!is_error && g_rt->host.log_info) {
        g_rt->host.log_info(g_rt->host.host_handle, g_rt->plugin_id.c_str(), msg.c_str());
    }
}

void studio_on_render(const char* tile_id, float w, float h, const OvergridDrawApi* draw, void*) {
    try {
        if (g_rt && g_rt->widgets) g_rt->widgets->render_widget(tile_id, "Studio", w, h, draw);
    } catch (...) {}
}
int studio_on_click(const char* tile_id, float lx, float ly, float w, float h, void*) {
    try {
        if (g_rt && g_rt->widgets) {
            int handled = g_rt->widgets->handle_click(tile_id, "Studio", lx, ly, w, h);
            if (handled) request_host_redraw();
            return handled;
        }
    } catch (...) {}
    return 0;
}

void compact_on_render(const char* tile_id, float w, float h, const OvergridDrawApi* draw, void*) {
    try {
        if (g_rt && g_rt->widgets) g_rt->widgets->render_widget(tile_id, "Compact", w, h, draw);
    } catch (...) {}
}
int compact_on_click(const char* tile_id, float lx, float ly, float w, float h, void*) {
    try {
        if (g_rt && g_rt->widgets) {
            int handled = g_rt->widgets->handle_click(tile_id, "Compact", lx, ly, w, h);
            if (handled) request_host_redraw();
            return handled;
        }
    } catch (...) {}
    return 0;
}

void on_overlay_toggling(void* ctx_struct, void*) {
    try {
        if (!ctx_struct || !g_rt) return;
        auto* ctx = static_cast<OvergridOverlayToggleCtx*>(ctx_struct);
        bool open = (ctx->target_open != 0);
        if (g_rt->widgets) g_rt->widgets->set_overlay_opacity_state(open, ctx->hidden_opacity);
        if (g_rt->engine) g_rt->engine->on_overlay_visibility_changed(open);
        request_host_redraw();
    } catch (...) {}
}

void on_dockbar_visibility(void* ctx_struct, void*) {
    try {
        if (!ctx_struct || !g_rt || !g_rt->engine) return;
        auto* ctx = static_cast<OvergridDockBarVisCtx*>(ctx_struct);
        g_rt->engine->on_dockbar_visibility_changed(ctx->is_visible != 0, static_cast<int>(ctx->edge));
    } catch (...) {}
}

void on_tile_moving(void* ctx_struct, void*) {
    try {
        if (!ctx_struct || !g_rt || !g_rt->widgets) return;
        auto* ctx = static_cast<OvergridTileMoveCtx*>(ctx_struct);
        if (ctx->tile.id) g_rt->widgets->on_tile_moved(ctx->tile.id, ctx->proposed_x, ctx->proposed_y);
    } catch (...) {}
}

void on_dock_badge_click(void*) {
    if (g_rt && g_rt->engine) g_rt->engine->show_panel(false);
}
void on_tray_play_pause(void*) {
    if (g_rt && g_rt->engine) g_rt->engine->toggle_play_pause();
}
void on_tray_next(void*) {
    if (g_rt && g_rt->engine) g_rt->engine->next_track();
}
void on_tray_open_window(void*) {
    if (g_rt && g_rt->engine) g_rt->engine->show_panel(false);
}

} // namespace

extern "C" {

__declspec(dllexport) int overgrid_plugin_init(const OvergridHostApi* api) {
    if (!api || api->abi_version < OVERGRID_PLUGIN_ABI_VERSION) {
        return -1;
    }

    g_rt = std::make_unique<PluginRuntime>();
    g_rt->host_abi = api->abi_version;

    g_rt->host.abi_version          = api->abi_version;
    g_rt->host.host_handle          = api->host_handle;
    g_rt->host.plugin_id            = api->plugin_id;
    g_rt->host.plugin_data_dir_utf8 = api->plugin_data_dir_utf8;
    g_rt->host.log_info             = api->log_info;
    g_rt->host.log_error            = api->log_error;
    g_rt->host.show_notification    = api->show_notification;
    g_rt->host.register_hook        = api->register_hook;
    g_rt->host.register_widget      = api->register_widget;
    g_rt->host.register_dock_badge  = api->register_dock_badge;
    g_rt->host.register_tile_action = api->register_tile_action;
    g_rt->host.register_tray_item   = api->register_tray_item;
    g_rt->host.push_theme_token     = api->push_theme_token;
    g_rt->host.request_redraw       = api->request_redraw;
    if (api->abi_version >= OVERGRID_PLUGIN_ABI_VERSION_V4) {
        g_rt->host.resize_tile       = api->resize_tile;
        g_rt->host.register_dock_tab = api->register_dock_tab;
    }

    g_rt->plugin_id = api->plugin_id ? api->plugin_id : "ytmusic.player";

    g_rt->settings = std::make_unique<ytm::SettingsStore>();
    if (api->plugin_data_dir_utf8 && api->plugin_data_dir_utf8[0] != '\0') {
        g_rt->settings->set_data_dir(api->plugin_data_dir_utf8);
    }
    g_rt->settings->load();

    g_rt->artwork = std::make_unique<ytm::ArtworkCache>();
    g_rt->artwork->start([]() { request_host_redraw(); });

    g_rt->engine = std::make_unique<ytm::YtmEngine>(*g_rt->settings, *g_rt->artwork);
    g_rt->engine->start(
        []() { request_host_redraw(); },
        [](bool is_err, const std::string& m) { log_to_host(is_err, m); }
    );

    g_rt->widgets = std::make_unique<ytm::WidgetsUi>(
        *g_rt->engine, *g_rt->settings, *g_rt->artwork,
        []() { request_host_redraw(); },
        [](const std::string& tid, double w, double h) { resize_host_tile(tid, w, h); },
        g_rt->host_abi >= OVERGRID_PLUGIN_ABI_VERSION_V4);

    g_rt->engine->set_wheel_callbacks(
        []() { return g_rt && g_rt->widgets && g_rt->widgets->is_list_hovered(); },
        [](int delta) { return g_rt && g_rt->widgets && g_rt->widgets->handle_mouse_wheel(delta); }
    );

    if (g_rt->host.register_widget) {
        OvergridWidgetDesc studio{};
        studio.type_id = "ytmusic-glass";
        studio.display_name = "YT Music Студия";
        studio.icon_utf8 = "▤";
        studio.default_width = ytm::WidgetsUi::kStudioDefaultW;
        studio.default_height = ytm::WidgetsUi::kStudioDefaultH;
        studio.refresh_interval_ms = 250;
        studio.on_render = studio_on_render;
        studio.on_click = studio_on_click;
        studio.user_data = nullptr;
        g_rt->host.register_widget(g_rt->host.host_handle, g_rt->plugin_id.c_str(), &studio);

        OvergridWidgetDesc compact{};
        compact.type_id = "ytmusic-compact";
        compact.display_name = "YT Music Мини";
        compact.icon_utf8 = "♪";
        compact.default_width = ytm::WidgetsUi::kMiniDefaultW;
        compact.default_height = ytm::WidgetsUi::kMiniDefaultH;
        compact.refresh_interval_ms = 250;
        compact.on_render = compact_on_render;
        compact.on_click = compact_on_click;
        compact.user_data = nullptr;
        g_rt->host.register_widget(g_rt->host.host_handle, g_rt->plugin_id.c_str(), &compact);
    }

    if (g_rt->host_abi >= OVERGRID_PLUGIN_ABI_VERSION_V4 && g_rt->host.register_dock_tab) {
        OvergridDockTabDesc dtab{};
        dtab.id = "player";
        dtab.tooltip_utf8 = "YouTube Music";
        dtab.drawer_width = ytm::WidgetsUi::kDockDrawerW;
        dtab.drawer_height = ytm::WidgetsUi::kDockDrawerH;
        dtab.on_render_icon = dock_tab_render_icon;
        dtab.on_render_drawer = dock_tab_render_drawer;
        dtab.on_click_drawer = dock_tab_click_drawer;
        dtab.user_data = nullptr;
        g_rt->host.register_dock_tab(g_rt->host.host_handle, g_rt->plugin_id.c_str(), &dtab);
    } else if (g_rt->host.register_dock_badge) {
        g_rt->host.register_dock_badge(g_rt->host.host_handle, g_rt->plugin_id.c_str(),
                                       "♪ YT Music", "Открыть YouTube Music", on_dock_badge_click, nullptr);
    }

    if (api->register_tray_item) {
        api->register_tray_item(api->host_handle, g_rt->plugin_id.c_str(),
                                "YT Music: Плей / Пауза", on_tray_play_pause, nullptr);
        api->register_tray_item(api->host_handle, g_rt->plugin_id.c_str(),
                                "YT Music: Следующий трек", on_tray_next, nullptr);
        api->register_tray_item(api->host_handle, g_rt->plugin_id.c_str(),
                                "YT Music: Открыть окно / Войти", on_tray_open_window, nullptr);
    }

    if (api->register_hook) {
        api->register_hook(api->host_handle, g_rt->plugin_id.c_str(),
                           OVERGRID_HOOK_OVERLAY_TOGGLING, 0, on_overlay_toggling, nullptr);
        api->register_hook(api->host_handle, g_rt->plugin_id.c_str(),
                           OVERGRID_HOOK_DOCKBAR_VISIBILITY, 0, on_dockbar_visibility, nullptr);
        api->register_hook(api->host_handle, g_rt->plugin_id.c_str(),
                           OVERGRID_HOOK_TILE_MOVING, 0, on_tile_moving, nullptr);
    }

    log_to_host(false, "YouTube Music Player v1.1.0 initialized.");
    return 0;
}

__declspec(dllexport) void overgrid_plugin_shutdown(void) {
    if (!g_rt) return;
    log_to_host(false, "YouTube Music Player shutting down.");
    if (g_rt->widgets) g_rt->widgets.reset();
    if (g_rt->engine) g_rt->engine->stop();
    if (g_rt->artwork) g_rt->artwork->stop();
    if (g_rt->settings) {
        g_rt->settings->save();
        g_rt->settings->save_tiles();
    }
    g_rt.reset();
}

} // extern "C"
