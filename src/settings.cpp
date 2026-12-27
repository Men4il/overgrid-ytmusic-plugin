#include "settings.hpp"
#include "json_mini.hpp"
#include "utf_util.hpp"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <set>

namespace ytm {

void SettingsStore::set_data_dir(const std::string& dir_utf8) {
    std::lock_guard<std::mutex> lk(mtx_);
    data_dir_ = dir_utf8;
    if (!data_dir_.empty()) {
        std::wstring wdir = utf8_to_wide(data_dir_);
        CreateDirectoryW(wdir.c_str(), nullptr);
    }
}

std::string SettingsStore::data_dir() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return data_dir_;
}

bool SettingsStore::read_file_all(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > 8 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD read = 0;
    bool ok = true;
    if (sz.QuadPart > 0) {
        ok = ReadFile(h, out.data(), static_cast<DWORD>(sz.QuadPart), &read, nullptr) != 0;
        out.resize(read);
    }
    CloseHandle(h);
    return ok;
}

bool SettingsStore::write_file_atomic(const std::wstring& path, const std::string& content) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = true;
    if (!content.empty()) {
        ok = WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) != 0 &&
             written == content.size();
    }
    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

void SettingsStore::load() {
    std::lock_guard<std::mutex> lk(mtx_);
    settings_ = PluginSettings{};
    tiles_.clear();
    if (data_dir_.empty()) return;

    std::string raw;
    std::wstring path = utf8_to_wide(data_dir_ + "\\settings.json");
    if (read_file_all(path, raw)) {
        JsonValue root;
        if (json_parse(raw, root) && root.is_object()) {
            settings_.last_playlist_url = root.get_string("lastPlaylistUrl", "");
            settings_.volume = std::clamp(root.get_int("volume", 80), 0, 100);
            settings_.has_signed_in = root.get_bool("hasSignedIn", false);
            settings_.selected_browser_id = root.get_string("selectedBrowserId", "");
            settings_.selected_browser_path = root.get_string("selectedBrowserPath", "");
            settings_.extensions_enabled = root.get_bool("extensionsEnabled", false);

            if (const auto* arr = root.get("enabledExtensionPaths"); arr && arr->is_array()) {
                for (const auto& item : arr->as_array()) {
                    if (item.is_string() && !item.as_string().empty()) {
                        settings_.enabled_extension_paths.push_back(item.as_string());
                    }
                }
            }
            if (const auto* arr = root.get("customExtensionFolders"); arr && arr->is_array()) {
                for (const auto& item : arr->as_array()) {
                    if (item.is_string() && !item.as_string().empty()) {
                        settings_.custom_extension_folders.push_back(item.as_string());
                    }
                }
            }
            if (const auto* mp = root.get("loadedExtensionIds"); mp && mp->is_object()) {
                for (const auto& [k, v] : mp->as_object()) {
                    if (v.is_string()) settings_.loaded_extension_ids[k] = v.as_string();
                }
            }
            if (const auto* pls = root.get("customPlaylists"); pls && pls->is_array()) {
                for (const auto& p : pls->as_array()) {
                    if (!p.is_object()) continue;
                    PlaylistItem item;
                    item.id = p.get_string("id");
                    item.title = p.get_string("title");
                    item.subtitle = p.get_string("subtitle", "Сохранённый плейлист");
                    item.url = p.get_string("url");
                    item.thumbnail_url = p.get_string("thumbnailUrl");
                    item.is_custom = true;
                    item.is_built_in = false;
                    item.badge = p.get_string("badge", "custom");
                    if (!item.id.empty() && !item.url.empty()) {
                        settings_.custom_playlists.push_back(std::move(item));
                    }
                }
            }
        }
    }

    std::string raw_tiles;
    std::wstring tiles_path = utf8_to_wide(data_dir_ + "\\tiles.json");
    if (read_file_all(tiles_path, raw_tiles)) {
        JsonValue root;
        if (json_parse(raw_tiles, root) && root.is_object()) {
            for (const auto& [tid, val] : root.as_object()) {
                if (!val.is_object()) continue;
                TileState st;
                st.style = val.get_string("style", "Studio");
                st.tab = val.get_string("tab", "playlists");
                st.drawer_open = val.get_bool("drawer", false);
                st.remaining_time = val.get_bool("remainingTime", false);
                st.auto_w = val.get_double("autoW", 680.0);
                st.auto_h = val.get_double("autoH", 365.0);
                tiles_[tid] = st;
            }
        }
    }
}

void SettingsStore::save() {
    std::string serialized;
    std::wstring path;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (data_dir_.empty()) return;
        path = utf8_to_wide(data_dir_ + "\\settings.json");

        JsonObject root;
        root["lastPlaylistUrl"] = settings_.last_playlist_url;
        root["volume"] = settings_.volume;
        root["hasSignedIn"] = settings_.has_signed_in;
        root["selectedBrowserId"] = settings_.selected_browser_id;
        root["selectedBrowserPath"] = settings_.selected_browser_path;
        root["extensionsEnabled"] = settings_.extensions_enabled;

        JsonArray en_exts;
        for (const auto& p : settings_.enabled_extension_paths) en_exts.emplace_back(p);
        root["enabledExtensionPaths"] = std::move(en_exts);

        JsonArray cust_exts;
        for (const auto& p : settings_.custom_extension_folders) cust_exts.emplace_back(p);
        root["customExtensionFolders"] = std::move(cust_exts);

        JsonObject id_map;
        for (const auto& [k, v] : settings_.loaded_extension_ids) id_map[k] = v;
        root["loadedExtensionIds"] = std::move(id_map);

        JsonArray pls;
        for (const auto& item : settings_.custom_playlists) {
            JsonObject po;
            po["id"] = item.id;
            po["title"] = item.title;
            po["subtitle"] = item.subtitle;
            po["url"] = item.url;
            po["thumbnailUrl"] = item.thumbnail_url;
            po["badge"] = item.badge;
            pls.emplace_back(std::move(po));
        }
        root["customPlaylists"] = std::move(pls);
        serialized = json_dump(JsonValue(std::move(root)), 2);
    }
    write_file_atomic(path, serialized);
}

void SettingsStore::save_tiles() {
    std::string serialized;
    std::wstring path;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (data_dir_.empty()) return;
        path = utf8_to_wide(data_dir_ + "\\tiles.json");

        JsonObject root;
        for (const auto& [tid, st] : tiles_) {
            JsonObject to;
            to["style"] = st.style;
            to["tab"] = st.tab;
            to["drawer"] = st.drawer_open;
            to["remainingTime"] = st.remaining_time;
            to["autoW"] = st.auto_w;
            to["autoH"] = st.auto_h;
            root[tid] = std::move(to);
        }
        serialized = json_dump(JsonValue(std::move(root)), 2);
    }
    write_file_atomic(path, serialized);
}

PluginSettings SettingsStore::snapshot() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return settings_;
}

void SettingsStore::update(const PluginSettings& s) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        settings_ = s;
    }
    save();
}

void SettingsStore::set_volume(int vol) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        settings_.volume = std::clamp(vol, 0, 100);
    }
    save();
}

void SettingsStore::set_last_playlist_url(const std::string& url) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        settings_.last_playlist_url = url;
    }
    save();
}

void SettingsStore::set_has_signed_in(bool v) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (settings_.has_signed_in != v) {
            settings_.has_signed_in = v;
            changed = true;
        }
    }
    if (changed) save();
}

static bool is_valid_id_chars(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (!(std::isalnum(c) || c == '_' || c == '-')) return false;
    }
    return true;
}

static std::string extract_query_param(const std::string& url, const std::string& key) {
    std::string needle = key + "=";
    size_t q = url.find('?');
    if (q == std::string::npos) return {};
    size_t pos = q + 1;
    while (pos < url.size()) {
        size_t amp = url.find('&', pos);
        std::string part = (amp == std::string::npos) ? url.substr(pos) : url.substr(pos, amp - pos);
        if (part.rfind(needle, 0) == 0) {
            std::string val = part.substr(needle.size());
            size_t hash = val.find('#');
            if (hash != std::string::npos) val.resize(hash);
            return val;
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return {};
}

ParsedPlaylistInput SettingsStore::parse_playlist_input(const std::string& raw_url_or_id, const std::string& raw_title) const {
    ParsedPlaylistInput res;
    std::string input = trim_copy(raw_url_or_id);
    std::string title = trim_copy(raw_title);

    if (input.empty()) {
        res.error = "Введите ссылку на плейлист или трек YouTube Music.";
        return res;
    }

    std::string lower = to_lower_ascii(input);

    std::string list_id = extract_query_param(input, "list");
    if (!list_id.empty() && is_valid_id_chars(list_id)) {
        res.ok = true;
        res.id = list_id;
        res.url = "https://music.youtube.com/playlist?list=" + list_id;
        res.title = title;
        return res;
    }

    if (lower.find("youtube.com") != std::string::npos) {
        std::string vid = extract_query_param(input, "v");
        if (!vid.empty() && is_valid_id_chars(vid)) {
            res.ok = true;
            res.id = vid;
            res.url = "https://music.youtube.com/watch?v=" + vid;
            res.title = title;
            return res;
        }
        size_t scheme = lower.find("://");
        if (scheme != std::string::npos) {
            size_t slash = input.find('/', scheme + 3);
            if (slash != std::string::npos && slash + 1 < input.size()) {
                std::string path = input.substr(slash);
                res.ok = true;
                res.id = "yt_" + std::to_string(fnv1a_64(path));
                res.url = "https://music.youtube.com" + path;
                res.title = title;
                return res;
            }
        }
    }

    size_t yb = lower.find("youtu.be/");
    if (yb != std::string::npos) {
        std::string rest = input.substr(yb + 9);
        size_t cut = rest.find_first_of("?&#/");
        std::string vid = (cut == std::string::npos) ? rest : rest.substr(0, cut);
        if (!vid.empty() && is_valid_id_chars(vid)) {
            res.ok = true;
            res.id = vid;
            res.url = "https://music.youtube.com/watch?v=" + vid;
            res.title = title;
            return res;
        }
    }

    if (iequals_ascii(input, "LM") || (input.size() >= 10 && is_valid_id_chars(input))) {
        res.ok = true;
        res.id = iequals_ascii(input, "LM") ? "LM" : input;
        res.url = "https://music.youtube.com/playlist?list=" + res.id;
        res.title = title;
        return res;
    }

    res.error = "Неверный формат ссылки. Вставьте URL вида https://music.youtube.com/playlist?list=...";
    return res;
}

bool SettingsStore::add_custom_playlist(const std::string& raw_url_or_id, const std::string& raw_title,
                                        PlaylistItem& out_item, std::string& out_error) {
    ParsedPlaylistInput parsed = parse_playlist_input(raw_url_or_id, raw_title);
    if (!parsed.ok) {
        out_error = parsed.error;
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(mtx_);
        auto& vec = settings_.custom_playlists;
        vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const PlaylistItem& p) {
            return iequals_ascii(p.id, parsed.id) || iequals_ascii(p.url, parsed.url);
        }), vec.end());

        PlaylistItem item;
        item.id = parsed.id;
        item.url = parsed.url;
        item.title = parsed.title.empty()
            ? ("Плейлист #" + std::to_string(vec.size() + 1))
            : parsed.title;
        item.subtitle = "Сохранённый плейлист";
        item.is_custom = true;
        item.is_built_in = false;
        item.badge = "custom";
        vec.insert(vec.begin(), item);
        out_item = item;
    }
    save();
    return true;
}

bool SettingsStore::remove_custom_playlist(const std::string& id) {
    bool removed = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        auto& vec = settings_.custom_playlists;
        size_t before = vec.size();
        vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const PlaylistItem& p) {
            return iequals_ascii(p.id, id);
        }), vec.end());
        removed = vec.size() != before;
    }
    if (removed) save();
    return removed;
}

std::vector<PlaylistItem> SettingsStore::build_merged_playlists(const std::vector<PlaylistItem>& account_playlists) const {
    std::vector<PlaylistItem> custom_copy;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        custom_copy = settings_.custom_playlists;
    }

    std::vector<PlaylistItem> out;
    std::set<std::string> seen_ids;
    std::set<std::string> seen_urls;

    auto try_add = [&](const PlaylistItem& p) {
        std::string lid = to_lower_ascii(p.id);
        std::string lurl = to_lower_ascii(p.url);
        if (!lid.empty() && seen_ids.count(lid)) return;
        if (!lurl.empty() && seen_urls.count(lurl)) return;
        if (!lid.empty()) seen_ids.insert(lid);
        if (!lurl.empty()) seen_urls.insert(lurl);
        out.push_back(p);
    };

    for (const auto& p : custom_copy) try_add(p);
    for (const auto& p : account_playlists) try_add(p);
    return out;
}

TileState SettingsStore::get_tile_state(const std::string& tile_id, const std::string& default_style) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = tiles_.find(tile_id);
    if (it != tiles_.end()) return it->second;
    TileState st;
    st.style = default_style;
    if (default_style == "Compact") {
        st.auto_w = 440.0;
        st.auto_h = 124.0;
    }
    return st;
}

void SettingsStore::set_tile_state(const std::string& tile_id, const TileState& st) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        tiles_[tile_id] = st;
    }
    save_tiles();
}

void SettingsStore::set_tile_scroll(const std::string& tile_id, int scroll_offset) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = tiles_.find(tile_id);
    if (it != tiles_.end()) {
        it->second.scroll_offset = std::max(0, scroll_offset);
    } else {
        TileState st;
        st.scroll_offset = std::max(0, scroll_offset);
        tiles_[tile_id] = st;
    }
}

void SettingsStore::reset_all_search_scrolls() {
    std::lock_guard<std::mutex> lk(mtx_);
    for (auto& [tid, st] : tiles_) {
        if (st.tab == "search") {
            st.scroll_offset = 0;
        }
    }
}

} // namespace ytm
