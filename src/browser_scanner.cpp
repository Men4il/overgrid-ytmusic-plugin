#include "browser_scanner.hpp"
#include "json_mini.hpp"
#include "utf_util.hpp"

#include <windows.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <mutex>
#include <set>

namespace fs = std::filesystem;

namespace ytm {

namespace {

std::string env_var(const wchar_t* name) {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH * 2);
    if (n == 0 || n >= MAX_PATH * 2) return {};
    return wide_to_utf8(std::wstring_view(buf, n));
}

bool file_exists_u8(const std::string& p) {
    if (p.empty()) return false;
    std::error_code ec;
    return fs::is_regular_file(fs::path(utf8_to_wide(p)), ec);
}

bool read_text_file(const fs::path& p, std::string& out) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out = oss.str();
    return true;
}

std::string resolve_localized_msg(const fs::path& ext_root, const std::string& raw, const std::string& default_locale) {
    if (raw.size() < 9 || raw.rfind("__MSG_", 0) != 0 || raw.substr(raw.size() - 2) != "__") {
        return raw;
    }
    std::string key = raw.substr(6, raw.size() - 8);
    std::vector<std::string> locales = {"ru", "en", "en_US"};
    if (!default_locale.empty()) locales.insert(locales.begin(), default_locale);

    for (const auto& loc : locales) {
        fs::path mf = ext_root / L"_locales" / utf8_to_wide(loc) / L"messages.json";
        std::string txt;
        if (!read_text_file(mf, txt)) continue;
        JsonValue j;
        if (!json_parse(txt, j) || !j.is_object()) continue;
        for (const auto& [k, v] : j.as_object()) {
            if (iequals_ascii(k, key) && v.is_object()) {
                std::string m = v.get_string("message");
                if (!m.empty()) return m;
            }
        }
    }
    return raw;
}

bool parse_manifest(const fs::path& dir, ExtensionInfo& info, std::string& err) {
    fs::path mp = dir / L"manifest.json";
    std::string raw;
    if (!read_text_file(mp, raw)) {
        err = "Файл manifest.json не найден";
        return false;
    }
    JsonValue j;
    if (!json_parse(raw, j) || !j.is_object()) {
        err = "Некорректный JSON в manifest.json";
        return false;
    }
    std::string def_loc = j.get_string("default_locale");
    std::string name = resolve_localized_msg(dir, j.get_string("name"), def_loc);
    if (name.empty()) name = wide_to_utf8(dir.filename().wstring());
    info.name = name;
    info.version = j.get_string("version", "1.0");
    info.source_path = wide_to_utf8(dir.wstring());

    auto pick_popup = [&](const char* k) -> std::string {
        const JsonValue* sub = j.get(k);
        if (sub && sub->is_object()) return sub->get_string("default_popup");
        return {};
    };
    info.popup_path = pick_popup("action");
    if (info.popup_path.empty()) info.popup_path = pick_popup("browser_action");
    if (info.popup_path.empty()) info.popup_path = pick_popup("page_action");

    if (const JsonValue* opt = j.get("options_ui"); opt && opt->is_object()) {
        info.options_path = opt->get_string("page");
    }
    if (info.options_path.empty()) {
        info.options_path = j.get_string("options_page");
    }
    return true;
}

std::string user_data_dir_for(const std::string& browser_id) {
    std::string local = env_var(L"LOCALAPPDATA");
    std::string roaming = env_var(L"APPDATA");
    if (browser_id == "chrome")   return local + "\\Google\\Chrome\\User Data";
    if (browser_id == "edge")     return local + "\\Microsoft\\Edge\\User Data";
    if (browser_id == "yandex")   return local + "\\Yandex\\YandexBrowser\\User Data";
    if (browser_id == "brave")    return local + "\\BraveSoftware\\Brave-Browser\\User Data";
    if (browser_id == "vivaldi")  return local + "\\Vivaldi\\User Data";
    if (browser_id == "chromium") return local + "\\Chromium\\User Data";
    if (browser_id == "operagx")  return roaming + "\\Opera Software\\Opera GX Stable";
    if (browser_id == "opera")    return roaming + "\\Opera Software\\Opera Stable";
    return {};
}

std::string reg_read_string(HKEY root, const wchar_t* subkey, const wchar_t* value_name) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hkey) != ERROR_SUCCESS) return {};
    DWORD type = 0;
    DWORD cb = 0;
    std::string out;
    if (RegQueryValueExW(hkey, value_name, nullptr, &type, nullptr, &cb) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && cb > 0 && cb < 16384) {
        std::wstring buf(cb / sizeof(wchar_t) + 1, L'\0');
        if (RegQueryValueExW(hkey, value_name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb) == ERROR_SUCCESS) {
            size_t len = wcsnlen(buf.c_str(), buf.size());
            buf.resize(len);
            if (type == REG_EXPAND_SZ) {
                wchar_t exp[MAX_PATH * 4]{};
                DWORD n = ExpandEnvironmentStringsW(buf.c_str(), exp, MAX_PATH * 4);
                if (n > 0 && n < MAX_PATH * 4) buf.assign(exp, n - 1);
            }
            out = wide_to_utf8(buf);
        }
    }
    RegCloseKey(hkey);
    return out;
}

std::string extract_exe_from_command(const std::string& raw_cmd) {
    std::string s = trim_copy(raw_cmd);
    if (s.empty()) return {};
    if (s.front() == '"') {
        size_t end = s.find('"', 1);
        if (end != std::string::npos) return s.substr(1, end - 1);
        return s.substr(1);
    }
    std::string low = to_lower_ascii(s);
    size_t pos = low.find(".exe");
    if (pos != std::string::npos) return s.substr(0, pos + 4);
    size_t sp = s.find(' ');
    return sp != std::string::npos ? s.substr(0, sp) : s;
}

std::string normalize_path_key(const std::string& p) {
    std::string s = to_lower_ascii(trim_copy(p));
    std::replace(s.begin(), s.end(), '/', '\\');
    return s;
}

void classify_browser(const std::string& exe_path, const std::string& display_name,
                      std::string& out_id, std::string& out_name, bool& out_chromium) {
    std::string lp = normalize_path_key(exe_path);
    std::string ln = to_lower_ascii(display_name);
    out_name = display_name;
    out_chromium = false;

    if (lp.find("\\google\\chrome\\") != std::string::npos || lp.ends_with("\\chrome.exe")) {
        out_id = "chrome"; if (out_name.empty()) out_name = "Google Chrome"; out_chromium = true; return;
    }
    if (lp.find("\\microsoft\\edge\\") != std::string::npos || lp.ends_with("\\msedge.exe")) {
        out_id = "edge"; if (out_name.empty()) out_name = "Microsoft Edge"; out_chromium = true; return;
    }
    if (lp.find("yandex") != std::string::npos || ln.find("yandex") != std::string::npos || ln.find("яндекс") != std::string::npos) {
        out_id = "yandex"; if (out_name.empty()) out_name = "Яндекс Браузер"; out_chromium = true; return;
    }
    if (lp.find("brave") != std::string::npos || ln.find("brave") != std::string::npos) {
        out_id = "brave"; if (out_name.empty()) out_name = "Brave"; out_chromium = true; return;
    }
    if (lp.find("opera gx") != std::string::npos || ln.find("opera gx") != std::string::npos) {
        out_id = "operagx"; if (out_name.empty()) out_name = "Opera GX"; out_chromium = true; return;
    }
    if (lp.find("opera") != std::string::npos || ln.find("opera") != std::string::npos) {
        out_id = "opera"; if (out_name.empty()) out_name = "Opera"; out_chromium = true; return;
    }
    if (lp.find("vivaldi") != std::string::npos || ln.find("vivaldi") != std::string::npos) {
        out_id = "vivaldi"; if (out_name.empty()) out_name = "Vivaldi"; out_chromium = true; return;
    }
    if (lp.find("chromium") != std::string::npos || ln.find("chromium") != std::string::npos) {
        out_id = "chromium"; if (out_name.empty()) out_name = "Chromium"; out_chromium = true; return;
    }
    if (lp.find("\\arc\\") != std::string::npos || lp.ends_with("\\arc.exe")) {
        out_id = "arc"; if (out_name.empty()) out_name = "Arc"; out_chromium = true; return;
    }
    if (lp.find("zen browser") != std::string::npos || lp.ends_with("\\zen.exe") || ln.find("zen") != std::string::npos) {
        out_id = "zen"; if (out_name.empty()) out_name = "Zen Browser"; out_chromium = false; return;
    }
    if (lp.find("floorp") != std::string::npos || ln.find("floorp") != std::string::npos) {
        out_id = "floorp"; if (out_name.empty()) out_name = "Floorp"; out_chromium = false; return;
    }
    if (lp.find("librewolf") != std::string::npos || ln.find("librewolf") != std::string::npos) {
        out_id = "librewolf"; if (out_name.empty()) out_name = "LibreWolf"; out_chromium = false; return;
    }
    if (lp.find("waterfox") != std::string::npos || ln.find("waterfox") != std::string::npos) {
        out_id = "waterfox"; if (out_name.empty()) out_name = "Waterfox"; out_chromium = false; return;
    }
    if (lp.find("firefox") != std::string::npos || lp.ends_with("\\firefox.exe")) {
        out_id = "firefox"; if (out_name.empty()) out_name = "Mozilla Firefox"; out_chromium = false; return;
    }

    fs::path ep(utf8_to_wide(exe_path));
    std::string stem = to_lower_ascii(wide_to_utf8(ep.stem().wstring()));
    std::string slug;
    for (char c : stem) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) slug.push_back(c);
    }
    out_id = slug.empty() ? "browser" : slug;
    if (out_name.empty()) out_name = wide_to_utf8(ep.stem().wstring());
}

bool is_valid_chrome_ext_id(const std::string& s) {
    if (s.size() != 32) return false;
    for (char c : s) {
        char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lc < 'a' || lc > 'p') return false;
    }
    return true;
}

std::mutex g_staging_mtx;

} // namespace

std::string BrowserScanner::detect_default_browser_exe() {
    std::string prog_id = reg_read_string(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\https\\UserChoice",
        L"ProgId");
    if (prog_id.empty()) {
        prog_id = reg_read_string(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\http\\UserChoice",
            L"ProgId");
    }
    if (prog_id.empty()) return {};

    std::wstring cmd_key = utf8_to_wide(prog_id) + L"\\shell\\open\\command";
    std::string cmd = reg_read_string(HKEY_CLASSES_ROOT, cmd_key.c_str(), nullptr);
    std::string exe = extract_exe_from_command(cmd);
    if (file_exists_u8(exe)) return exe;
    return {};
}

std::string BrowserScanner::extract_chrome_ext_id(const std::string& source_path) {
    if (source_path.empty()) return {};
    fs::path p(utf8_to_wide(source_path));
    std::string parent_name = to_lower_ascii(wide_to_utf8(p.parent_path().filename().wstring()));
    if (is_valid_chrome_ext_id(parent_name)) return parent_name;
    std::string self_name = to_lower_ascii(wide_to_utf8(p.filename().wstring()));
    if (is_valid_chrome_ext_id(self_name)) return self_name;
    return {};
}

std::vector<BrowserInfo> BrowserScanner::detect_browsers() {
    std::vector<BrowserInfo> out;
    std::set<std::string> seen_exe;
    std::set<std::string> seen_ids;

    std::string default_exe = detect_default_browser_exe();
    std::string default_key = normalize_path_key(default_exe);

    auto try_add = [&](const std::string& exe, const std::string& raw_name) {
        if (exe.empty() || !file_exists_u8(exe)) return;
        std::string key = normalize_path_key(exe);
        if (key.ends_with("\\iexplore.exe")) return;
        if (!seen_exe.insert(key).second) return;

        std::string id, name;
        bool chromium = false;
        classify_browser(exe, raw_name, id, name, chromium);

        // Ensure unique id if two variants of a browser exist
        std::string unique_id = id;
        int suffix = 2;
        while (!seen_ids.insert(unique_id).second) {
            unique_id = id + "_" + std::to_string(suffix++);
        }

        BrowserInfo b;
        b.id = unique_id;
        b.name = name;
        b.exe_path = exe;
        b.is_embedded = false;
        b.is_chromium = chromium;
        b.is_default = (!default_key.empty() && key == default_key);
        b.extension_count = 0;
        out.push_back(std::move(b));
    };

    // 1. Scan Windows StartMenuInternet registry keys (discovers Zen, Firefox, Chrome, Edge, Floorp, etc.)
    struct RegRoot { HKEY root; const wchar_t* path; };
    RegRoot reg_roots[] = {
        {HKEY_CURRENT_USER,  L"SOFTWARE\\Clients\\StartMenuInternet"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Clients\\StartMenuInternet"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Clients\\StartMenuInternet"}
    };
    for (const auto& rr : reg_roots) {
        HKEY hroot = nullptr;
        if (RegOpenKeyExW(rr.root, rr.path, 0, KEY_READ, &hroot) != ERROR_SUCCESS) continue;
        DWORD idx = 0;
        wchar_t subname[256]{};
        DWORD sublen = 256;
        while (RegEnumKeyExW(hroot, idx++, subname, &sublen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
            std::wstring base = std::wstring(rr.path) + L"\\" + std::wstring(subname, sublen);
            std::string dname = reg_read_string(rr.root, base.c_str(), nullptr);
            std::string cmd = reg_read_string(rr.root, (base + L"\\shell\\open\\command").c_str(), nullptr);
            std::string exe = extract_exe_from_command(cmd);
            try_add(exe, dname);
            sublen = 256;
        }
        RegCloseKey(hroot);
    }

    // 2. Ensure default browser is always included even if not listed in StartMenuInternet
    if (!default_exe.empty()) {
        try_add(default_exe, "");
    }

    // 3. Fallback scan of well-known browser paths (for portable / user-level installs)
    std::string pf   = env_var(L"ProgramFiles");
    std::string pf86 = env_var(L"ProgramFiles(x86)");
    std::string lad  = env_var(L"LOCALAPPDATA");

    struct Candidate {
        const char* name;
        std::vector<std::string> paths;
    };

    std::vector<Candidate> list = {
        {"Zen Browser", {
            pf + "\\Zen Browser\\zen.exe",
            lad + "\\Zen Browser\\zen.exe"
        }},
        {"Google Chrome", {
            pf + "\\Google\\Chrome\\Application\\chrome.exe",
            pf86 + "\\Google\\Chrome\\Application\\chrome.exe",
            lad + "\\Google\\Chrome\\Application\\chrome.exe"
        }},
        {"Microsoft Edge", {
            pf86 + "\\Microsoft\\Edge\\Application\\msedge.exe",
            pf + "\\Microsoft\\Edge\\Application\\msedge.exe"
        }},
        {"Яндекс Браузер", {
            lad + "\\Yandex\\YandexBrowser\\Application\\browser.exe",
            pf86 + "\\Yandex\\YandexBrowser\\Application\\browser.exe",
            pf + "\\Yandex\\YandexBrowser\\Application\\browser.exe"
        }},
        {"Brave", {
            pf + "\\BraveSoftware\\Brave-Browser\\Application\\brave.exe",
            pf86 + "\\BraveSoftware\\Brave-Browser\\Application\\brave.exe",
            lad + "\\BraveSoftware\\Brave-Browser\\Application\\brave.exe"
        }},
        {"Opera GX", {
            lad + "\\Programs\\Opera GX\\opera.exe",
            lad + "\\Programs\\Opera GX\\launcher.exe"
        }},
        {"Opera", {
            lad + "\\Programs\\Opera\\opera.exe",
            lad + "\\Programs\\Opera\\launcher.exe"
        }},
        {"Vivaldi", {
            lad + "\\Vivaldi\\Application\\vivaldi.exe",
            pf + "\\Vivaldi\\Application\\vivaldi.exe"
        }},
        {"Mozilla Firefox", {
            pf + "\\Mozilla Firefox\\firefox.exe",
            pf86 + "\\Mozilla Firefox\\firefox.exe"
        }}
    };

    for (const auto& c : list) {
        for (const auto& p : c.paths) {
            if (file_exists_u8(p)) {
                try_add(p, c.name);
                break;
            }
        }
    }

    // Sort: system default browser first, then Chromium browsers, then alphabetical
    std::stable_sort(out.begin(), out.end(), [](const BrowserInfo& a, const BrowserInfo& b) {
        if (a.is_default != b.is_default) return a.is_default > b.is_default;
        if (a.is_chromium != b.is_chromium) return a.is_chromium > b.is_chromium;
        return to_lower_ascii(a.name) < to_lower_ascii(b.name);
    });

    if (out.empty()) {
        out.push_back({"embedded", "WebView2 (встроенный)", "", true, true, true, 0});
    }
    return out;
}

std::vector<ExtensionInfo> BrowserScanner::scan_extensions(
    const std::vector<BrowserInfo>& browsers,
    const std::vector<std::string>& custom_folders,
    const std::vector<std::string>& enabled_paths,
    const std::map<std::string, std::string>& loaded_ids) {

    std::vector<ExtensionInfo> out;
    std::set<std::string> seen_paths;

    auto apply_flags = [&](ExtensionInfo& info) {
        if (info.chrome_ext_id.empty()) {
            info.chrome_ext_id = extract_chrome_ext_id(info.source_path);
        }
        for (const auto& ep : enabled_paths) {
            if (iequals_ascii(ep, info.source_path)) {
                info.is_enabled = true;
                break;
            }
        }
        for (const auto& [k, v] : loaded_ids) {
            if (iequals_ascii(k, info.source_path) && !v.empty()) {
                info.is_loaded = true;
                info.loaded_id = v;
                break;
            }
        }
    };

    // 1. Custom folders first
    for (const auto& folder : custom_folders) {
        ExtensionInfo info;
        std::string err;
        if (validate_extension_folder(folder, info, err)) {
            std::string key = to_lower_ascii(info.source_path);
            if (seen_paths.insert(key).second) {
                apply_flags(info);
                out.push_back(std::move(info));
            }
        }
    }

    // 2. Chromium browser profiles
    for (const auto& b : browsers) {
        if (!b.is_chromium) continue;
        std::string ud = user_data_dir_for(b.id);
        if (ud.empty()) continue;
        fs::path ud_path(utf8_to_wide(ud));
        std::error_code ec;
        if (!fs::is_directory(ud_path, ec)) continue;

        std::vector<std::pair<std::string, fs::path>> ext_roots;
        if (b.id == "opera" || b.id == "operagx") {
            ext_roots.push_back({"Default", ud_path / L"Extensions"});
        } else {
            for (const auto& entry : fs::directory_iterator(ud_path, ec)) {
                if (!entry.is_directory(ec)) continue;
                std::string pname = wide_to_utf8(entry.path().filename().wstring());
                if (pname == "Default" || pname.rfind("Profile ", 0) == 0) {
                    fs::path er = entry.path() / L"Extensions";
                    if (fs::is_directory(er, ec)) {
                        ext_roots.push_back({pname, er});
                    }
                }
            }
        }

        for (const auto& [pname, eroot] : ext_roots) {
            for (const auto& ext_dir : fs::directory_iterator(eroot, ec)) {
                if (!ext_dir.is_directory(ec)) continue;
                fs::path best_ver;
                std::wstring best_name;
                for (const auto& ver_dir : fs::directory_iterator(ext_dir.path(), ec)) {
                    if (!ver_dir.is_directory(ec)) continue;
                    std::wstring vn = ver_dir.path().filename().wstring();
                    if (vn > best_name) {
                        best_name = vn;
                        best_ver = ver_dir.path();
                    }
                }
                if (best_ver.empty()) continue;
                ExtensionInfo info;
                std::string err;
                if (!parse_manifest(best_ver, info, err)) continue;
                if (info.name.rfind("__MSG_", 0) == 0) continue;
                info.browser_id = b.id;
                info.browser_name = b.name;
                info.profile_name = pname;
                info.is_custom = false;
                std::string key = to_lower_ascii(info.source_path);
                if (seen_paths.insert(key).second) {
                    apply_flags(info);
                    out.push_back(std::move(info));
                }
            }
        }
    }

    return out;
}

bool BrowserScanner::validate_extension_folder(
    const std::string& folder,
    ExtensionInfo& out_info,
    std::string& out_error) {
    fs::path dir(utf8_to_wide(folder));
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        out_error = "Папка не существует";
        return false;
    }
    if (!parse_manifest(dir, out_info, out_error)) return false;
    out_info.is_custom = true;
    out_info.browser_id = "custom";
    out_info.browser_name = "Пользовательское";
    out_info.profile_name = "Локальная папка";
    return true;
}

bool BrowserScanner::stage_extension_clean(
    const std::string& source_folder,
    const std::string& staging_root,
    std::string& out_staged_dir,
    std::string& out_error) {
    std::lock_guard<std::mutex> lk(g_staging_mtx);

    fs::path src(utf8_to_wide(source_folder));
    std::error_code ec;
    fs::path src_manifest = src / L"manifest.json";
    if (!fs::is_directory(src, ec) || !fs::is_regular_file(src_manifest, ec)) {
        out_error = "Нет manifest.json";
        return false;
    }

    fs::path root(utf8_to_wide(staging_root));
    fs::create_directories(root, ec);
    std::string hash = std::to_string(fnv1a_64(to_lower_ascii(source_folder)));
    fs::path dst = root / utf8_to_wide("ext_" + hash);

    // Lightweight stamp from source path + manifest size & mtime.
    // If staged directory already exists with matching stamp, skip work completely (< 0.1 ms).
    auto m_size = fs::file_size(src_manifest, ec);
    auto m_time = fs::last_write_time(src_manifest, ec);
    std::string expected_stamp =
        "v2_hl|" + to_lower_ascii(source_folder) + "|" +
        std::to_string(m_size) + "|" +
        std::to_string(m_time.time_since_epoch().count());

    fs::path stamp_path = dst / L".stage_stamp";
    if (fs::is_regular_file(dst / L"manifest.json", ec) && fs::is_regular_file(stamp_path, ec)) {
        std::string existing_stamp;
        if (read_text_file(stamp_path, existing_stamp) && existing_stamp == expected_stamp) {
            out_staged_dir = wide_to_utf8(dst.wstring());
            return true;
        }
    }

    fs::remove_all(dst, ec);
    fs::create_directories(dst, ec);

    // Use zero-copy NTFS hard links (CreateHardLinkW) when source and staging are on the same
    // volume: stages even 350+ MB extensions in ~5-15 ms with 0 extra disk space and no reparse
    // points. Automatically falls back to CopyFileW across different drives.
    for (const auto& entry : fs::recursive_directory_iterator(src, fs::directory_options::skip_permission_denied, ec)) {
        fs::path rel = fs::relative(entry.path(), src, ec);
        if (ec || rel.empty()) continue;
        // Skip Chromium's _metadata folder (WebView2 rejects extensions containing _metadata)
        auto first = rel.begin()->wstring();
        if (first == L"_metadata") continue;

        fs::path target = dst / rel;
        if (entry.is_directory(ec)) {
            fs::create_directories(target, ec);
        } else if (entry.is_regular_file(ec)) {
            fs::create_directories(target.parent_path(), ec);
            std::wstring wsrc = entry.path().wstring();
            std::wstring wdst = target.wstring();
            if (!CreateHardLinkW(wdst.c_str(), wsrc.c_str(), nullptr)) {
                CopyFileW(wsrc.c_str(), wdst.c_str(), FALSE);
            }
        }
    }

    {
        std::ofstream ofs(stamp_path, std::ios::binary | std::ios::trunc);
        if (ofs) ofs.write(expected_stamp.data(), static_cast<std::streamsize>(expected_stamp.size()));
    }

    out_staged_dir = wide_to_utf8(dst.wstring());
    return true;
}

} // namespace ytm
