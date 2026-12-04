#pragma once

// Strict UTF-8, hex encoding/decoding, JSON helpers, and stat-invariant file I/O
// for the C++ DirectFB launcher supervisor (C++11, header-only).

#include "../alvidaa/vendor/picojson.h"
#include "../model_record.hpp"

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace alvidaa {
namespace supervisor {

inline bool is_valid_utf8(const std::string& s) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s.data());
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = p[i];
        if (c < 0x80u) {
            ++i;
        } else if ((c & 0xe0u) == 0xc0u) {
            if (i + 1 >= n) return false;
            unsigned char c1 = p[i + 1];
            if ((c1 & 0xc0u) != 0x80u) return false;
            uint32_t cp = ((uint32_t(c & 0x1fu) << 6) | uint32_t(c1 & 0x3fu));
            if (cp < 0x80u) return false;
            i += 2;
        } else if ((c & 0xf0u) == 0xe0u) {
            if (i + 2 >= n) return false;
            unsigned char c1 = p[i + 1], c2 = p[i + 2];
            if ((c1 & 0xc0u) != 0x80u || (c2 & 0xc0u) != 0x80u) return false;
            uint32_t cp = (uint32_t(c & 0x0fu) << 12) | (uint32_t(c1 & 0x3fu) << 6) | uint32_t(c2 & 0x3fu);
            if (cp < 0x800u || (cp >= 0xd800u && cp <= 0xdfffu)) return false;
            i += 3;
        } else if ((c & 0xf8u) == 0xf0u) {
            if (i + 3 >= n) return false;
            unsigned char c1 = p[i + 1], c2 = p[i + 2], c3 = p[i + 3];
            if ((c1 & 0xc0u) != 0x80u || (c2 & 0xc0u) != 0x80u || (c3 & 0xc0u) != 0x80u) return false;
            uint32_t cp = (uint32_t(c & 0x07u) << 18) | (uint32_t(c1 & 0x3fu) << 12) |
                          (uint32_t(c2 & 0x3fu) << 6) | uint32_t(c3 & 0x3fu);
            if (cp < 0x10000u || cp > 0x10ffffu) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

inline std::string hex_encode(const std::string& bytes) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(bytes.size() * 2);
    for (size_t i = 0; i < bytes.size(); ++i) {
        unsigned char b = static_cast<unsigned char>(bytes[i]);
        out[i * 2] = kHex[(b >> 4) & 0xfu];
        out[i * 2 + 1] = kHex[b & 0xfu];
    }
    return out;
}

inline int hex_nibble_lower(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return -1;
}

inline bool hex_decode_utf8(const std::string& hex, size_t max_bytes, std::string& out) {
    if ((hex.size() & 1u) != 0 || hex.size() > max_bytes * 2) return false;
    std::string decoded;
    decoded.resize(hex.size() / 2);
    for (size_t i = 0; i < decoded.size(); ++i) {
        int hi = hex_nibble_lower(hex[i * 2]);
        int lo = hex_nibble_lower(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        decoded[i] = static_cast<char>((hi << 4) | lo);
    }
    if (!is_valid_utf8(decoded)) return false;
    out.swap(decoded);
    return true;
}

inline bool parse_json(const std::string& text, picojson::value& out) {
    std::string err = picojson::parse(out, text);
    return err.empty();
}

inline bool is_simple_model_value(const std::string& v) {
    if (v.size() > 128) return false;
    for (size_t i = 0; i < v.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(v[i]);
        bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                  (c >= 'a' && c <= 'z') || c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// Hex-encoded model record (tvSource current / app status). keys are the
// required keys; the shared rule in model_record.hpp tolerates unknown scalar
// members and rejects duplicates, escapes, nesting and oversized payloads.
inline bool decode_model_object(const std::string& hex,
                                const std::vector<std::string>& keys,
                                std::map<std::string, std::string>& out) {
    if (hex.size() > 2048 || (hex.size() & 1u) != 0) return false;
    std::string text;
    if (!hex_decode_utf8(hex, 1024, text)) return false;
    return alvidaa_model_record::decode(text, keys, out);
}

inline bool is_decimal_digits(const std::string& s, size_t min_len, size_t max_len, bool allow_leading_zero) {
    if (s.size() < min_len || s.size() > max_len) return false;
    if (!allow_leading_zero && s[0] == '0') return false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
    }
    return true;
}

inline bool parse_u64_strict(const std::string& s, uint64_t& out) {
    if (s.empty()) return false;
    uint64_t val = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        uint64_t d = static_cast<uint64_t>(s[i] - '0');
        if (val > (UINT64_MAX - d) / 10u) return false;
        val = val * 10u + d;
    }
    out = val;
    return true;
}

inline bool json_uint32(const picojson::object& obj, const std::string& key, uint32_t& out) {
    picojson::object::const_iterator it = obj.find(key);
    if (it == obj.end() || !it->second.is<double>()) return false;
    double v = it->second.get<double>();
    if (v < 0.0 || v > 4294967295.0) return false;
    uint32_t u = static_cast<uint32_t>(v);
    if (static_cast<double>(u) != v) return false;
    out = u;
    return true;
}

inline bool json_int(const picojson::object& obj, const std::string& key, int& out) {
    picojson::object::const_iterator it = obj.find(key);
    if (it == obj.end() || !it->second.is<double>()) return false;
    double v = it->second.get<double>();
    if (v < double(INT_MIN) || v > double(INT_MAX)) return false;
    int i = static_cast<int>(v);
    if (static_cast<double>(i) != v) return false;
    out = i;
    return true;
}

inline bool json_bool(const picojson::object& obj, const std::string& key, bool& out) {
    picojson::object::const_iterator it = obj.find(key);
    if (it == obj.end() || !it->second.is<bool>()) return false;
    out = it->second.get<bool>();
    return true;
}

inline bool json_string(const picojson::object& obj, const std::string& key, std::string& out) {
    picojson::object::const_iterator it = obj.find(key);
    if (it == obj.end() || !it->second.is<std::string>()) return false;
    out = it->second.get<std::string>();
    return true;
}

inline std::string json_stringify_id(const picojson::value& v) {
    if (v.is<std::string>()) return v.get<std::string>();
    if (v.is<double>()) {
        double d = v.get<double>();
        if (d >= 0.0 && d <= 9007199254740991.0) {
            uint64_t u = static_cast<uint64_t>(d);
            if (static_cast<double>(u) == d) return std::to_string(u);
        }
    }
    return std::string();
}

struct FileReadPolicy {
    size_t max_bytes;
    bool check_uid;
    uid_t uid;
    bool allow_uid_zero_or_uid;
    bool allow_alt_uid;
    uid_t alt_uid;
    bool check_gid;
    gid_t gid;
    bool check_nlink_one;
    mode_t forbidden_mode_bits;
    bool check_exact_mode;
    mode_t exact_mode;
    bool require_utf8;
    bool reject_nul;
    bool verify_lstat_path;

    FileReadPolicy()
        : max_bytes(1048576),
          check_uid(false),
          uid(0),
          allow_uid_zero_or_uid(false),
          allow_alt_uid(false),
          alt_uid(0),
          check_gid(false),
          gid(0),
          check_nlink_one(false),
          forbidden_mode_bits(0002),
          check_exact_mode(false),
          exact_mode(0),
          require_utf8(true),
          reject_nul(false),
          verify_lstat_path(false) {}
};

inline bool same_stat_identity(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

// Opens a regular file with O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
// enforces ownership/mode/size policy, reads completely, and verifies stat invariance.
inline bool read_file_checked(const std::string& path,
                              const FileReadPolicy& policy,
                              std::string& out_bytes,
                              int* out_errno = nullptr) {
    if (out_errno) *out_errno = 0;
    int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        if (out_errno) *out_errno = errno;
        return false;
    }
    struct stat before = {};
    if (fstat(fd, &before) != 0 || !S_ISREG(before.st_mode)) {
        close(fd);
        return false;
    }
    if (before.st_size <= 0 || static_cast<uint64_t>(before.st_size) > policy.max_bytes) {
        close(fd);
        return false;
    }
    if (policy.check_uid) {
        bool uid_ok = (before.st_uid == policy.uid) ||
                      (policy.allow_uid_zero_or_uid && before.st_uid == 0) ||
                      (policy.allow_alt_uid && before.st_uid == policy.alt_uid);
        if (!uid_ok) {
            close(fd);
            return false;
        }
    }
    if (policy.check_gid && before.st_gid != policy.gid) {
        close(fd);
        return false;
    }
    if (policy.check_nlink_one && before.st_nlink != 1) {
        close(fd);
        return false;
    }
    if ((before.st_mode & policy.forbidden_mode_bits) != 0) {
        close(fd);
        return false;
    }
    if (policy.check_exact_mode && (before.st_mode & 07777) != policy.exact_mode) {
        close(fd);
        return false;
    }

    size_t expected = static_cast<size_t>(before.st_size);
    std::string buf;
    buf.resize(expected + 1);
    size_t used = 0;
    while (used < buf.size()) {
        ssize_t n = read(fd, &buf[used], buf.size() - used);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (n == 0) break;
        used += static_cast<size_t>(n);
    }
    struct stat after = {};
    bool stat_ok = (fstat(fd, &after) == 0) && same_stat_identity(before, after);
    close(fd);
    if (!stat_ok || used != expected) return false;
    buf.resize(used);

    if (policy.verify_lstat_path) {
        struct stat lst = {};
        if (lstat(path.c_str(), &lst) != 0 || !S_ISREG(lst.st_mode) ||
            lst.st_dev != before.st_dev || lst.st_ino != before.st_ino) {
            return false;
        }
    }
    if (policy.reject_nul && buf.find('\0') != std::string::npos) return false;
    if (policy.require_utf8 && !is_valid_utf8(buf)) return false;

    out_bytes.swap(buf);
    return true;
}

// Simple unrestricted read for procfs virtual files (/proc/meminfo, /proc/<pid>/stat, etc.).
inline bool read_proc_file(const std::string& path, std::string& out, size_t max_bytes = 262144) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    std::string buf;
    char chunk[4096];
    for (;;) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (n == 0) break;
        if (buf.size() + static_cast<size_t>(n) > max_bytes) {
            close(fd);
            return false;
        }
        buf.append(chunk, static_cast<size_t>(n));
    }
    close(fd);
    out.swap(buf);
    return true;
}

inline std::string json_escape_string(const std::string& s) {
    return picojson::value(s).serialize();
}

}  // namespace supervisor
}  // namespace alvidaa
