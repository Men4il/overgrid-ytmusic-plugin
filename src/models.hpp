#pragma once

#include <string>
#include <vector>
#include <map>
#include <cstdint>

namespace ytm {

enum class LikeStatus {
    Indifferent = 0,
    Like = 1,
    Dislike = 2
};

enum class RepeatMode {
    None = 0,
    All = 1,
    One = 2
};

struct TrackItem {
    int index = 0;
    std::string title;
    std::string artist;
    std::string duration;
    std::string thumbnail_url;
    bool is_selected = false;
    std::string source = "queue";   // "queue" | "page" | "search" | "playlist"
    std::string item_type = "track"; // "track" | "playlist"
    std::string url;
    std::string video_id;
};

struct PlaylistItem {
    std::string id;
    std::string title;
    std::string subtitle;
    std::string url;
    std::string thumbnail_url;
    bool is_custom = false;
    bool is_built_in = false;
    std::string badge = "playlist"; // liked, custom, playlist
};

struct PlayerState {
    bool is_ready = false;
    bool is_loaded = false;
    bool is_signed_in = false;
    std::string status_text = "Инициализация YouTube Music...";
    std::string error_text;

    std::string title = "YouTube Music";
    std::string artist = "Выберите плейлист или войдите в аккаунт";
    std::string album;
    std::string artwork_url;

    bool is_playing = false;
    double current_time = 0.0;
    double duration = 0.0;
    int volume = 80;
    bool is_muted = false;

    LikeStatus like_status = LikeStatus::Indifferent;
    RepeatMode repeat_mode = RepeatMode::None;
    bool is_shuffled = false;

    std::string current_url;
    std::string playlist_id;
    std::string video_id;

    bool is_searching = false;
    std::string last_search_query;

    std::vector<TrackItem> queue;
    std::vector<PlaylistItem> account_playlists;
    std::vector<TrackItem> search_results;

    std::string browsing_playlist_id;
    std::string browsing_playlist_title;
    bool is_loading_playlist_tracks = false;
    std::vector<TrackItem> playlist_tracks;

    uint64_t state_revision = 0;
    uint64_t list_revision = 0;

    bool has_active_track() const {
        return !title.empty() && title != "YouTube Music";
    }
};

struct BrowserInfo {
    std::string id;       // "zen", "chrome", "edge", "yandex", "brave", "operagx", "opera", "vivaldi", "chromium", "firefox", ...
    std::string name;
    std::string exe_path;
    bool is_embedded = false;
    bool is_chromium = false;
    bool is_default = false;
    int extension_count = 0;
};

struct ExtensionInfo {
    std::string source_path;
    std::string name;
    std::string version;
    std::string browser_id;
    std::string browser_name;
    std::string profile_name;
    std::string popup_path;
    std::string options_path;
    std::string chrome_ext_id; // 32-char Chromium extension ID extracted from folder path
    bool is_custom = false;
    bool is_enabled = false;
    bool is_loaded = false;
    std::string loaded_id;
    std::string last_error;

    bool has_ui_page() const {
        return !popup_path.empty() || !options_path.empty();
    }
    std::string preferred_ui_page() const {
        return !popup_path.empty() ? popup_path : options_path;
    }
};

struct PluginSettings {
    std::vector<PlaylistItem> custom_playlists;
    std::string last_playlist_url;
    int volume = 80;
    bool has_signed_in = false;

    std::string selected_browser_id;
    std::string selected_browser_path;
    bool extensions_enabled = false;
    std::vector<std::string> enabled_extension_paths;
    std::vector<std::string> custom_extension_folders;
    std::map<std::string, std::string> loaded_extension_ids;
};

struct TileState {
    std::string style = "Studio";      // "Studio" | "Compact"
    std::string tab = "playlists";     // "playlists" | "queue" | "search"
    bool drawer_open = false;
    bool remaining_time = false;
    int scroll_offset = 0;
    double auto_w = 680.0;
    double auto_h = 365.0;
};

struct ReactionToast {
    std::string text;
    int kind = 0; // 0 = neutral, 1 = like (green), 2 = dislike (red)
    uint64_t expire_tick_ms = 0;
};

} // namespace ytm
