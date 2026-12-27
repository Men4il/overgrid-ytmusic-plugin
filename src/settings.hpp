#pragma once

#include "models.hpp"
#include <string>
#include <vector>
#include <map>
#include <mutex>

namespace ytm {

struct ParsedPlaylistInput {
    bool ok = false;
    std::string error;
    std::string id;
    std::string url;
    std::string title;
};

class SettingsStore {
public:
    void set_data_dir(const std::string& dir_utf8);
    std::string data_dir() const;

    void load();
    void save();
    void save_tiles();

    PluginSettings snapshot() const;
    void update(const PluginSettings& s);

    void set_volume(int vol);
    void set_last_playlist_url(const std::string& url);
    void set_has_signed_in(bool v);

    // Custom playlists
    ParsedPlaylistInput parse_playlist_input(const std::string& raw_url_or_id, const std::string& raw_title) const;
    bool add_custom_playlist(const std::string& raw_url_or_id, const std::string& raw_title,
                             PlaylistItem& out_item, std::string& out_error);
    bool remove_custom_playlist(const std::string& id);

    // Merged catalog: custom -> account (deduplicated; no broken hardcoded mixes)
    std::vector<PlaylistItem> build_merged_playlists(const std::vector<PlaylistItem>& account_playlists) const;

    // Per-tile state
    TileState get_tile_state(const std::string& tile_id, const std::string& default_style) const;
    void set_tile_state(const std::string& tile_id, const TileState& st);
    void set_tile_scroll(const std::string& tile_id, int scroll_offset);
    void reset_all_search_scrolls();

private:
    mutable std::mutex mtx_;
    std::string data_dir_;
    PluginSettings settings_;
    std::map<std::string, TileState> tiles_;

    static bool write_file_atomic(const std::wstring& path, const std::string& content);
    static bool read_file_all(const std::wstring& path, std::string& out);
};

} // namespace ytm
