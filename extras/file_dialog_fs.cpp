// 文件对话框路径转换、通配筛选、内置微型图标与常用位置构建。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "file_dialog_internal.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace algui::file_dialog {

namespace fs = std::filesystem;

namespace {

char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

size_t utf8_next(std::string_view s, size_t i) {
    if (i >= s.size()) return s.size();
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80u) return i + 1;
    if ((c & 0xE0u) == 0xC0u) return std::min(s.size(), i + 2);
    if ((c & 0xF0u) == 0xE0u) return std::min(s.size(), i + 3);
    if ((c & 0xF8u) == 0xF0u) return std::min(s.size(), i + 4);
    return i + 1;
}

/// 单模式通配匹配（'*' 匹配任意串，'?' 匹配单个 UTF-8 码点，ASCII 大小写不敏感）
bool glob_match_single(std::string_view text, std::string_view pat) {
    if (pat.empty() || pat == "*" || pat == "*.*") return true;
    size_t ti = 0;
    size_t pi = 0;
    size_t star_pi = std::string_view::npos;
    size_t star_ti = 0;
    while (ti < text.size()) {
        if (pi < pat.size() && pat[pi] == '*') {
            star_pi = pi++;
            star_ti = ti;
        } else if (pi < pat.size() && pat[pi] == '?') {
            ++pi;
            ti = utf8_next(text, ti);
        } else if (pi < pat.size() && ascii_lower(pat[pi]) == ascii_lower(text[ti])) {
            ++pi;
            ++ti;
        } else if (star_pi != std::string_view::npos) {
            pi = star_pi + 1;
            star_ti = utf8_next(text, star_ti);
            ti = star_ti;
        } else {
            return false;
        }
    }
    while (pi < pat.size() && pat[pi] == '*') ++pi;
    return pi == pat.size();
}

// 内置 16×16 透明 RGBA PNG 图标生成器（零外部文件依赖）

struct MiniIconBmp {
    static constexpr int W = 16;
    static constexpr int H = 16;
    unsigned char rgba[W * H * 4]{};

    void px(int x, int y, alg_color c) {
        if (x < 0 || x >= W || y < 0 || y >= H) return;
        const int off = (y * W + x) * 4;
        rgba[off + 0] = c.r;
        rgba[off + 1] = c.g;
        rgba[off + 2] = c.b;
        rgba[off + 3] = c.a;
    }
    void hline(int x0, int x1, int y, alg_color c) {
        for (int x = x0; x <= x1; ++x) px(x, y, c);
    }
    void vline(int x, int y0, int y1, alg_color c) {
        for (int y = y0; y <= y1; ++y) px(x, y, c);
    }
    void rect(int x0, int y0, int x1, int y1, alg_color c) {
        hline(x0, x1, y0, c);
        hline(x0, x1, y1, c);
        vline(x0, y0, y1, c);
        vline(x1, y0, y1, c);
    }
    void fill(int x0, int y0, int x1, int y1, alg_color c) {
        for (int y = y0; y <= y1; ++y) hline(x0, x1, y, c);
    }

    alg_image build(alg_engine engine) const {
        if (engine == 0) return 0;
        auto push_be32 = [](std::vector<unsigned char>& v, uint32_t x) {
            v.push_back(static_cast<unsigned char>((x >> 24) & 0xFFu));
            v.push_back(static_cast<unsigned char>((x >> 16) & 0xFFu));
            v.push_back(static_cast<unsigned char>((x >> 8) & 0xFFu));
            v.push_back(static_cast<unsigned char>(x & 0xFFu));
        };
        auto crc32 = [](const unsigned char* p, size_t n) -> uint32_t {
            uint32_t c = 0xFFFFFFFFu;
            for (size_t i = 0; i < n; ++i) {
                c ^= p[i];
                for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
            }
            return ~c;
        };
        auto chunk = [&](std::vector<unsigned char>& out, const char tag[4],
                         const unsigned char* data, size_t len) {
            push_be32(out, static_cast<uint32_t>(len));
            const size_t start = out.size();
            out.insert(out.end(), tag, tag + 4);
            if (len > 0) out.insert(out.end(), data, data + len);
            push_be32(out, crc32(out.data() + start, 4 + len));
        };

        std::vector<unsigned char> png;
        png.reserve(1200);
        static constexpr unsigned char kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
        png.insert(png.end(), kSig, kSig + 8);

        std::vector<unsigned char> ihdr;
        push_be32(ihdr, W);
        push_be32(ihdr, H);
        ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
        chunk(png, "IHDR", ihdr.data(), ihdr.size());

        std::vector<unsigned char> raw;
        raw.reserve(static_cast<size_t>(H) * (1u + static_cast<size_t>(W) * 4u));
        for (int y = 0; y < H; ++y) {
            raw.push_back(0);
            raw.insert(raw.end(), rgba + y * W * 4, rgba + (y + 1) * W * 4);
        }
        uint32_t s1 = 1, s2 = 0;
        for (unsigned char b : raw) { s1 = (s1 + b) % 65521u; s2 = (s2 + s1) % 65521u; }
        const uint16_t len = static_cast<uint16_t>(raw.size());
        const uint16_t nlen = static_cast<uint16_t>(~len);
        std::vector<unsigned char> z;
        z.reserve(raw.size() + 11);
        z.insert(z.end(), {0x78, 0x01, 0x01,
                           static_cast<unsigned char>(len & 0xFFu),
                           static_cast<unsigned char>(len >> 8),
                           static_cast<unsigned char>(nlen & 0xFFu),
                           static_cast<unsigned char>(nlen >> 8)});
        z.insert(z.end(), raw.begin(), raw.end());
        push_be32(z, (s2 << 16) | s1);
        chunk(png, "IDAT", z.data(), z.size());
        chunk(png, "IEND", nullptr, 0);
        return alg_image_load_memory(engine, png.data(), png.size());
    }
};

} // namespace

fs::path path_from_utf8(std::string_view s) {
    if (s.empty()) return {};
    std::u8string u8(reinterpret_cast<const char8_t*>(s.data()), s.size());
    return fs::path(u8);
}

std::string path_to_utf8(const fs::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string normalize_dir_utf8(const fs::path& raw) {
    std::error_code ec;
    fs::path p = raw;
    if (!p.empty() && p.is_relative()) {
        fs::path abs_p = fs::absolute(p, ec);
        if (!ec && !abs_p.empty()) p = abs_p;
    }
    p = p.lexically_normal();
    std::string s = path_to_utf8(p);
    while (s.size() > 1 && (s.back() == '\\' || s.back() == '/')) {
        if (s.size() == 3 && s[1] == ':') break; // 保留 "C:\"
        s.pop_back();
    }
    return s;
}

std::string ascii_lower_str(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(ascii_lower(c));
    return out;
}

std::string trim_ascii(std::string_view s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return std::string(s.substr(b, e - b));
}

bool paths_equal_norm(const std::string& a, const std::string& b) {
#ifdef _WIN32
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char ca = a[i] == '/' ? '\\' : ascii_lower(a[i]);
        char cb = b[i] == '/' ? '\\' : ascii_lower(b[i]);
        if (ca != cb) return false;
    }
    return true;
#else
    return a == b;
#endif
}

bool pattern_match_multi(std::string_view filename, std::string_view pattern) {
    if (pattern.empty()) return true;
    size_t pos = 0;
    bool any_token = false;
    while (pos <= pattern.size()) {
        size_t semi = pattern.find(';', pos);
        if (semi == std::string_view::npos) semi = pattern.size();
        const std::string tok = trim_ascii(pattern.substr(pos, semi - pos));
        if (!tok.empty()) {
            any_token = true;
            if (glob_match_single(filename, tok)) return true;
        }
        if (semi == pattern.size()) break;
        pos = semi + 1;
    }
    return !any_token;
}

// 从筛选模式中提取第一个具体扩展名。
std::string first_concrete_ext(std::string_view pattern) {
    size_t pos = 0;
    while (pos <= pattern.size()) {
        size_t semi = pattern.find(';', pos);
        if (semi == std::string_view::npos) semi = pattern.size();
        const std::string tok = trim_ascii(pattern.substr(pos, semi - pos));
        const size_t dot = tok.rfind('.');
        if (dot != std::string::npos && dot + 1 < tok.size()) {
            const std::string ext = tok.substr(dot + 1);
            if (ext.find('*') == std::string::npos && ext.find('?') == std::string::npos) {
                return ext;
            }
        }
        if (semi == pattern.size()) break;
        pos = semi + 1;
    }
    return {};
}

std::string format_size_utf8(uintmax_t bytes) {
    char buf[48];
    if (bytes < 1024u) {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024u * 1024u) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else if (bytes < 1024ull * 1024ull * 1024ull) {
        std::snprintf(buf, sizeof(buf), "%.1f MB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f GB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
    return std::string(buf);
}

std::string format_mtime_utf8(fs::file_time_type ft) {
    using sys_clock = std::chrono::system_clock;
    const auto sctp = std::chrono::time_point_cast<sys_clock::duration>(
        ft - fs::file_time_type::clock::now() + sys_clock::now());
    const std::time_t tt = sys_clock::to_time_t(sctp);
    std::tm tm_val{};
#ifdef _WIN32
    if (localtime_s(&tm_val, &tt) != 0) return {};
#else
    if (localtime_r(&tt, &tm_val) == nullptr) return {};
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min);
    return std::string(buf);
}

fs::path home_directory() {
#ifdef _WIN32
    wchar_t* val = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&val, &len, L"USERPROFILE") == 0 && val != nullptr) {
        fs::path p(val);
        std::free(val);
        return p;
    }
    if (val != nullptr) std::free(val);
#else
    if (const char* env = std::getenv("HOME")) {
        if (env[0] != '\0') return path_from_utf8(env);
    }
#endif
    std::error_code ec;
    return fs::current_path(ec);
}

alg_image make_file_icon(alg_engine engine, FileIconKind kind) {
    MiniIconBmp b;
    switch (kind) {
        case FileIconKind::Folder: {
            constexpr alg_color kTab{222, 168, 56, 255};
            constexpr alg_color kBody{244, 198, 88, 255};
            constexpr alg_color kEdge{194, 140, 38, 255};
            b.fill(1, 3, 6, 4, kTab);
            b.fill(1, 5, 14, 13, kBody);
            b.rect(1, 5, 14, 13, kEdge);
            b.hline(1, 6, 3, kEdge);
            b.vline(1, 3, 5, kEdge);
            b.px(7, 4, kEdge);
            b.hline(2, 13, 6, alg_color{255, 224, 132, 255});
            break;
        }
        case FileIconKind::Code: {
            constexpr alg_color kBg{42, 76, 132, 255};
            constexpr alg_color kBd{112, 178, 252, 255};
            constexpr alg_color kSym{214, 236, 255, 255};
            b.fill(3, 1, 12, 14, kBg);
            b.rect(3, 1, 12, 14, kBd);
            b.px(11, 1, alg_color{0, 0, 0, 0});
            b.px(12, 1, alg_color{0, 0, 0, 0});
            b.px(12, 2, alg_color{0, 0, 0, 0});
            b.px(11, 2, kBd);
            b.px(6, 7, kSym); b.px(5, 8, kSym); b.px(6, 9, kSym);
            b.px(9, 7, kSym); b.px(10, 8, kSym); b.px(9, 9, kSym);
            break;
        }
        case FileIconKind::Text: {
            constexpr alg_color kBg{38, 92, 74, 255};
            constexpr alg_color kBd{94, 204, 162, 255};
            constexpr alg_color kLn{208, 244, 228, 255};
            b.fill(3, 1, 12, 14, kBg);
            b.rect(3, 1, 12, 14, kBd);
            b.hline(5, 10, 5, kLn);
            b.hline(5, 10, 8, kLn);
            b.hline(5, 8, 11, kLn);
            break;
        }
        case FileIconKind::Image: {
            constexpr alg_color kBg{78, 56, 132, 255};
            constexpr alg_color kBd{166, 134, 250, 255};
            constexpr alg_color kHi{232, 218, 255, 255};
            b.fill(2, 2, 13, 13, kBg);
            b.rect(2, 2, 13, 13, kBd);
            b.fill(4, 4, 5, 5, alg_color{250, 218, 112, 255});
            for (int y = 8; y <= 11; ++y) {
                b.hline(4, 4 + (y - 7) * 2, y, kHi);
            }
            break;
        }
        case FileIconKind::File:
        default: {
            constexpr alg_color kBg{82, 88, 104, 255};
            constexpr alg_color kBd{176, 184, 202, 255};
            b.fill(3, 1, 12, 14, kBg);
            b.rect(3, 1, 12, 14, kBd);
            b.hline(5, 9, 6, kBd);
            b.hline(5, 10, 9, kBd);
            break;
        }
    }
    return b.build(engine);
}

FileIconKind classify_file_icon(const std::string& ext_lower, bool is_dir) {
    if (is_dir) return FileIconKind::Folder;
    if (ext_lower == "c" || ext_lower == "cc" || ext_lower == "cpp" || ext_lower == "cxx" ||
        ext_lower == "h" || ext_lower == "hpp" || ext_lower == "py" || ext_lower == "js" ||
        ext_lower == "ts" || ext_lower == "rs" || ext_lower == "go" || ext_lower == "java" ||
        ext_lower == "cs" || ext_lower == "e" || ext_lower == "ec") {
        return FileIconKind::Code;
    }
    if (ext_lower == "txt" || ext_lower == "md" || ext_lower == "json" || ext_lower == "xml" ||
        ext_lower == "yaml" || ext_lower == "yml" || ext_lower == "ini" || ext_lower == "cfg" ||
        ext_lower == "csv" || ext_lower == "log" || ext_lower == "cmake") {
        return FileIconKind::Text;
    }
    if (ext_lower == "png" || ext_lower == "jpg" || ext_lower == "jpeg" || ext_lower == "bmp" ||
        ext_lower == "gif" || ext_lower == "webp" || ext_lower == "ico" || ext_lower == "svg") {
        return FileIconKind::Image;
    }
    return FileIconKind::File;
}

void fd_parse_filters(FileDialogState& s, const char* filters_utf8) {
    s.filters.clear();
    if (filters_utf8 != nullptr && filters_utf8[0] != '\0') {
        std::string_view sv(filters_utf8);
        std::vector<std::string> parts;
        size_t pos = 0;
        while (pos <= sv.size()) {
            size_t bar = sv.find('|', pos);
            if (bar == std::string_view::npos) bar = sv.size();
            parts.push_back(std::string(sv.substr(pos, bar - pos)));
            if (bar == sv.size()) break;
            pos = bar + 1;
        }
        for (size_t i = 0; i + 1 < parts.size(); i += 2) {
            if (!parts[i].empty()) {
                s.filters.push_back(FilterSpec{parts[i], parts[i + 1].empty() ? "*.*" : parts[i + 1]});
            }
        }
    }
    if (s.filters.empty()) {
        s.filters.push_back(FilterSpec{"所有文件 (*.*)", "*.*"});
    }
    if (s.filter_index < 0 || s.filter_index >= static_cast<int32_t>(s.filters.size())) {
        s.filter_index = 0;
    }
}

void fd_build_places(FileDialogState& s) {
    s.places.clear();
    const fs::path home = home_directory();
    std::error_code ec;
    auto try_add = [&](const char* label, const fs::path& p) {
        if (s.places.size() >= 5) return;
        if (!p.empty() && fs::is_directory(p, ec)) {
            const std::string norm = normalize_dir_utf8(p);
            for (const auto& ex : s.places) {
                if (paths_equal_norm(ex.path_utf8, norm)) return;
            }
            s.places.push_back(PlaceEntry{label, norm});
        }
    };
    try_add("桌面", home / "Desktop");
    try_add("文档", home / "Documents");
    try_add("下载", home / "Downloads");
    try_add("主目录", home);
    fs::path cwd = fs::current_path(ec);
    try_add("当前目录", cwd);
    if (s.places.size() < 5) {
#ifdef _WIN32
        try_add("系统盘", fs::path("C:\\"));
#else
        try_add("根目录", fs::path("/"));
#endif
    }
}

void fd_rebuild_locations(FileDialogState& s) {
    s.locations.clear();
    fs::path cur = path_from_utf8(s.current_dir);
    std::vector<fs::path> chain;
    for (fs::path p = cur; !p.empty(); ) {
        chain.push_back(p);
        fs::path par = p.parent_path();
        if (par == p) break;
        p = par;
    }
    std::reverse(chain.begin(), chain.end());

    int32_t active_idx = 0;
    for (size_t i = 0; i < chain.size(); ++i) {
        const std::string norm = normalize_dir_utf8(chain[i]);
        s.locations.push_back(LocationEntry{norm, norm});
        if (paths_equal_norm(norm, s.current_dir)) {
            active_idx = static_cast<int32_t>(s.locations.size()) - 1;
        }
    }

    // 附加其它本地根驱动器（跨平台 <filesystem> 探测，零平台头文件）
#ifdef _WIN32
    std::error_code ec;
    for (char d = 'C'; d <= 'Z'; ++d) {
        std::string root_str;
        root_str.push_back(d);
        root_str += ":\\";
        fs::path rp(root_str);
        if (fs::exists(rp, ec) && fs::is_directory(rp, ec)) {
            const std::string norm = normalize_dir_utf8(rp);
            bool dup = false;
            for (const auto& loc : s.locations) {
                if (paths_equal_norm(loc.path_utf8, norm)) { dup = true; break; }
            }
            if (!dup) {
                s.locations.push_back(LocationEntry{"本地磁盘 (" + std::string(1, d) + ":)", norm});
            }
        }
    }
#endif

    if (s.cmb_location != 0) {
        s.suppress = 1;
        algui_combo_box_set_model(s.cmb_location, &s.loc_model);
        algui_combo_box_set_selected(s.cmb_location, active_idx);
        s.suppress = 0;
    }
}

} // namespace algui::file_dialog
