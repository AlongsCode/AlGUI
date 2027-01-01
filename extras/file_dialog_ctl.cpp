// 文件对话框（algui.file_dialog）导航刷新、确认提交、类注册与公开 C 接口。
#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "extras_components.h"
#include "file_dialog_internal.h"
#include "shared/abi_size.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace algui::file_dialog {

namespace fs = std::filesystem;

namespace {

void fd_sync_nav_buttons(FileDialogState& s) {
    if (s.btn_back != 0) {
        alg_widget_set_enabled(s.btn_back, s.nav_index > 0 ? 1 : 0);
    }
    if (s.btn_up != 0) {
        const fs::path cur = path_from_utf8(s.current_dir);
        const fs::path par = cur.parent_path();
        const int32_t can_up = (!par.empty() && par != cur) ? 1 : 0;
        alg_widget_set_enabled(s.btn_up, can_up);
    }
}

void fd_sync_places_highlight(alg_widget self, FileDialogState& s) {
    (void)self;
    for (size_t i = 0; i < s.place_btns.size() && i < s.places.size(); ++i) {
        const bool active = paths_equal_norm(s.places[i].path_utf8, s.current_dir);
        alg_button_set_checked(s.place_btns[i], active ? 1 : 0);
    }
}

void fd_show_confirm(alg_widget self, FileDialogState& s, ConfirmKind kind,
                     const std::string& msg, const std::string& pending_path, uint32_t pending_flags) {
    s.confirm_kind = kind;
    s.confirm_text = msg;
    s.pending_path = pending_path;
    s.pending_flags = pending_flags;
    if (s.lbl_confirm != 0) {
        alg_widget_set_text(s.lbl_confirm, msg.c_str());
        alg_widget_set_visible(s.lbl_confirm, 1);
    }
    const bool is_ask = (kind == ConfirmKind::Overwrite || kind == ConfirmKind::Create);
    if (s.btn_confirm_yes != 0) {
        alg_widget_set_text(s.btn_confirm_yes, kind == ConfirmKind::Overwrite ? "覆盖" : "创建");
        alg_widget_set_visible(s.btn_confirm_yes, is_ask ? 1 : 0);
    }
    if (s.btn_confirm_no != 0) {
        alg_widget_set_text(s.btn_confirm_no, is_ask ? "否" : "知道了");
        alg_widget_set_visible(s.btn_confirm_no, 1);
        alg_widget_set_focus(s.btn_confirm_no);
    }
    fd_layout(self, s);
    alg_widget_invalidate(self);
}

uint32_t fd_compute_out_flags(const FileDialogState& s, const std::string& final_path) {
    uint32_t out = s.flags & ~(ALG_OFN_READONLY | ALG_OFN_EXTENSIONDIFFERENT);
    if (s.chk_readonly != 0 && alg_widget_is_visible(s.chk_readonly) != 0 &&
        algui_check_box_is_checked(s.chk_readonly) != 0) {
        out |= ALG_OFN_READONLY;
    }
    if (!s.default_ext.empty() && !final_path.empty()) {
        std::string ext = path_to_utf8(path_from_utf8(final_path).extension());
        if (!ext.empty() && ext[0] == '.') ext.erase(ext.begin());
        std::string def = s.default_ext;
        if (!def.empty() && def[0] == '.') def.erase(def.begin());
        if (ascii_lower_str(ext) != ascii_lower_str(def)) {
            out |= ALG_OFN_EXTENSIONDIFFERENT;
        }
    }
    return out;
}

/// 解析多选引号列表："a.txt" "b.txt"
bool fd_parse_multi_quoted(const std::string& raw, std::vector<std::string>& out_names) {
    out_names.clear();
    size_t i = 0;
    while (i < raw.size()) {
        while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) ++i;
        if (i >= raw.size()) break;
        if (raw[i] != '"') return false;
        const size_t close = raw.find('"', i + 1);
        if (close == std::string::npos) return false;
        const std::string tok = raw.substr(i + 1, close - i - 1);
        if (!tok.empty()) out_names.push_back(tok);
        i = close + 1;
    }
    return out_names.size() >= 2;
}

} // namespace

const char* fd_view_label(int32_t mode) {
    switch (mode) {
        case ALG_LIST_VIEW_LIST: return "列表";
        case ALG_LIST_VIEW_ICON: return "图标";
        case ALG_LIST_VIEW_TILE: return "平铺";
        case ALG_LIST_VIEW_REPORT:
        default: return "详细";
    }
}

void fd_sync_ok_label(FileDialogState& s) {
    if (s.btn_ok == 0) return;
    if (s.mode == ALGUI_FILE_DLG_FOLDER) {
        alg_widget_set_text(s.btn_ok, "选择文件夹");
        return;
    }
    // 保存时选中目录，将确认按钮改为“打开”。
    if (s.mode == ALGUI_FILE_DLG_SAVE) {
        bool dir_sel = false;
        if (s.list_view != 0) {
            const int32_t row = algui_list_view_selected(s.list_view);
            if (row >= 0 && row < static_cast<int32_t>(s.entries.size()) &&
                s.entries[static_cast<size_t>(row)].is_dir) {
                dir_sel = true;
            }
        }
        alg_widget_set_text(s.btn_ok, dir_sel ? "打开" : "保存");
        return;
    }
    alg_widget_set_text(s.btn_ok, "打开");
}

void fd_apply_view_mode(alg_widget self, FileDialogState& s, int32_t mode) {
    const int32_t m = (mode >= ALG_LIST_VIEW_REPORT && mode <= ALG_LIST_VIEW_TILE)
                          ? mode
                          : ALG_LIST_VIEW_REPORT;
    s.view_mode = m;
    if (s.list_view != 0) {
        algui_list_view_set_view_mode(s.list_view, m);
        switch (m) {
            case ALG_LIST_VIEW_REPORT:
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_ROW_HEIGHT, 26.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_HEADER_HEIGHT, 28.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_CELL_PAD, 8.0f, ALG_STYLE_ANY_STATE);
                break;
            case ALG_LIST_VIEW_LIST:
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_ROW_HEIGHT, 24.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_ICON_SIZE, 16.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_CELL_PAD, 8.0f, ALG_STYLE_ANY_STATE);
                break;
            case ALG_LIST_VIEW_ICON:
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_TILE_WIDTH, 88.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_TILE_HEIGHT, 66.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_ICON_SIZE, 26.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_ITEM_GAP, 6.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_CELL_PAD, 8.0f, ALG_STYLE_ANY_STATE);
                break;
            case ALG_LIST_VIEW_TILE:
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_TILE_WIDTH, 176.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_TILE_HEIGHT, 32.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_ICON_SIZE, 18.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_ITEM_GAP, 4.0f, ALG_STYLE_ANY_STATE);
                alg_widget_set_style_number(s.list_view, ALGUI_STYLE_LIST_CELL_PAD, 6.0f, ALG_STYLE_ANY_STATE);
                break;
        }
        alg_widget_invalidate(s.list_view);
    }
    if (s.btn_view_mode != 0) {
        alg_widget_set_text(s.btn_view_mode, fd_view_label(m));
    }
    alg_widget_invalidate(self);
}

void fd_refresh_entries(alg_widget self, FileDialogState& s) {
    s.entries.clear();
    const fs::path dir_path = path_from_utf8(s.current_dir);
    std::string active_pattern = "*.*";
    if (!s.custom_wildcard.empty()) {
        active_pattern = s.custom_wildcard;
    } else if (s.filter_index >= 0 && s.filter_index < static_cast<int32_t>(s.filters.size())) {
        active_pattern = s.filters[static_cast<size_t>(s.filter_index)].pattern;
    }

    std::error_code ec;
    fs::directory_iterator it(dir_path, fs::directory_options::skip_permission_denied, ec);
    if (!ec) {
        for (const fs::directory_entry& de : it) {
            std::error_code item_ec;
            const bool is_dir = de.is_directory(item_ec);
            if (item_ec) continue;
            if (s.mode == ALGUI_FILE_DLG_FOLDER && !is_dir) continue;

            const std::string name = path_to_utf8(de.path().filename());
            if (name.empty()) continue;

            // 文件夹不受文件名筛选限制。
            if (!is_dir && !pattern_match_multi(name, active_pattern)) continue;

            DirItem item;
            item.name = name;
            item.full_path = normalize_dir_utf8(de.path());
            item.is_dir = is_dir;
            if (is_dir) {
                item.type_str = "文件夹";
                item.size_str = "";
                item.icon_kind = FileIconKind::Folder;
            } else {
                std::string ext = path_to_utf8(de.path().extension());
                if (!ext.empty() && ext[0] == '.') ext.erase(ext.begin());
                const std::string ext_lo = ascii_lower_str(ext);
                item.icon_kind = classify_file_icon(ext_lo, false);
                if (ext.empty()) {
                    item.type_str = "文件";
                } else {
                    std::string upper_ext = ext;
                    for (char& ch : upper_ext) {
                        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
                    }
                    item.type_str = upper_ext + " 文件";
                }
                const uintmax_t sz = de.file_size(item_ec);
                if (!item_ec) {
                    item.size_bytes = sz;
                    item.size_str = format_size_utf8(sz);
                }
            }
            const auto ft = de.last_write_time(item_ec);
            if (!item_ec) item.mtime_str = format_mtime_utf8(ft);
            s.entries.push_back(std::move(item));
        }
    }

    // 文件夹优先，其余按名称排序，忽略 ASCII 大小写。
    std::sort(s.entries.begin(), s.entries.end(), [](const DirItem& a, const DirItem& b) {
        if (a.is_dir != b.is_dir) return a.is_dir > b.is_dir;
        return ascii_lower_str(a.name) < ascii_lower_str(b.name);
    });

    if (s.list_view != 0) {
        algui_list_view_clear_selection(s.list_view);
        algui_list_view_set_model(s.list_view, &s.list_model);
        algui_list_view_notify(s.list_view, 0, static_cast<int32_t>(s.entries.size()));
    }
    fd_sync_ok_label(s);
    alg_widget_invalidate(self);
}

bool fd_navigate(alg_widget self, FileDialogState& s, const std::string& dir_utf8, bool record_history) {
    if (dir_utf8.empty()) return false;
    std::error_code ec;
    fs::path target = path_from_utf8(dir_utf8);
    if (target.is_relative() && !s.current_dir.empty()) {
        target = path_from_utf8(s.current_dir) / target;
    }
    if (!fs::exists(target, ec) || !fs::is_directory(target, ec)) return false;

    const std::string norm = normalize_dir_utf8(target);
    s.current_dir = norm;

    if (record_history) {
        const bool same_cur = (s.nav_index >= 0 &&
                               s.nav_index < static_cast<int32_t>(s.nav_history.size()) &&
                               paths_equal_norm(s.nav_history[static_cast<size_t>(s.nav_index)], norm));
        if (!same_cur) {
            // 后退后进入新目录时清除前进历史。
            if (s.nav_index + 1 < static_cast<int32_t>(s.nav_history.size())) {
                s.nav_history.resize(static_cast<size_t>(s.nav_index + 1));
            }
            s.nav_history.push_back(norm);
            s.nav_index = static_cast<int32_t>(s.nav_history.size()) - 1;
        }
    }

    fd_clear_confirm(self, s);
    fd_rebuild_locations(s);
    fd_sync_nav_buttons(s);
    fd_sync_places_highlight(self, s);
    fd_refresh_entries(self, s);
    return true;
}

void fd_clear_confirm(alg_widget self, FileDialogState& s) {
    if (s.confirm_kind == ConfirmKind::None) return;
    s.confirm_kind = ConfirmKind::None;
    s.confirm_text.clear();
    s.pending_path.clear();
    s.pending_flags = 0;
    if (s.lbl_confirm != 0) alg_widget_set_visible(s.lbl_confirm, 0);
    if (s.btn_confirm_yes != 0) alg_widget_set_visible(s.btn_confirm_yes, 0);
    if (s.btn_confirm_no != 0) alg_widget_set_visible(s.btn_confirm_no, 0);
    fd_layout(self, s);
    alg_widget_invalidate(self);
}

void fd_commit_accept(alg_widget self, FileDialogState& s,
                      const std::vector<std::string>& paths, uint32_t out_flags) {
    if (s.finished != 0) return;
    s.finished = 1;
    s.selected_paths = paths;

    alg_file_dialog_result res{};
    res.struct_size = sizeof(res);
    res.accepted = 1;
    res.flags = out_flags;
    res.filter_index = s.filter_index;
    res.count = static_cast<int32_t>(paths.size());
    if (!paths.empty()) {
        copy_fixed_buf(res.path_utf8, sizeof(res.path_utf8), paths[0]);
        const fs::path p = path_from_utf8(paths[0]);
        std::error_code ec;
        const fs::path dir = fs::is_directory(p, ec) ? p : p.parent_path();
        copy_fixed_buf(res.directory_utf8, sizeof(res.directory_utf8),
                       dir.empty() ? s.current_dir : normalize_dir_utf8(dir));
    } else {
        copy_fixed_buf(res.directory_utf8, sizeof(res.directory_utf8), s.current_dir);
    }
    s.result = res;

    if (s.on_done != nullptr) s.on_done(self, &res, s.user);
    alg_widget parent = alg_widget_parent(self);
    if (parent != 0 && algui_popup_top() == parent) {
        algui_popup_close(parent);
    }
}

void fd_cancel_impl(alg_widget self, FileDialogState& s) {
    if (s.finished != 0) return;
    s.finished = 1;
    s.selected_paths.clear();

    alg_file_dialog_result res{};
    res.struct_size = sizeof(res);
    res.accepted = 0;
    res.flags = s.flags;
    res.filter_index = s.filter_index;
    res.count = 0;
    copy_fixed_buf(res.directory_utf8, sizeof(res.directory_utf8), s.current_dir);
    s.result = res;

    if (s.on_done != nullptr) s.on_done(self, &res, s.user);
    alg_widget parent = alg_widget_parent(self);
    if (parent != 0 && algui_popup_top() == parent) {
        algui_popup_close(parent);
    }
}

void fd_accept_impl(alg_widget self, FileDialogState& s) {
    if (s.finished != 0) return;
    fd_clear_confirm(self, s);

    const std::string raw_in = trim_ascii(
        s.edit_filename != 0 ? alg_widget_get_text(s.edit_filename) : "");
    std::error_code ec;

    // 选择文件夹模式
    if (s.mode == ALGUI_FILE_DLG_FOLDER) {
        fs::path target = path_from_utf8(s.current_dir);
        if (!raw_in.empty()) {
            if (raw_in == "..") {
                algui_file_dialog_go_up(self);
                if (s.edit_filename != 0) alg_widget_set_text(s.edit_filename, "");
                return;
            }
            fs::path cand = path_from_utf8(raw_in);
            if (cand.is_relative()) cand = target / cand;
            target = cand;
        }
        if ((s.flags & ALG_OFN_NOVALIDATE) == 0 && !fs::is_directory(target, ec)) {
            fd_show_confirm(self, s, ConfirmKind::Notice,
                            "目标文件夹不存在，请选择有效目录。", "", 0);
            return;
        }
        const std::string norm = normalize_dir_utf8(target);
        fd_commit_accept(self, s, {norm}, fd_compute_out_flags(s, norm));
        return;
    }

    // 空文件名只刷新列表。
    if (raw_in.empty()) {
        fd_refresh_entries(self, s);
        return;
    }

    // ② 多选解析（ALG_OFN_ALLOWMULTISELECT 且打开模式）
    if (s.mode == ALGUI_FILE_DLG_OPEN && (s.flags & ALG_OFN_ALLOWMULTISELECT) != 0) {
        std::vector<std::string> multi_names;
        if (fd_parse_multi_quoted(raw_in, multi_names)) {
            std::vector<std::string> full_paths;
            const fs::path base = path_from_utf8(s.current_dir);
            const bool need_exist = (s.flags & ALG_OFN_NOVALIDATE) == 0 &&
                                    ((s.flags & (ALG_OFN_FILEMUSTEXIST | ALG_OFN_CREATEPROMPT)) != 0);
            for (const std::string& nm : multi_names) {
                fs::path p = path_from_utf8(nm);
                if (p.is_relative()) p = base / p;
                if (need_exist && (!fs::exists(p, ec) || fs::is_directory(p, ec))) {
                    fd_show_confirm(self, s, ConfirmKind::Notice,
                                    "找不到文件 \"" + nm + "\"，请检查文件名。", "", 0);
                    return;
                }
                full_paths.push_back(normalize_dir_utf8(p));
            }
            const uint32_t out_flags = fd_compute_out_flags(s, full_paths[0]);
            fd_commit_accept(self, s, full_paths, out_flags);
            return;
        }
    }

    // 去除路径外层的双引号。
    std::string text = raw_in;
    bool quoted = false;
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        quoted = true;
        text = text.substr(1, text.size() - 2);
    }

    // 处理当前目录和上级目录。
    if (text == ".") {
        if (s.edit_filename != 0) alg_widget_set_text(s.edit_filename, "");
        fd_refresh_entries(self, s);
        return;
    }
    if (text == "..") {
        if (s.edit_filename != 0) alg_widget_set_text(s.edit_filename, "");
        algui_file_dialog_go_up(self);
        return;
    }

    // 将通配符作为文件名筛选条件。
    if (!quoted && (text.find('*') != std::string::npos || text.find('?') != std::string::npos)) {
        s.custom_wildcard = text;
        fd_refresh_entries(self, s);
        return;
    }

    // 目标为现有目录时进入该目录。
    fs::path target = path_from_utf8(text);
    if (target.is_relative()) target = path_from_utf8(s.current_dir) / target;
    target = target.lexically_normal();

    if (fs::exists(target, ec) && fs::is_directory(target, ec)) {
        const std::string dir_str = normalize_dir_utf8(target);
        if (s.edit_filename != 0) alg_widget_set_text(s.edit_filename, "");
        fd_navigate(self, s, dir_str, true);
        return;
    }

    // 根据文件类型补齐默认扩展名。
    if (!quoted && !target.has_extension()) {
        std::string filter_ext;
        if (s.filter_index >= 0 && s.filter_index < static_cast<int32_t>(s.filters.size())) {
            filter_ext = first_concrete_ext(s.filters[static_cast<size_t>(s.filter_index)].pattern);
        }
        std::string append_ext = !filter_ext.empty() ? filter_ext : s.default_ext;
        if (!append_ext.empty() && append_ext[0] == '.') append_ext.erase(append_ext.begin());
        if (!append_ext.empty()) {
            fs::path with_ext = target;
            with_ext += path_from_utf8("." + append_ext);
            if (s.mode == ALGUI_FILE_DLG_SAVE) {
                target = with_ext;
            } else {
                // 打开文件时仅在原路径不存在且候选文件存在时补后缀。
                if (!fs::exists(target, ec) && fs::exists(with_ext, ec)) {
                    target = with_ext;
                }
            }
        }
    }

    const std::string norm_path = normalize_dir_utf8(target);
    const uint32_t out_flags = fd_compute_out_flags(s, norm_path);

    // ⑧ 校验与内联确认条（跳过条件：ALG_OFN_NOVALIDATE）
    if ((s.flags & ALG_OFN_NOVALIDATE) == 0) {
        const bool path_must_exist =
            (s.flags & (ALG_OFN_PATHMUSTEXIST | ALG_OFN_FILEMUSTEXIST | ALG_OFN_CREATEPROMPT)) != 0;
        const bool file_must_exist =
            (s.mode == ALGUI_FILE_DLG_OPEN) &&
            ((s.flags & (ALG_OFN_FILEMUSTEXIST | ALG_OFN_CREATEPROMPT)) != 0);

        const fs::path parent_dir = target.parent_path();
        if (path_must_exist && !parent_dir.empty() && !fs::is_directory(parent_dir, ec)) {
            fd_show_confirm(self, s, ConfirmKind::Notice,
                            "目录不存在，请检查路径后重试。", "", 0);
            return;
        }

        const bool file_exists = fs::exists(target, ec) && !fs::is_directory(target, ec);
        if (s.mode == ALGUI_FILE_DLG_OPEN) {
            if (!file_exists) {
                if ((s.flags & ALG_OFN_CREATEPROMPT) != 0) {
                    const std::string nm = path_to_utf8(target.filename());
                    fd_show_confirm(self, s, ConfirmKind::Create,
                                    "文件 \"" + nm + "\" 不存在，是否创建？",
                                    norm_path, out_flags);
                    return;
                }
                if (file_must_exist) {
                    const std::string nm = path_to_utf8(target.filename());
                    fd_show_confirm(self, s, ConfirmKind::Notice,
                                    "找不到文件 \"" + nm + "\"，请检查文件名。", "", 0);
                    return;
                }
            }
        } else if (s.mode == ALGUI_FILE_DLG_SAVE) {
            if (file_exists && (s.flags & ALG_OFN_OVERWRITEPROMPT) != 0) {
                const std::string nm = path_to_utf8(target.filename());
                fd_show_confirm(self, s, ConfirmKind::Overwrite,
                                "文件 \"" + nm + "\" 已存在，是否替换它？",
                                norm_path, out_flags);
                return;
            }
        }
    }

    fd_commit_accept(self, s, {norm_path}, out_flags);
}

} // namespace algui::file_dialog

using namespace algui::file_dialog;

// 公共 C ABI 导出（写在匿名 namespace 之外，保证外部链接）

int32_t algui_file_dialog_ctl_register_self(alg_engine engine) {
    int32_t count = 0;
    {
        alg_widget_class cls{};
        cls.struct_size = sizeof(cls);
        cls.class_name_utf8 = ALGUI_CLASS_FILE_DIALOG;
        cls.user_data_size = static_cast<uint32_t>(sizeof(FileDialogState));
        cls.flags = ALG_WCF_INTERACTIVE;
        cls.cursor = ALG_CURSOR_ARROW;
        cls.proc = &file_dialog_proc;
        if (alg_widget_class_register(engine, &cls) != 0) ++count;
    }
    {
        alg_widget_class cls{};
        cls.struct_size = sizeof(cls);
        cls.class_name_utf8 = ALGUI_CLASS_EDIT_FILE;
        cls.user_data_size = static_cast<uint32_t>(sizeof(EditFileState));
        cls.flags = ALG_WCF_INTERACTIVE | ALG_WCF_FOCUSABLE;
        cls.cursor = ALG_CURSOR_ARROW;
        cls.proc = &edit_file_proc;
        if (alg_widget_class_register(engine, &cls) != 0) ++count;
    }
    return count;
}

extern "C" {

int32_t ALG_CALL algui_file_pattern_match(const char* filename_utf8, const char* pattern_utf8) {
    if (filename_utf8 == nullptr) return 0;
    if (pattern_utf8 == nullptr || pattern_utf8[0] == '\0') return 1;
    return pattern_match_multi(filename_utf8, pattern_utf8) ? 1 : 0;
}

void ALG_CALL algui_file_dialog_measure(uint32_t flags, int32_t* out_w, int32_t* out_h) {
    const int32_t w = (flags & ALG_OFN_NOPLACESBAR) != 0 ? kFileDlgNoPlacesW : kFileDlgDefW;
    if (out_w != nullptr) *out_w = w;
    if (out_h != nullptr) *out_h = kFileDlgDefH;
}

alg_widget ALG_CALL algui_file_dialog_create(alg_widget parent,
                                              const alg_file_dialog_desc* desc,
                                              algui_file_dialog_done_fn on_done,
                                              void* user) {
    if (!parent || (desc && algui::abi::declared_size(desc) < sizeof(*desc))) return 0;
    const uint32_t flags = desc != nullptr ? desc->flags : 0u;
    int32_t def_w = kFileDlgDefW;
    int32_t def_h = kFileDlgDefH;
    algui_file_dialog_measure(flags, &def_w, &def_h);
    const alg_rect r{0.0f, 0.0f, static_cast<float>(def_w), static_cast<float>(def_h)};

    alg_widget w = alg_widget_create_ex(parent, ALGUI_CLASS_FILE_DIALOG, &r);
    if (w == 0) return 0;
    FileDialogState* s = fd_of(w);
    if (s == 0) return 0;

    s->on_done = on_done;
    s->user = user;
    if (desc != nullptr) {
        s->mode = (desc->mode >= ALGUI_FILE_DLG_OPEN && desc->mode <= ALGUI_FILE_DLG_FOLDER)
                      ? desc->mode
                      : ALGUI_FILE_DLG_OPEN;
        s->flags = desc->flags;
        if (desc->title_utf8 != nullptr && desc->title_utf8[0] != '\0') {
            s->title = desc->title_utf8;
        }
        if (desc->default_ext_utf8 != nullptr) {
            s->default_ext = desc->default_ext_utf8;
            if (!s->default_ext.empty() && s->default_ext[0] == '.') s->default_ext.erase(0, 1);
        }
        s->filter_index = desc->filter_index;
        s->view_mode = (desc->view_mode >= ALG_LIST_VIEW_REPORT && desc->view_mode <= ALG_LIST_VIEW_TILE)
                           ? desc->view_mode
                           : ALG_LIST_VIEW_REPORT;
    }
    if (s->title.empty()) {
        s->title = (s->mode == ALGUI_FILE_DLG_SAVE)   ? "另存为"
                 : (s->mode == ALGUI_FILE_DLG_FOLDER) ? "选择文件夹"
                                                      : "打开";
    }

    fd_parse_filters(*s, desc != nullptr ? desc->filters_utf8 : nullptr);
    fd_init_children(w, *s);

    alg_widget_set_text(s->lbl_title, s->title.c_str());
    if (s->cmb_filter != 0) {
        s->suppress = 1;
        algui_combo_box_set_model(s->cmb_filter, &s->filter_model);
        algui_combo_box_set_selected(s->cmb_filter, s->filter_index);
        s->suppress = 0;
    }
    if (desc != 0 && desc->initial_file_utf8 != 0 && s->edit_filename != 0) {
        alg_widget_set_text(s->edit_filename, desc->initial_file_utf8);
    }

    fd_apply_view_mode(w, *s, s->view_mode);

    std::error_code ec;
    std::string start_dir;
    if (desc != nullptr && desc->initial_dir_utf8 != nullptr && desc->initial_dir_utf8[0] != '\0') {
        const fs::path cand = path_from_utf8(desc->initial_dir_utf8);
        if (fs::is_directory(cand, ec)) start_dir = normalize_dir_utf8(cand);
    }
    if (start_dir.empty()) {
        start_dir = normalize_dir_utf8(fs::current_path(ec));
    }
    fd_navigate(w, *s, start_dir, true);
    fd_layout(w, *s);
    fd_apply_theme(w, *s);
    return w;
}

int32_t ALG_CALL algui_file_dialog_navigate(alg_widget dialog, const char* dir_utf8) {
    FileDialogState* s = fd_of(dialog);
    if (s == nullptr || dir_utf8 == nullptr || dir_utf8[0] == '\0') return 0;
    return fd_navigate(dialog, *s, dir_utf8, true) ? 1 : 0;
}

int32_t ALG_CALL algui_file_dialog_directory(alg_widget dialog, char* buf, int32_t cap) {
    const FileDialogState* s = fd_of(dialog);
    if (s == nullptr) return 0;
    return copy_str_out(s->current_dir, buf, cap);
}

int32_t ALG_CALL algui_file_dialog_go_back(alg_widget dialog) {
    FileDialogState* s = fd_of(dialog);
    if (s == nullptr || s->nav_index <= 0) return 0;
    --s->nav_index;
    const std::string target = s->nav_history[static_cast<size_t>(s->nav_index)];
    return fd_navigate(dialog, *s, target, /*record_history=*/false) ? 1 : 0;
}

int32_t ALG_CALL algui_file_dialog_go_up(alg_widget dialog) {
    FileDialogState* s = fd_of(dialog);
    if (s == nullptr || s->current_dir.empty()) return 0;
    const fs::path cur = path_from_utf8(s->current_dir);
    const fs::path par = cur.parent_path();
    if (par.empty() || par == cur) return 0;
    return fd_navigate(dialog, *s, normalize_dir_utf8(par), /*record_history=*/true) ? 1 : 0;
}

void ALG_CALL algui_file_dialog_set_view_mode(alg_widget dialog, int32_t view_mode) {
    FileDialogState* s = fd_of(dialog);
    if (s != nullptr) fd_apply_view_mode(dialog, *s, view_mode);
}

int32_t ALG_CALL algui_file_dialog_view_mode(alg_widget dialog) {
    const FileDialogState* s = fd_of(dialog);
    return s != nullptr ? s->view_mode : ALG_LIST_VIEW_REPORT;
}

int32_t ALG_CALL algui_file_dialog_set_filter_index(alg_widget dialog, int32_t index) {
    FileDialogState* s = fd_of(dialog);
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->filters.size())) return 0;
    s->filter_index = index;
    s->custom_wildcard.clear();
    if (s->cmb_filter != 0) {
        s->suppress = 1;
        algui_combo_box_set_selected(s->cmb_filter, index);
        s->suppress = 0;
    }
    fd_refresh_entries(dialog, *s);
    return 1;
}

int32_t ALG_CALL algui_file_dialog_selected_count(alg_widget dialog) {
    const FileDialogState* s = fd_of(dialog);
    return s != nullptr ? static_cast<int32_t>(s->selected_paths.size()) : 0;
}

int32_t ALG_CALL algui_file_dialog_selected_path(alg_widget dialog, int32_t index,
                                                 char* buf, int32_t cap) {
    const FileDialogState* s = fd_of(dialog);
    if (s == nullptr || index < 0 || index >= static_cast<int32_t>(s->selected_paths.size())) {
        return 0;
    }
    return copy_str_out(s->selected_paths[static_cast<size_t>(index)], buf, cap);
}

int32_t ALG_CALL algui_file_dialog_result(alg_widget dialog,
                                          alg_file_dialog_result* out_result) {
    const FileDialogState* s = fd_of(dialog);
    if (s == nullptr || !algui::abi::output_fits(out_result)) return 0;
    *out_result = s->result;
    return s->finished != 0 ? 1 : 0;
}

void ALG_CALL algui_file_dialog_accept(alg_widget dialog) {
    FileDialogState* s = fd_of(dialog);
    if (s != nullptr) fd_accept_impl(dialog, *s);
}

void ALG_CALL algui_file_dialog_cancel(alg_widget dialog) {
    FileDialogState* s = fd_of(dialog);
    if (s != nullptr) fd_cancel_impl(dialog, *s);
}

alg_widget ALG_CALL algui_file_dialog_part(alg_widget dialog, int32_t part) {
    FileDialogState* s = fd_of(dialog);
    if (s == 0) return 0;
    switch (part) {
        case ALGUI_FILE_DLG_PART_LOCATION:    return s->cmb_location;
        case ALGUI_FILE_DLG_PART_BACK:        return s->btn_back;
        case ALGUI_FILE_DLG_PART_UP:          return s->btn_up;
        case ALGUI_FILE_DLG_PART_NEW_FOLDER:  return s->btn_new_folder;
        case ALGUI_FILE_DLG_PART_VIEW_MODE:   return s->btn_view_mode;
        case ALGUI_FILE_DLG_PART_LIST:        return s->list_view;
        case ALGUI_FILE_DLG_PART_FILENAME:    return s->edit_filename;
        case ALGUI_FILE_DLG_PART_FILTER:      return s->cmb_filter;
        case ALGUI_FILE_DLG_PART_READONLY:    return s->chk_readonly;
        case ALGUI_FILE_DLG_PART_OK:          return s->btn_ok;
        case ALGUI_FILE_DLG_PART_CANCEL:      return s->btn_cancel;
        case ALGUI_FILE_DLG_PART_CONFIRM_YES: return s->btn_confirm_yes;
        case ALGUI_FILE_DLG_PART_CONFIRM_NO:  return s->btn_confirm_no;
        default: return 0;
    }
}

int32_t ALG_CALL algui_file_dialog_has_confirm(alg_widget dialog) {
    const FileDialogState* s = fd_of(dialog);
    return (s != nullptr && s->confirm_kind != ConfirmKind::None) ? 1 : 0;
}

} // extern "C"
