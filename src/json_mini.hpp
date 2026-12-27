#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <variant>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cmath>

namespace ytm {

class JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

class JsonValue {
public:
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject>;

    JsonValue() : data_(nullptr) {}
    JsonValue(std::nullptr_t) : data_(nullptr) {}
    JsonValue(bool v) : data_(v) {}
    JsonValue(int v) : data_(static_cast<double>(v)) {}
    JsonValue(int64_t v) : data_(static_cast<double>(v)) {}
    JsonValue(double v) : data_(v) {}
    JsonValue(const char* v) : data_(v ? std::string(v) : std::string()) {}
    JsonValue(std::string v) : data_(std::move(v)) {}
    JsonValue(JsonArray v) : data_(std::move(v)) {}
    JsonValue(JsonObject v) : data_(std::move(v)) {}

    bool is_null() const   { return std::holds_alternative<std::nullptr_t>(data_); }
    bool is_bool() const   { return std::holds_alternative<bool>(data_); }
    bool is_number() const { return std::holds_alternative<double>(data_); }
    bool is_string() const { return std::holds_alternative<std::string>(data_); }
    bool is_array() const  { return std::holds_alternative<JsonArray>(data_); }
    bool is_object() const { return std::holds_alternative<JsonObject>(data_); }

    bool as_bool(bool def = false) const {
        if (auto* p = std::get_if<bool>(&data_)) return *p;
        return def;
    }
    double as_double(double def = 0.0) const {
        if (auto* p = std::get_if<double>(&data_)) return *p;
        return def;
    }
    int as_int(int def = 0) const {
        if (auto* p = std::get_if<double>(&data_)) return static_cast<int>(*p);
        return def;
    }
    const std::string& as_string() const {
        static const std::string kEmpty;
        if (auto* p = std::get_if<std::string>(&data_)) return *p;
        return kEmpty;
    }
    const JsonArray& as_array() const {
        static const JsonArray kEmpty;
        if (auto* p = std::get_if<JsonArray>(&data_)) return *p;
        return kEmpty;
    }
    const JsonObject& as_object() const {
        static const JsonObject kEmpty;
        if (auto* p = std::get_if<JsonObject>(&data_)) return *p;
        return kEmpty;
    }

    const JsonValue* get(const std::string& key) const {
        auto* obj = std::get_if<JsonObject>(&data_);
        if (!obj) return nullptr;
        auto it = obj->find(key);
        return (it != obj->end()) ? &it->second : nullptr;
    }

    std::string get_string(const std::string& key, const std::string& def = "") const {
        const JsonValue* v = get(key);
        return (v && v->is_string()) ? v->as_string() : def;
    }
    int get_int(const std::string& key, int def = 0) const {
        const JsonValue* v = get(key);
        return (v && v->is_number()) ? v->as_int(def) : def;
    }
    double get_double(const std::string& key, double def = 0.0) const {
        const JsonValue* v = get(key);
        return (v && v->is_number()) ? v->as_double(def) : def;
    }
    bool get_bool(const std::string& key, bool def = false) const {
        const JsonValue* v = get(key);
        return (v && v->is_bool()) ? v->as_bool(def) : def;
    }

private:
    Storage data_;
};

namespace detail {

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : src_(src) {}

    bool parse(JsonValue& out) {
        skip_ws();
        // Strip UTF-8 BOM if present
        if (pos_ + 3 <= src_.size() &&
            static_cast<unsigned char>(src_[pos_]) == 0xEF &&
            static_cast<unsigned char>(src_[pos_ + 1]) == 0xBB &&
            static_cast<unsigned char>(src_[pos_ + 2]) == 0xBF) {
            pos_ += 3;
            skip_ws();
        }
        if (!parse_value(out, 0)) return false;
        skip_ws();
        return pos_ == src_.size();
    }

private:
    std::string_view src_;
    size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0x10FFFF) {
            out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(uint32_t& out) {
        if (pos_ + 4 > src_.size()) return false;
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out = val;
        return true;
    }

    bool parse_string(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char e = src_[pos_++];
                switch (e) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (pos_ + 2 <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                                pos_ += 2;
                                uint32_t lo = 0;
                                if (!parse_hex4(lo)) return false;
                                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                    cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                                }
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        out.push_back(e);
                        break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_number(JsonValue& out) {
        size_t start = pos_;
        if (pos_ < src_.size() && src_[pos_] == '-') ++pos_;
        bool has_digit = false;
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') { has_digit = true; ++pos_; }
        if (!has_digit) return false;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        std::string tmp(src_.substr(start, pos_ - start));
        char* endp = nullptr;
        double d = std::strtod(tmp.c_str(), &endp);
        if (endp == tmp.c_str()) return false;
        out = JsonValue(d);
        return true;
    }

    bool parse_value(JsonValue& out, int depth) {
        if (depth > 96) return false;
        skip_ws();
        if (pos_ >= src_.size()) return false;
        char c = src_[pos_];
        if (c == '"') {
            std::string s;
            if (!parse_string(s)) return false;
            out = JsonValue(std::move(s));
            return true;
        }
        if (c == '{') {
            ++pos_;
            JsonObject obj;
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                out = JsonValue(std::move(obj));
                return true;
            }
            while (pos_ < src_.size()) {
                skip_ws();
                std::string k;
                if (!parse_string(k)) return false;
                skip_ws();
                if (pos_ >= src_.size() || src_[pos_] != ':') return false;
                ++pos_;
                JsonValue v;
                if (!parse_value(v, depth + 1)) return false;
                obj[std::move(k)] = std::move(v);
                skip_ws();
                if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < src_.size() && src_[pos_] == '}') {
                    ++pos_;
                    out = JsonValue(std::move(obj));
                    return true;
                }
                return false;
            }
            return false;
        }
        if (c == '[') {
            ++pos_;
            JsonArray arr;
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                out = JsonValue(std::move(arr));
                return true;
            }
            while (pos_ < src_.size()) {
                JsonValue v;
                if (!parse_value(v, depth + 1)) return false;
                arr.push_back(std::move(v));
                skip_ws();
                if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < src_.size() && src_[pos_] == ']') {
                    ++pos_;
                    out = JsonValue(std::move(arr));
                    return true;
                }
                return false;
            }
            return false;
        }
        if (c == 't' && src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out = JsonValue(true);
            return true;
        }
        if (c == 'f' && src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out = JsonValue(false);
            return true;
        }
        if (c == 'n' && src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            out = JsonValue(nullptr);
            return true;
        }
        return parse_number(out);
    }
};

inline void dump_escaped(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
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
    out.push_back('"');
}

inline void dump_impl(std::string& out, const JsonValue& v, int indent, int level) {
    if (v.is_null()) {
        out += "null";
    } else if (v.is_bool()) {
        out += v.as_bool() ? "true" : "false";
    } else if (v.is_number()) {
        double d = v.as_double();
        if (!std::isfinite(d)) {
            out += "0";
        } else if (std::fabs(d - std::round(d)) < 1e-9 && std::fabs(d) < 9e15) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(std::llround(d)));
            out += buf;
        } else {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.15g", d);
            out += buf;
        }
    } else if (v.is_string()) {
        dump_escaped(out, v.as_string());
    } else if (v.is_array()) {
        const auto& arr = v.as_array();
        if (arr.empty()) { out += "[]"; return; }
        out.push_back('[');
        for (size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) out.push_back(',');
            if (indent > 0) { out.push_back('\n'); out.append(static_cast<size_t>((level + 1) * indent), ' '); }
            dump_impl(out, arr[i], indent, level + 1);
        }
        if (indent > 0) { out.push_back('\n'); out.append(static_cast<size_t>(level * indent), ' '); }
        out.push_back(']');
    } else if (v.is_object()) {
        const auto& obj = v.as_object();
        if (obj.empty()) { out += "{}"; return; }
        out.push_back('{');
        bool first = true;
        for (const auto& [k, val] : obj) {
            if (!first) out.push_back(',');
            first = false;
            if (indent > 0) { out.push_back('\n'); out.append(static_cast<size_t>((level + 1) * indent), ' '); }
            dump_escaped(out, k);
            out += (indent > 0) ? ": " : ":";
            dump_impl(out, val, indent, level + 1);
        }
        if (indent > 0) { out.push_back('\n'); out.append(static_cast<size_t>(level * indent), ' '); }
        out.push_back('}');
    }
}

} // namespace detail

inline bool json_parse(std::string_view input, JsonValue& out) {
    detail::JsonParser p(input);
    return p.parse(out);
}

inline std::string json_dump(const JsonValue& v, int indent = -1) {
    std::string out;
    out.reserve(128);
    detail::dump_impl(out, v, indent, 0);
    return out;
}

} // namespace ytm
