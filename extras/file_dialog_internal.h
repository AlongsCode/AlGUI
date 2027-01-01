// 文件对话框（algui.file_dialog）与路径选择编辑框（algui.edit_file）的共享内部声明。
#pragma once

#include <algui/algui.h>
#include <algui/algui_extras.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace algui::file_dialog {

inline constexpr uint32_t kFileDlgMagic  = 0x46494C44u; // 'FILD'
inline constexpr uint32_t kEditFileMagic = 0x4544464Cu; // 'EDFL'

inline constexpr int32_t kFileDlgDefW      = 660;
inline constexpr int32_t kFileDlgDefH      = 440;
inline constexpr int32_t kFileDlgNoPlacesW = 560;
inline constexpr float   kDlgFontSize      = 12.0f;
inline constexpr float   kEditFileBtnW     = 26.0f;

inline constexpr alg_color kClassicFace{236, 233, 216, 255};
inline constexpr alg_color kClassicBorder{160, 160, 160, 255};
inline constexpr alg_color kClassicText{24, 24, 24, 255};

enum class FileIconKind : int32_t {
    Folder = 0,
    Code   = 1,
    Text   = 2,
    Image  = 3,
    File   = 4,
    Count  = 5
};

struct FilterSpec {
    std::string label;
    std::string pattern;
};

struct PlaceEntry {
    std::string label;
    std::string path_utf8;
};

struct LocationEntry {
    std::string display;
    std::string path_utf8;
};

struct DirItem {
    std::string  name;
    std::string  full_path;
    std::string  mtime_str;
    std::string  type_str;
    std::string  size_str;
    uintmax_t    size_bytes = 0;
    bool         is_dir     = false;
    FileIconKind icon_kind  = FileIconKind::File;
};

enum class ConfirmKind : int32_t {
    None      = 0,
    Overwrite = 1,
    Create    = 2,
    Notice    = 3
};

struct FileDialogState {
    uint32_t magic = kFileDlgMagic;

    int32_t     mode = ALGUI_FILE_DLG_OPEN;
    uint32_t    flags = 0;
    std::string title;
    std::string default_ext;
    std::string current_dir;
    std::string custom_wildcard;
    int32_t     filter_index = 0;
    int32_t     view_mode = ALG_LIST_VIEW_REPORT;
    int32_t     finished = 0;
    int32_t     suppress = 0;

    std::vector<FilterSpec>    filters;
    std::vector<PlaceEntry>    places;
    std::vector<LocationEntry> locations;
    std::vector<DirItem>       entries;
    std::vector<std::string>   nav_history;
    int32_t                    nav_index = -1;

    std::vector<std::string>   selected_paths;
    alg_file_dialog_result     result{};

    algui_file_dialog_done_fn  on_done = nullptr;
    void*                      user = nullptr;

    // 内联非阻塞确认 / 提示条状态（覆盖提示、创建提示、路径/文件不存在提示）
    ConfirmKind                confirm_kind = ConfirmKind::None;
    std::string                confirm_text;
    std::string                pending_path;
    uint32_t                   pending_flags = 0;

    // 控件句柄
    alg_widget lbl_title = 0;
    alg_widget lbl_look_in = 0;
    alg_widget cmb_location = 0;
    alg_widget btn_back = 0;
    alg_widget btn_up = 0;
    alg_widget btn_new_folder = 0;
    alg_widget btn_view_mode = 0;

    std::vector<alg_widget> place_btns;
    alg_widget list_view = 0;

    alg_widget lbl_confirm = 0;
    alg_widget btn_confirm_yes = 0;
    alg_widget btn_confirm_no = 0;

    alg_widget lbl_filename = 0;
    alg_widget edit_filename = 0;
    alg_widget lbl_filter = 0;
    alg_widget cmb_filter = 0;
    alg_widget chk_readonly = 0;
    alg_widget btn_ok = 0;
    alg_widget btn_cancel = 0;

    alg_item_model loc_model{};
    alg_item_model filter_model{};
    alg_item_model list_model{};

    alg_image icons[static_cast<int>(FileIconKind::Count)]{};

    float     laid_x = 0, laid_y = 0, laid_w = 0, laid_h = 0;
    int32_t   themed = 0;
    alg_color th_bg{};
    alg_color th_text{};
    alg_color th_border{};
    alg_color th_accent{};
    alg_color th_surface{};
    alg_color th_btn_bg{};
};

struct EditFileState {
    uint32_t magic = kEditFileMagic;

    int32_t     mode = ALGUI_FILE_DLG_OPEN;
    int32_t     editable = 1;
    int32_t     filter_index = 0;
    int32_t     btn_hover = 0;
    int32_t     btn_pressed = 0;
    std::string filters;
    std::string default_dir;
    std::string relative_dir;
    std::string path_value;

    alg_widget edit = 0;
    algui_edit_file_change_fn on_change = nullptr;
    void*       change_user = nullptr;

    float laid_x = 0, laid_y = 0, laid_w = 0, laid_h = 0;
};

inline FileDialogState* fd_of(alg_widget w) {
    if (w == 0) return nullptr;
    auto* s = static_cast<FileDialogState*>(alg_widget_user_data(w));
    return (s != nullptr && s->magic == kFileDlgMagic) ? s : nullptr;
}

inline EditFileState* ef_of(alg_widget w) {
    if (w == 0) return nullptr;
    auto* s = static_cast<EditFileState*>(alg_widget_user_data(w));
    return (s != nullptr && s->magic == kEditFileMagic) ? s : nullptr;
}

inline int32_t copy_str_out(const std::string& src, char* buf, int32_t cap) {
    const int32_t n = static_cast<int32_t>(src.size());
    if (buf != nullptr && cap > 0) {
        const int32_t take = n < (cap - 1) ? n : (cap - 1);
        if (take > 0) std::memcpy(buf, src.data(), static_cast<size_t>(take));
        buf[take] = '\0';
    }
    return n;
}

inline void copy_fixed_buf(char* dst, size_t cap, std::string_view src) {
    if (dst == nullptr || cap == 0) return;
    const size_t take = src.size() < (cap - 1) ? src.size() : (cap - 1);
    if (take > 0) std::memcpy(dst, src.data(), take);
    dst[take] = '\0';
}

inline bool color_eq(alg_color a, alg_color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline alg_color color_mix(alg_color a, alg_color b, float t) {
    const float k = std::clamp(t, 0.0f, 1.0f);
    auto ch = [k](uint8_t x, uint8_t y) {
        return static_cast<uint8_t>(static_cast<float>(x) +
                                    (static_cast<float>(y) - static_cast<float>(x)) * k + 0.5f);
    };
    return {ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), ch(a.a, b.a)};
}

// 路径、筛选、图标与位置栏（file_dialog_fs.cpp）
std::filesystem::path path_from_utf8(std::string_view s);
std::string           path_to_utf8(const std::filesystem::path& p);
std::string           normalize_dir_utf8(const std::filesystem::path& raw);
std::string           ascii_lower_str(std::string_view s);
std::string           trim_ascii(std::string_view s);
bool                  paths_equal_norm(const std::string& a, const std::string& b);
bool                  pattern_match_multi(std::string_view filename, std::string_view pattern);
std::string           first_concrete_ext(std::string_view pattern);
std::string           format_size_utf8(uintmax_t bytes);
std::string           format_mtime_utf8(std::filesystem::file_time_type ft);
std::filesystem::path home_directory();
alg_image             make_file_icon(alg_engine engine, FileIconKind kind);
FileIconKind          classify_file_icon(const std::string& ext_lower, bool is_dir);
void                  fd_parse_filters(FileDialogState& s, const char* filters_utf8);
void                  fd_build_places(FileDialogState& s);
void                  fd_rebuild_locations(FileDialogState& s);

// 导航、目录刷新与确认提交（file_dialog_ctl.cpp）
const char* fd_view_label(int32_t mode);
void        fd_sync_ok_label(FileDialogState& s);
void        fd_apply_view_mode(alg_widget self, FileDialogState& s, int32_t mode);
void        fd_refresh_entries(alg_widget self, FileDialogState& s);
bool        fd_navigate(alg_widget self, FileDialogState& s, const std::string& dir_utf8,
                        bool record_history);
void        fd_clear_confirm(alg_widget self, FileDialogState& s);
void        fd_commit_accept(alg_widget self, FileDialogState& s,
                             const std::vector<std::string>& paths, uint32_t out_flags);
void        fd_accept_impl(alg_widget self, FileDialogState& s);
void        fd_cancel_impl(alg_widget self, FileDialogState& s);

// 布局、主题、子控件构建与消息过程（file_dialog_ui.cpp）
void            fd_layout(alg_widget self, FileDialogState& s);
void            fd_apply_theme(alg_widget self, FileDialogState& s);
void            fd_init_children(alg_widget self, FileDialogState& s);
int32_t ALG_CALL file_dialog_proc(alg_widget self, int32_t event,
                                  const alg_widget_event_info* info, void* user);

// 路径选择编辑框消息过程（file_dialog_edit_file.cpp）
int32_t ALG_CALL edit_file_proc(alg_widget self, int32_t event,
                                const alg_widget_event_info* info, void* user);

} // namespace algui::file_dialog
