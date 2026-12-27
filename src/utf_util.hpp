#pragma once

#include <windows.h>
#include <string>
#include <string_view>
#include <vector>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdint>

namespace ytm {

inline std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

inline std::string wide_to_utf8(std::wstring_view s) {
    if (s.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len, nullptr, nullptr);
    return out;
}

inline std::string trim_copy(std::string_view s) {
    size_t b = 0;
    while (b < s.size() && static_cast<unsigned char>(s[b]) <= 32) ++b;
    size_t e = s.size();
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= 32) --e;
    return std::string(s.substr(b, e - b));
}

inline std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

inline bool iequals_ascii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (ca != cb) return false;
    }
    return true;
}

inline std::string format_time(double seconds, bool as_remaining = false, double duration = 0.0) {
    double val = seconds;
    bool neg = false;
    if (as_remaining) {
        if (duration > 0.0) {
            val = std::max(0.0, duration - std::max(0.0, seconds));
            neg = true;
        } else {
            val = 0.0;
        }
    }
    if (!std::isfinite(val) || val <= 0.0) {
        return neg ? "-0:00" : "0:00";
    }
    long long total = static_cast<long long>(std::floor(val + 0.0001));
    long long h = total / 3600;
    long long m = (total % 3600) / 60;
    long long sec = total % 60;
    char buf[64];
    if (h > 0) {
        std::snprintf(buf, sizeof(buf), "%s%lld:%02lld:%02lld", neg ? "-" : "", h, m, sec);
    } else {
        std::snprintf(buf, sizeof(buf), "%s%lld:%02lld", neg ? "-" : "", m, sec);
    }
    return buf;
}

inline std::string url_encode(std::string_view s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

inline std::string upgrade_artwork_url(const std::string& url, int target_px = 226) {
    if (url.empty()) return url;
    std::string sz = std::to_string(std::clamp(target_px, 120, 544));
    // Upgrade Googleusercontent / yt3 thumbnail sizing (=w60-h60-l90-rj -> =w226-h226-l90-rj)
    size_t pos = url.find("=w");
    if (pos != std::string::npos && pos + 2 < url.size() && std::isdigit(static_cast<unsigned char>(url[pos + 2]))) {
        size_t end = url.find_first_of("?& ", pos);
        std::string prefix = url.substr(0, pos);
        std::string suffix = (end == std::string::npos) ? "" : url.substr(end);
        return prefix + "=w" + sz + "-h" + sz + "-l90-rj" + suffix;
    }
    pos = url.find("=s");
    if (pos != std::string::npos && pos + 2 < url.size() && std::isdigit(static_cast<unsigned char>(url[pos + 2]))) {
        size_t end = url.find_first_of("?& ", pos);
        std::string prefix = url.substr(0, pos);
        std::string suffix = (end == std::string::npos) ? "" : url.substr(end);
        return prefix + "=s" + sz + "-c-k-c0x00ffffff-no-rj" + suffix;
    }
    return url;
}

inline std::string js_escape_string(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\'': out += "\\'"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

inline uint64_t fnv1a_64(std::string_view s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

} // namespace ytm
