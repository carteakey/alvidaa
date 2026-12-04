// SPDX-License-Identifier: MIT
#pragma once

// One decoding rule for the TV's model records (tvSource current record,
// app-status record), shared by the root supervisor and the UID-311 UI.
//
// A record is one flat JSON object. Firmware adds keys between models (MTK9655
// V02.09.50U adds "sourceStatus" to the current-source record), so:
//   - every required key must be present exactly once with a simple identifier
//     string value ([A-Za-z0-9_.-], at most 128 bytes);
//   - other keys are tolerated and ignored, but only with a simple key name and
//     a scalar value (string without escapes, number, true, false, null);
//   - what stays strict: no nesting, no backslash escapes anywhere, no duplicate
//     key (picojson and JSON.parse would silently keep one), at most 16 members,
//     at most 1024 bytes.
// Matching is by exact key, so an unknown key (for example "SessionId") never
// stands in for a required one. native_service.cjs::decode applies the same rule.

#include <map>
#include <set>
#include <string>
#include <vector>

namespace alvidaa_model_record {

inline bool simple_value(const std::string& v) {
    if (v.size() > 128) return false;
    for (char c : v) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

inline bool simple_key(const std::string& k) {
    return !k.empty() && k.size() <= 64 && simple_value(k);
}

// text: the record as UTF-8 JSON text. out receives the required keys only.
inline bool decode(const std::string& text, const std::vector<std::string>& required,
                   std::map<std::string, std::string>& out) {
    if (text.size() > 1024 || text.find('\\') != std::string::npos) return false;
    size_t i = 0;
    const size_t n = text.size();
    auto ws = [&]() { while (i < n && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' || text[i] == '\r')) ++i; };
    auto string_token = [&](std::string& s) -> bool {
        if (i >= n || text[i] != '"') return false;
        const size_t start = ++i;
        while (i < n && text[i] != '"') {
            if (static_cast<unsigned char>(text[i]) < 0x20u) return false;
            ++i;
        }
        if (i >= n) return false;
        s.assign(text, start, i - start);
        ++i;
        return true;
    };
    auto digits = [&]() -> bool {
        const size_t start = i;
        while (i < n && text[i] >= '0' && text[i] <= '9') ++i;
        return i > start;
    };
    auto scalar = [&]() -> bool {
        if (text.compare(i, 4, "true") == 0 || text.compare(i, 4, "null") == 0) { i += 4; return true; }
        if (text.compare(i, 5, "false") == 0) { i += 5; return true; }
        if (i < n && text[i] == '-') ++i;
        if (!digits()) return false;
        if (i < n && text[i] == '.') { ++i; if (!digits()) return false; }
        if (i < n && (text[i] == 'e' || text[i] == 'E')) {
            ++i;
            if (i < n && (text[i] == '+' || text[i] == '-')) ++i;
            if (!digits()) return false;
        }
        return true;
    };

    std::map<std::string, std::string> strings;  // every string-valued member
    std::set<std::string> seen;
    ws();
    if (i >= n || text[i] != '{') return false;
    ++i;
    ws();
    if (i < n && text[i] != '}') {
        for (;;) {
            std::string key, value;
            ws();
            if (!string_token(key) || !simple_key(key) || !seen.insert(key).second || seen.size() > 16) return false;
            ws();
            if (i >= n || text[i] != ':') return false;
            ++i;
            ws();
            if (i < n && text[i] == '"') {
                if (!string_token(value) || value.size() > 256) return false;
                strings[key] = value;
            } else if (!scalar()) {
                return false;
            }
            ws();
            if (i < n && text[i] == ',') { ++i; continue; }
            break;
        }
    }
    if (i >= n || text[i] != '}') return false;
    ++i;
    ws();
    if (i != n) return false;

    std::map<std::string, std::string> result;
    for (const std::string& key : required) {
        std::map<std::string, std::string>::const_iterator it = strings.find(key);
        if (it == strings.end() || !simple_value(it->second)) return false;
        result[key] = it->second;
    }
    out.swap(result);
    return true;
}

}  // namespace alvidaa_model_record
