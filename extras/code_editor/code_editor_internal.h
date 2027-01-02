#pragma once
#include <chrono>

#include <algui/algui_extras.h>

#include "code_commands.h"
#include "../base/edit_box_builtin.h"
#include "../shared/viewport.h"
#include "../shared/widget_access.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace algui::code_editor {

using algui::extras::Viewport;

constexpr float kPadding = 6;
constexpr float kIndent = 22;
constexpr float kStatementLead = 4;
constexpr float kStatementPadding = 2;
constexpr alg_color kFlowColors[] = {{128, 128, 128, 255}};
constexpr alg_color kBracketColors[] = {{141, 58, 168, 255}, {32, 119, 113, 255}, {177, 77, 34, 255}};
constexpr alg_color kBracketColorsDark[] = {{255, 215, 0, 255}, {218, 112, 214, 255}, {86, 156, 214, 255}};
constexpr int kMaxParamExpandDepth = 8;

struct ParamMetaEntry {
    std::string name;
    std::string type;
    std::string flags;
    std::string remark;
    bool optional = false;
    std::vector<std::pair<std::string, std::string>> attrs;
};

struct ParsedCallArg {
    std::string text;
};

struct ParsedCall {
    enum class Kind { Call, Infix, JsonObject, JsonArray } kind = Kind::Call;
    std::string callee;
    std::string op_separator;
    bool variadic_op = false;
    size_t expr_start_byte = 0;
    size_t expr_end_byte = 0;
    size_t open_paren_byte = 0;
    size_t open_paren_len = 1;
    size_t close_paren_byte = 0;
    size_t close_paren_len = 1;
    std::vector<std::string> keys; // 仅 JsonObject：各键名（去外层引号后的显示文本）
    std::vector<ParsedCallArg> args;
};

using ParamPath = std::vector<int>;

struct ExpandedParamTable {
    enum class TableKind { Call, Infix, JsonObject, JsonArray };
    int parent_row = -1;
    int depth = 0;
    ParamPath path;
    TableKind kind = TableKind::Call;
    std::string callee;
    int32_t open_paren_byte = 0;
    int base_meta_count = 0;
    bool variadic = false;
    bool is_infix = false;
    bool simple_mode = true;
    bool show_arg_names = true;
    std::vector<ParamMetaEntry> meta;
    std::vector<std::string> values;
    std::vector<uint8_t> can_expand;
    std::vector<std::unique_ptr<ExpandedParamTable>> children;
    std::vector<float> param_row_offsets;
    std::vector<float> param_value_offsets;
    std::array<float, 4> col_widths{108.0f, 118.0f, 200.0f, 200.0f};
    float top_y = 0.0f;
    float header_h = 20.0f;
    float row_h = 22.0f;
    float total_h = 0.0f;
    float left_x = 0.0f;
    float total_w = 0.0f;
    float subtree_right_x = 0.0f;
};

struct ParamHitResult {
    enum class Kind { None, Toggle, KeyCell, ValueCell, ParamLabelCell };
    Kind kind = Kind::None;
    ParamPath path;
    float local_x = 0.0f;
};

struct RowRange {
    int first = 0;
    int last = 0;
};

enum class DragMode {
    None = 0,
    Gutter = 1,
    Cell = 2
};

struct CellGroup {
    std::vector<float> widths;
    std::vector<double> edges;
};

struct EditorMetrics {
    bool compact = false;
    float number_char_width = 6;
    float wide_char_width = 12;
    float table_row_h = 20;
    float stmt_row_h = 16;
    float non_source_row_h = 20;
    std::string family;
    float size = -1.0f;
    uint32_t generation = 1;
    bool valid = false;
    // 语句行文本宽度缓存（按文本内容键控，字体变化时清空），避免每次重建对全部行重新做排版
    std::unordered_map<std::string, float> statement_widths;
};

struct EditorPalette {
    std::vector<alg_color> flow_colors{std::begin(kFlowColors), std::end(kFlowColors)};
    std::vector<alg_color> bracket_colors{std::begin(kBracketColors), std::end(kBracketColors)};
    bool custom_bracket_palette = false;
};

struct InlineEditor {
    // The widget tree owns the child. Unregister the callbacks before releasing the parent.
    alg_widget widget = 0;
    alg_color text_color{0, 0, 0, 1};
    alg_color caret_color{0, 0, 0, 1};
    alg_color selection_color{0, 0, 0, 1};
    std::string font_family;
    float font_size = -1.0f;

    void disconnect() const {
        if (!widget) return;
        algui_edit_box_on_change(widget, nullptr, nullptr);
        algui_edit_box_on_caret_change(widget, nullptr, nullptr);
        algui_edit_box_on_drag(widget, nullptr, nullptr);
        algui_edit_box_on_text_filter(widget, nullptr, nullptr);
        algui_edit_box_on_key_code(widget, nullptr, nullptr);
        algui_edit_box_on_context_menu(widget, nullptr, nullptr);
        alg_widget_on_focus(widget, nullptr, nullptr);
    }
};

struct RowSelection {
    std::vector<RowRange> ranges;
    std::unordered_set<int> headings;
    int anchor = -1, focus = -1;
    bool all = false;
};

struct SelectionDrag {
    std::vector<RowRange> base_ranges;
    DragMode mode = DragMode::None;
    int start_row = -1, start_col = 0;
    int32_t anchor_cp = 0;
    bool crossed_row = false;
    bool ctrl_remove = false;
    bool cross_row = false;
    float last_x = 0.0f, last_y = 0.0f;
    float autoscroll_accum_ms = 0.0f;
};

struct CodeEditor : SourceDocument {
    bool readonly = false;
    bool source_mode = false;
    std::vector<float> slot_tops;
    float content_bottom = 0;
    float source_width = 0;
    bool decl_scope_dirty = true;
    mutable std::string cached_export_source;
    mutable bool export_source_dirty = true;
    int max_line_number = 1;
    float number_gutter = 0;
    float fold_gutter = 0;
    std::vector<CellGroup> groups;
    std::vector<SourceBlock> source_blocks{
        {ALGUI_CODE_BLOCK_IF, "如果", "如果结束", "", "否则"},
        {ALGUI_CODE_BLOCK_IF, "如果真", "如果真结束", "", ""},
        {ALGUI_CODE_BLOCK_SWITCH, "判断开始", "判断结束", "判断", "默认"},
        {ALGUI_CODE_BLOCK_SWITCH, "条件判断开始", "条件判断结束", "条件判断", "条件默认"},
        {ALGUI_CODE_BLOCK_LOOP, "计次循环首", "计次循环尾", "", ""},
        {ALGUI_CODE_BLOCK_LOOP, "判断循环首", "判断循环尾", "", ""},
        {ALGUI_CODE_BLOCK_LOOP, "循环判断首", "循环判断尾", "", ""},
        {ALGUI_CODE_BLOCK_LOOP, "变量循环首", "变量循环尾", "", ""},
        {ALGUI_CODE_BLOCK_SWITCH, "尝试", "尝试结束", "出错", ""},
        {ALGUI_CODE_BLOCK_IF, "并发", "并发结束", "", ""}
    };
    std::vector<int> visible;
    std::vector<int> slots;
    std::vector<int> folded_counts;
    std::vector<uint8_t> row_in_foldable;
    bool layout_dirty = true;
    std::unordered_set<std::string> keywords, functions;
    std::unordered_map<std::string, int> declared_functions;
    std::unordered_set<std::string> project_globals;
    std::unordered_set<std::string> defined_macros;
    std::unordered_map<std::string, Declaration> global_names;
    std::vector<int> row_scopes;
    std::vector<std::unordered_map<std::string, Declaration>> local_names;
    std::string if_true_word, if_else_word;
    EditorMetrics metrics;
    EditorPalette palette;
    Viewport viewport;
    InlineEditor input;
    RowSelection selection;
    SelectionDrag drag;
    int row = -1, column = -1;
    int active_row = -1, active_col = 0;
    float goal_x = -1.0f;
    int hover_fold_row = -1;
    int hover_param_toggle_row = -1;
    ParamPath hover_param_toggle_path;
    std::unordered_map<int, std::set<ParamPath>> expanded_param_paths;
    std::unordered_map<int, ExpandedParamTable> param_tables;
    bool last_param_expand_simple = true;
    bool last_show_argument_names = true;
    // 语句行调用展开能力缓存：0 = 不可展开，1 = 可展开，2 = 未知（仅在需要显示 [+]/[-] 时按需询问 param_provider）
    mutable std::vector<uint8_t> row_can_expand;
    alg_widget self_widget = 0;
    int active_param_row = -1;
    ParamPath active_param_path;
    bool editing_param = false;
    bool editing_param_key = false;
    bool active_param_label = false;
    DocumentHistory history;
    float statement_lead = kStatementLead;
    algui_code_editor_change_fn change = nullptr;
    void* change_user = nullptr;
    algui_code_editor_change_fn draft = nullptr;
    void* draft_user = nullptr;
    algui_code_editor_source_preview_fn preview = nullptr;
    void* preview_user = nullptr;
    algui_code_editor_draw_fn draw = nullptr;
    void* draw_user = nullptr;
    algui_code_editor_gutter_fn gutter_click = nullptr;
    void* gutter_user = nullptr;
    algui_code_editor_key_fn key_preview = nullptr;
    void* key_preview_user = nullptr;
    algui_code_editor_key_code_fn key_code_preview = nullptr;
    void* key_code_preview_user = nullptr;
    algui_code_editor_caret_fn caret_change = nullptr;
    void* caret_change_user = nullptr;
    algui_code_editor_before_commit_fn before_commit = nullptr;
    void* before_commit_user = nullptr;
    algui_code_editor_cell_activate_fn cell_activate_cb = nullptr;
    void* cell_activate_user = nullptr;
    alg_click_fn edit_end = nullptr;
    void* edit_end_user = nullptr;
    algui_code_editor_param_provider_fn param_provider = nullptr;
    void* param_provider_user = nullptr;
    algui_code_editor_hover_fn hover_cb = nullptr;
    void* hover_user = nullptr;
    algui_code_editor_ctrl_click_fn ctrl_click_cb = nullptr;
    void* ctrl_click_user = nullptr;
    algui_code_editor_ctrl_click_fn ctrl_probe_cb = nullptr;
    void* ctrl_probe_user = nullptr;
    algui_code_editor_context_menu_fn context_menu_cb = nullptr;
    void* context_menu_user = nullptr;
    bool opening_context_menu = false;
    bool ctrl_link_active = false;
    int ctrl_link_row = -1;
    int ctrl_link_col = -1;
    int ctrl_link_byte = -1;
    alg_rect ctrl_link_rect{};
    bool hover_pending = false;
    bool hover_active = false;
    std::chrono::steady_clock::time_point hover_since{};
    float hover_dwell_ms = 0.0f;
    float hover_local_x = -1.0f;
    float hover_local_y = -1.0f;
    int hover_active_row = -1;
    int diag_focus_row = -1;   // 错误列表跳转后的诊断高亮行（仅该行画错误/警告底色）
    int hover_active_col = -1;
    int hover_active_heading = 0; // 0 = 代码/声明格, 1 = 声明表头, 2 = 参数展开表行
    std::string hover_active_tag;
    float hover_active_x = -1.0f;
    float hover_active_y = -1.0f;
    uint8_t suppress_ctrl_char = 0;
    bool suppress_next_space = false;
    std::string pending_auto_close_tail;
    int active_flag_sub = 0;
    bool self_focused = false;
    bool flag_caret_on = true;
    float flag_caret_phase_ms = 0.0f;
    bool flag_toggled_on_press = false;
    bool decl_insert_defaults = false;
    std::string search_query;
    bool search_match_case = false;
    bool search_whole_word = false;
    int32_t search_cur_row = -1;
    int32_t search_cur_col = -1;
    int32_t search_cur_byte_start = -1;
    int32_t search_cur_byte_len = 0;
    int32_t range_sel_row = -1;
    int32_t range_sel_col = -1;
    int32_t range_sel_byte_start = -1;
    int32_t range_sel_byte_len = 0;
};

struct StatementAnchor {
    float layout_x;
    float ink_x;
    float top;
    float middle;
};

enum class CommentOp { Toggle, Comment, Uncomment };

struct WrapBlockSpec {
    const char* head_kw;      // e.g. ".如果" / ".判断开始"
    const char* default_args; // e.g. "()" / "(, )"
    const char* fallback_kw;  // e.g. ".否则" / ".默认" / ""
    const char* end_kw;       // e.g. ".如果结束" / ".判断循环尾"
    bool        end_has_parens;
    bool        cond_on_end;  // true for 循环判断首/循环判断尾
};

struct ResolvedEditorTheme {
    alg_color bg{255, 255, 255, 255};
    bool dark = false;
    bool ink_dark = false;
    bool classic_easy_light = false;
    alg_color input_ink{30, 30, 36, 255};
    alg_color text_ink{28, 38, 56, 255};
    alg_color flag_ink{80, 90, 70, 255};
    alg_color inactive_ink{36, 36, 36, 153};
    alg_color selection_color{173, 214, 255, 160};
    alg_color range_selection_color{173, 214, 255, 165};
    alg_color decl_selection_color{173, 214, 255, 195};
    alg_color active_row_color{238, 243, 250, 255};
    alg_color active_row_border{212, 224, 240, 255};
    alg_color header_override{};
    alg_color header_text_color{32, 32, 32, 255};
    alg_color rule_color{136, 136, 136, 255};
    alg_color gutter_color{236, 236, 236, 255};
    alg_color line_number_color{0, 133, 196, 255};
    alg_color scrollbar_color{144, 144, 144, 255};
    // 语句语法色
    alg_color keyword{38, 75, 180, 255};
    alg_color function{131, 56, 145, 255};
    alg_color string_lit{158, 64, 39, 255};
    alg_color number_lit{26, 108, 117, 255};
    alg_color comment{71, 109, 67, 255};
    alg_color constant{136, 23, 152, 255};
    alg_color macro{136, 23, 152, 255};
    alg_color local_var{180, 85, 0, 255};
    alg_color param_var{180, 85, 0, 255};
    alg_color member_var{180, 85, 0, 255};
    alg_color global_var{180, 85, 0, 255};
    // 声明表文本色
    alg_color decl_string{163, 21, 21, 255};
    alg_color decl_dll_span{128, 0, 0, 255};
    alg_color decl_constant{136, 23, 152, 255};
    alg_color decl_keyword{0, 0, 220, 255};
    alg_color decl_number{128, 0, 0, 255};
    alg_color decl_function{0, 0, 128, 255};
    alg_color decl_type{0, 0, 192, 255};
    alg_color decl_comment{0, 128, 0, 255};
    alg_color decl_local_var{28, 38, 56, 255};
    alg_color decl_param_var{28, 38, 56, 255};
    alg_color decl_member_var{28, 38, 56, 255};
    alg_color decl_global_var{28, 38, 56, 255};
    // 参数子表配色
    alg_color param_header_ink{74, 82, 100, 255};
    alg_color param_name_ink{0, 56, 148, 255};
    alg_color param_type_ink{38, 127, 153, 255};
    alg_color param_remark_ink{74, 114, 74, 255};
    // 每帧布尔样式开关
    bool show_grid = false;
    bool show_gutter_marks = false;
    bool show_line_numbers = false;
    bool show_block_lines = true;
    bool dotted_branch_lines = true;
    bool show_argument_lines = true;
    bool show_argument_names = true;
    bool param_expand_simple = true;
};

// --- Small inline accessors ---

inline CodeEditor* code_of(alg_widget widget) {
    return static_cast<CodeEditor*>(algui_instance_data_of_class(widget, ALGUI_CLASS_CODE_EDITOR));
}

inline Cell* cell_at(CodeEditor& editor, int row, int col) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return nullptr;
    auto& cells = editor.rows[static_cast<size_t>(row)];
    return col >= 0 && col < static_cast<int>(cells.size()) ? &cells[static_cast<size_t>(col)] : nullptr;
}

inline const Cell* cell_at(const CodeEditor& editor, int row, int col) {
    if (row < 0 || row >= static_cast<int>(editor.rows.size())) return nullptr;
    const auto& cells = editor.rows[static_cast<size_t>(row)];
    return col >= 0 && col < static_cast<int>(cells.size()) ? &cells[static_cast<size_t>(col)] : nullptr;
}

inline bool same_color_rgba(alg_color a, alg_color b) noexcept {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline bool is_group_row(const CodeEditor& editor, int row) {
    return !editor.rows[static_cast<size_t>(row)].empty() &&
           editor.rows[static_cast<size_t>(row)][0].group >= 0;
}

inline float cell_padding(const CodeEditor& editor, int row) {
    return editor.source_mode && editor.declarations[static_cast<size_t>(row)].kind == Declaration::None
        ? kStatementPadding : kPadding;
}

inline void invalidate_source_cache(CodeEditor& editor) {
    editor.export_source_dirty = true;
    editor.cached_export_source.clear();
}

inline const std::string& cached_serialize_source(const CodeEditor& editor) {
    if (editor.export_source_dirty) {
        editor.cached_export_source = serialize_source(editor);
        editor.export_source_dirty = false;
    }
    return editor.cached_export_source;
}

inline void push_undo_snapshot(CodeEditor& editor) {
    if (editor.source_mode) editor.history.record(cached_serialize_source(editor));
}

inline int active_or_edit_row(const CodeEditor& editor) noexcept {
    if (editor.row >= 0) return editor.row;
    if (editor.active_row >= 0) return editor.active_row;
    return editor.visible.empty() ? -1 : editor.visible.front();
}

inline int slot_at_doc_y(const CodeEditor& editor, float doc_y) {
    return static_cast<int>(std::upper_bound(
        editor.slot_tops.begin(), editor.slot_tops.end(), doc_y) - editor.slot_tops.begin()) - 1;
}

inline bool code_style_flag(alg_widget widget, const char* name, bool fallback) {
    return alg_widget_style_number(widget, name, fallback ? 1.0f : 0.0f, ALG_STYLE_ANY_STATE) != 0.0f;
}

// --- code_editor_theme.cpp ---
ResolvedEditorTheme resolve_editor_theme(alg_widget self, const CodeEditor& editor);
alg_color decl_header_fill(const ResolvedEditorTheme& theme, Declaration eff_kind);
alg_color literal_value_color(const ResolvedEditorTheme& theme, std::string_view text, bool attr_value);
void sync_input_style(alg_widget self, CodeEditor& editor, bool transparent_text);
bool is_easy_ident_cp(uint32_t cp);
size_t skip_easy_string(std::string_view text, size_t after_open, uint32_t open_cp, size_t limit);
bool is_date_literal_inner(std::string_view inner) noexcept;
bool is_comment_start(std::string_view text, size_t pos, uint32_t cp) noexcept;
bool editing_subprogram_name(const CodeEditor& editor);
bool declared_call(const CodeEditor& editor, const std::string& word, std::string_view line,
                   size_t start, size_t end);
Declaration variable_kind(const CodeEditor& editor, int scope, const std::string& word);
alg_color variable_color(const ResolvedEditorTheme& theme, Declaration kind, bool for_decl = false);
std::string fold_ascii_lower(std::string_view text);
bool is_condition_attr_value_cell(const CodeEditor& editor, int row, Declaration kind, int col);
std::vector<Span> syntax_condition_expr(const ResolvedEditorTheme& theme, const CodeEditor& editor,
                                        std::string_view text, bool for_decl = false);
std::vector<Span> syntax(const ResolvedEditorTheme& theme, const CodeEditor& editor,
                         int row, std::string_view text);
std::string format_easy_statement(std::string_view raw);
bool is_empty_parens_only(std::string_view tv) noexcept;

// --- code_editor_layout.cpp ---
void normalize_sel_ranges(CodeEditor& editor);
void clear_row_selection(CodeEditor& editor);
bool has_row_selection(const CodeEditor& editor);
bool is_row_selected(const CodeEditor& editor, int row);
bool can_drag_select_row(const CodeEditor& editor, int row);
bool is_decl_heading_selected(const CodeEditor& editor, int row);
float declaration_table_width(const CodeEditor& editor, int row);
int selected_row_count(const CodeEditor& editor);
void set_single_row_range(CodeEditor& editor, int anchor, int focus);
void add_row_range(CodeEditor& editor, int a, int b);
void remove_row_range(CodeEditor& editor, int a, int b);
void reset_drag_state(CodeEditor& editor);
const char* const* declaration_titles(Declaration kind, bool in_class = false);
int declaration_columns(Declaration kind);
int decl_visual_slot_count(Declaration eff_kind);
void decl_cell_visual_span(Declaration eff_kind, int col, int& slot_first, int& slot_end);
int decl_header_visual_spans(Declaration eff_kind, int out_first[8], int out_end[8]);
std::string read_live_edit_with_preedit(alg_widget input);
float table_text_width(alg_widget self, std::string_view text);
float cached_table_text_width(alg_widget self, CodeEditor& editor, std::string_view text);
void measure_tables(alg_widget self, CodeEditor& editor);
bool is_top_level_decl(Declaration kind);
int sub_body_end(const SourceDocument& doc, int sub_row);
int sub_body_end(const CodeEditor& editor, int sub_row);
Flow* flow_at_head(CodeEditor& editor, int row);
const Flow* flow_at_head(const CodeEditor& editor, int row);
bool is_foldable_row(const CodeEditor& editor, int row, bool* out_folded = nullptr);
bool row_inside_foldable(const CodeEditor& editor, int row);
bool is_flag_cell_kind(Declaration kind, int col, bool in_class = false);
bool is_flag_cell(const CodeEditor& editor, int row, int col);
int flag_sub_count(Declaration kind, int col);
bool is_active_flag_cell(const CodeEditor& editor);
int flag_sub_from_local_x(const CodeEditor& editor, int row, int col, float local_x);
alg_rect flag_sub_rect(const CodeEditor& editor, const alg_rect& cell_bounds, int row, int col, int sub);
const char* single_flag_label(Declaration kind, int col);
bool flag_sub_is_checked(const CodeEditor& editor, int row, int col, int sub);
alg_rect flag_caret_rect(const CodeEditor& editor, const alg_rect& cell_bounds, int row, int col, int sub);
void rebuild(alg_widget self, CodeEditor& editor);
float gutter(const alg_rect& body);
float source_code_lead(const CodeEditor& editor, const alg_rect& body);
float scroll_bottom_overscroll(alg_widget self, const CodeEditor& editor, float view_h);
void sync_view(alg_widget self, CodeEditor& editor, const alg_rect& body);
alg_rect row_rect(CodeEditor& editor, const alg_rect& body, int slot);
alg_rect cell_rect(CodeEditor& editor, const alg_rect& body, int row, int col);
StatementAnchor statement_anchor(alg_widget self, CodeEditor& editor, const alg_rect& body, int row);
bool fold_badge_rect(alg_widget self, CodeEditor& editor, const alg_rect& body, int row,
                     const alg_rect& bounds, alg_rect& out_pill, std::string* out_label = nullptr);
float compute_input_scroll_x(alg_widget self, alg_widget input, std::string_view text_sv, float padding);
void reveal_row(CodeEditor& editor, int row);
void scroll_row_into_view(alg_widget self, CodeEditor& editor, int row);
int pick_editable_col(const CodeEditor& editor, int row, int preferred, bool skip_flags);
int step_visible_row(const CodeEditor& editor, int row, int delta);
int row_at_local_y(const CodeEditor& editor, float local_y);
void select_all_rows(alg_widget self, CodeEditor& editor);
bool select_block_or_sub_at(alg_widget self, CodeEditor& editor, int row);
int hit_slot_or_heading(const CodeEditor& editor, float local_y, bool& out_on_heading);
void dismiss_hover(alg_widget self, CodeEditor& editor);
bool code_editor_hit_test_local(alg_widget self, CodeEditor& editor, const alg_rect& body,
                                float local_x, float local_y, algui_code_hover_info& out);
void clear_ctrl_link_hover(alg_widget self, CodeEditor& editor);
void update_ctrl_link_hover(alg_widget self, CodeEditor& editor, const alg_rect& body,
                            float local_x, float local_y, bool ctrl_only);
void arm_hover_at(alg_widget self, CodeEditor& editor, const alg_rect& body, float local_x, float local_y);
void resolve_attr_host_cell(CodeEditor& editor, const alg_rect& body, int row, int col,
                            int& anchor_row, int& anchor_col, alg_rect& anchor_rect);
bool measure_grapheme_xs(alg_widget self, std::string_view text,
                         std::vector<size_t>& out_breaks, std::vector<float>& out_xs);

// --- code_editor_param_table.cpp ---
bool validate_param_meta(algui_code_param_meta& meta);
std::string format_param_type_flags(const ParamMetaEntry& m);
bool parse_statement_call(std::string_view stmt, ParsedCall& out, bool top_level_stmt = true);
bool rewrite_statement_json_key_path(std::string_view expr, const ParamPath& path, size_t pos,
                                     std::string_view new_key, std::string& out_expr);
bool rewrite_statement_call_arg(std::string_view stmt, int param_index, std::string_view new_value,
                                std::string& out_stmt, bool trim_trailing_empty = true,
                                bool top_level_stmt = true);
bool rewrite_statement_call_arg_path(std::string_view expr, const ParamPath& path, size_t pos,
                                     std::string_view new_value, std::string& out_expr,
                                     bool trim_trailing_empty = true);
bool append_statement_call_arg_path(std::string_view expr, const ParamPath& table_path, size_t pos,
                                    int min_slots, std::string& out_expr);
bool remove_statement_call_arg_path(std::string_view expr, const ParamPath& full_path, size_t pos,
                                    std::string& out_expr);
bool is_param_root_expanded(const CodeEditor& editor, int row);
bool is_param_path_expanded(const CodeEditor& editor, int row, const ParamPath& path);
bool can_expand_call_expr(alg_widget self, const CodeEditor& editor, int row,
                          std::string_view expr, bool allow_zero_arg_flow_kw = false,
                          bool top_level_stmt = true);
bool can_expand_call_live(alg_widget self, const CodeEditor& editor, int row);
bool can_expand_call(const CodeEditor& editor, int row);
ExpandedParamTable* find_param_table_node(ExpandedParamTable& root, const ParamPath& table_path);
const ExpandedParamTable* find_param_table_node(const ExpandedParamTable& root, const ParamPath& table_path);
bool find_param_table_and_index(ExpandedParamTable& root, const ParamPath& full_path,
                                ExpandedParamTable*& out_tbl, int& out_idx);
bool find_param_table_and_index(const ExpandedParamTable& root, const ParamPath& full_path,
                                const ExpandedParamTable*& out_tbl, int& out_idx);
int32_t count_param_table_visible_rows(const ExpandedParamTable& tbl);
void collect_visible_param_paths(const ExpandedParamTable& tbl, std::vector<ParamPath>& out);
void collect_valid_expanded_paths(const ExpandedParamTable& tbl, std::set<ParamPath>& valid);
bool resolve_param_table(alg_widget self, const CodeEditor& editor, int row, ExpandedParamTable& out,
                         float left_x = 0.0f, float top_y = 0.0f);
float param_gutter_strip_x(const CodeEditor& editor, const alg_rect& body);
float param_gutter_strip_w(const CodeEditor& editor);
int param_toggle_caret_row(const CodeEditor& editor);
bool is_param_toggle_visible(const CodeEditor& editor, int row);
bool param_toggle_rect_of(CodeEditor& editor, const alg_rect& body, int row, alg_rect& out_rect);
float param_table_card_width(const ExpandedParamTable& tbl);
alg_rect param_table_rect_of(const CodeEditor& editor, const alg_rect& body, const ExpandedParamTable& tbl);
float param_row_offset_of(const ExpandedParamTable& tbl, int param_index);
alg_rect param_child_toggle_rect(const CodeEditor& editor, const alg_rect& body,
                                 const ExpandedParamTable& tbl, int param_index);
alg_rect param_key_cell_rect(const CodeEditor& editor, const alg_rect& body,
                             const ExpandedParamTable& tbl, int param_index);
alg_rect param_value_cell_rect(const CodeEditor& editor, const alg_rect& body,
                               const ExpandedParamTable& tbl, int param_index);
ParamHitResult hit_test_param_table(const CodeEditor& editor, const alg_rect& body,
                                    const ExpandedParamTable& tbl, float px, float py);
bool hit_test_param_hover_node(const CodeEditor& editor, const alg_rect& body,
                               const ExpandedParamTable& tbl, float px, float py,
                               std::string& out_callee, int& out_param_idx,
                               int& out_param_col, alg_rect& out_rect);
void finish_param_edit(alg_widget self, CodeEditor& editor, bool commit, bool focus, bool notify = true);
int32_t parameter_key(alg_widget owner, CodeEditor* code, int32_t key, int32_t key_code,
                      int32_t shift, int32_t ctrl, int32_t alt);
bool set_param_path_expanded_impl(alg_widget self, CodeEditor& editor, int row,
                                  const ParamPath& path, bool expanded);
bool toggle_param_path_expand_impl(alg_widget self, CodeEditor& editor, int row, const ParamPath& path);
bool begin_param_edit_path(alg_widget self, CodeEditor& editor, int row, const ParamPath& path,
                           float local_x, bool edit_key = false);
bool select_param_label_path(alg_widget self, CodeEditor& editor, int row, const ParamPath& path);
bool begin_param_edit(alg_widget self, CodeEditor& editor, int row, int param_index, float local_x);
bool expand_all_param_paths_recursive(alg_widget self, CodeEditor& editor, int row);
void paint_param_toggle_box(alg_canvas* canvas, const alg_rect& tr, bool expanded, bool hovered,
                            bool dark, bool classic_simple = false);
void paint_param_simple_gutter_toggles(CodeEditor& editor, alg_canvas* canvas,
                                       const alg_rect& body, int row,
                                       const ExpandedParamTable& tbl,
                                       const ResolvedEditorTheme& theme);
void paint_param_table(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                       const alg_rect& body, int row, const alg_rect& parent_bounds,
                       const ResolvedEditorTheme& theme);
void paint_inline_argument_names(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                                 const alg_rect& body, int row, const alg_rect& bounds,
                                 const ResolvedEditorTheme& theme);

// --- code_editor_paint.cpp ---
void flow_segment(alg_canvas* canvas, const alg_rect& clip, float x0, float y0, float x1,
                  float y1, alg_color color, bool dashed, bool arrow, bool pixel_mask);
void paint_syntax_line(alg_widget self, const CodeEditor& editor, alg_canvas* canvas,
                       const ResolvedEditorTheme& theme,
                       int row, Declaration kind, int col, std::string_view text_sv,
                       const alg_rect& clip, const std::vector<Span>& extra_spans,
                       float scroll_x, int32_t sel_lo_c, int32_t sel_hi_c, alg_color sel_bg);
void paint_live_input_overlay(alg_widget self, const CodeEditor& editor, alg_canvas* canvas,
                              const ResolvedEditorTheme& theme,
                              int row, Declaration kind, int col, float pad, alg_color sel_bg);
void paint_code_editor(alg_widget self, CodeEditor& editor, alg_canvas* canvas,
                       const alg_rect& body, bool vertical, bool horizontal,
                       const alg_rect& vbar, const alg_rect& hbar);

// --- code_editor_edit.cpp ---
bool run_before_commit(alg_widget self, CodeEditor& editor, int row, int col, std::string& value);
void notify_source_preview(alg_widget self, const CodeEditor& editor, int32_t error_line = 0);
bool commit_rewritten_statement(alg_widget self, CodeEditor& editor, int row,
                                std::string_view rewritten, bool format_stmt,
                                bool notify_change, bool notify_preview);
alg_rect clip_input_rect_x(const CodeEditor& editor, const alg_rect& body, const alg_rect& target);
void sync_live_edit_layout(alg_widget self, CodeEditor& editor, bool keep_caret = false);
void sync_param_draft_preview(alg_widget self, CodeEditor& editor, std::string_view draft, bool relayout_and_draft);
inline bool is_auto_close_delim_prefix(std::string_view sv, size_t& out_len) noexcept {
    if (sv.empty()) return false;
    if (sv[0] == ')' || sv[0] == ']') { out_len = 1; return true; }
    if (sv.starts_with("）") || sv.starts_with("】") || sv.starts_with("］")) { out_len = 3; return true; }
    return false;
}

inline bool is_auto_close_delim_suffix(std::string_view sv) noexcept {
    return sv.ends_with(")") || sv.ends_with("]") ||
           sv.ends_with("）") || sv.ends_with("】") || sv.ends_with("］");
}

inline bool is_auto_close_tail_at(std::string_view full, size_t caret_pos) noexcept {
    if (caret_pos == 0 || caret_pos >= full.size()) return false;
    const std::string_view tail = full.substr(caret_pos);
    if (!is_auto_close_delim_suffix(tail)) return false;
    size_t dlen = 0;
    const bool tail_starts_delim = is_auto_close_delim_prefix(tail, dlen);
    const bool tail_starts_comma = tail.starts_with(",") || tail.starts_with("，");
    if (!tail_starts_delim && !tail_starts_comma) return false;
    if (tail_starts_delim && dlen == tail.size()) return true;
    std::string_view left = full.substr(0, caret_pos);
    while (!left.empty() && (left.back() == ' ' || left.back() == '\t')) left.remove_suffix(1);
    return left.ends_with("(") || left.ends_with("[") || left.ends_with(",") ||
           left.ends_with("（") || left.ends_with("【") || left.ends_with("［") || left.ends_with("，");
}

void place_caret_in_empty_parens(CodeEditor& editor);
int find_enclosing_sub_row(const CodeEditor& editor, int cur_row);
int find_decl_cluster_end(const CodeEditor& editor, int row, Declaration kind);
void toggle_row_flag(alg_widget self, CodeEditor& editor, int row, uint32_t flag_bit);
void finish(alg_widget self, CodeEditor& editor, bool commit, bool focus,
            bool accept_condition = false, bool notify = true);
void sync_input(alg_widget self, CodeEditor& editor, const alg_rect& body);
void focus_flag_cell(alg_widget self, CodeEditor& editor, int row, int col, int sub);
void focus_cell(alg_widget self, CodeEditor& editor, int target_row, int target_col,
                bool start_edit, float caret_x = 1e6f, bool select_all = false,
                bool focus_widget = true);
void step_tab_cell(alg_widget self, CodeEditor& editor, int cur_row, int cur_col,
                   bool backward, bool start_edit);
bool toggle_flag_cell(alg_widget self, CodeEditor& editor, int row, int col, int flag_sub);
void notify_caret_change(alg_widget self, CodeEditor& editor);
int32_t normalize_key_code(int32_t kc);
void arm_ctrl_char_suppression(CodeEditor& editor, int32_t norm_kc, int32_t ctrl, int32_t alt);
bool consume_suppressed_ctrl_char(CodeEditor& editor, const char* text_utf8, int32_t ctrl, int32_t alt);
std::string filter_cell_insert_text(alg_widget input, Declaration kind, int col,
                                    std::string_view raw, bool& out_rejected_all);
bool handle_column_text_input(alg_widget self, CodeEditor& editor, std::string_view text_utf8);
bool ensure_input_widget(alg_widget self, CodeEditor& editor, const alg_rect& bounds);
bool begin(alg_widget self, CodeEditor& editor, const alg_rect& bounds, int row, int col, float x);
void select_easy_word_in_input(alg_widget self, CodeEditor& editor, float local_x);
void install_source(alg_widget widget, CodeEditor* editor, SourceDocument& parsed);
size_t source_line_index_of(const CodeEditor& editor, int row);
bool line_byte_bounds(std::string_view source, bool bom, size_t line_idx,
                      size_t& out_start, size_t& out_content_end, size_t& out_eol_end);
std::string detect_source_eol(std::string_view source);
bool is_deletable_declaration(Declaration k);
bool is_plain_statement_line(const CodeEditor& editor, size_t line_idx);
std::vector<size_t> edit_grapheme_offsets(std::string_view text);
void set_edit_caret_byte(alg_widget input, size_t byte_offset);
bool apply_rebuilt_source(alg_widget self, CodeEditor& editor, const std::string& new_source,
                          int target_row, int target_col, int32_t target_caret_byte,
                          bool select_all_cell, bool start_edit,
                          size_t anchor_line_idx, int line_delta,
                          bool focus_widget = true);
bool is_synthetic_blank_landing(const CodeEditor& editor, int row) noexcept;
bool materialize_blank_landing(alg_widget self, CodeEditor& editor, int row, bool start_edit);
bool backspace_source_cell(alg_widget self, CodeEditor& editor);
bool delete_source_cell(alg_widget self, CodeEditor& editor);
size_t source_line_end_index_of(const CodeEditor& editor, int row);
int decl_block_end_row(const CodeEditor& editor, int row);
int find_dll_header_end(const CodeEditor& editor, int row);
std::string unique_decl_name(const CodeEditor& editor, const std::string& base);
bool insert_declaration_after_row(alg_widget self, CodeEditor& editor, int after_row,
                                  Declaration kind, int target_col = 0);
bool insert_declaration_before_row(alg_widget self, CodeEditor& editor, int before_row, Declaration kind);
bool insert_after_declaration_row_on_enter(alg_widget self, CodeEditor& editor, int row, int col);
bool enter_source_declaration(alg_widget self, CodeEditor& editor);
bool insert_local_variable_in_current_sub(alg_widget self, CodeEditor& editor);
bool insert_param_in_current_sub(alg_widget self, CodeEditor& editor);
bool insert_before_current_row(alg_widget self, CodeEditor& editor);
bool insert_blank_row_below(alg_widget self, CodeEditor& editor);
bool duplicate_current_row(alg_widget self, CodeEditor& editor, bool keep_edit);
bool fold_or_unfold_enclosing(alg_widget self, CodeEditor& editor, bool want_fold);
bool jump_adjacent_sub(alg_widget self, CodeEditor& editor, int dir, bool keep_edit);
bool apply_comment_rows(alg_widget self, CodeEditor& editor, int lo, int hi, CommentOp op, bool keep_edit);
bool handle_auto_pair(alg_widget self, CodeEditor& editor, std::string_view text_utf8);
void edit_inserted_row(alg_widget self, CodeEditor& editor, int target);
int32_t apply_history_step(alg_widget widget, CodeEditor* editor,
                           std::vector<std::string>& from_stack,
                           std::vector<std::string>& to_stack);
bool format_current_statement_line(alg_widget self, CodeEditor& editor);
bool jump_bookmark_dir(alg_widget self, CodeEditor& editor, int dir);

// --- code_editor_flow_ops.cpp ---
bool insert_condition(alg_widget self, CodeEditor& editor, int row, std::string_view text);
const SourceBlock* source_marker(const CodeEditor& editor, std::string_view text, SourceRole& role);
const SourceBlock* find_source_block(const CodeEditor& editor, std::string_view text);
const SourceBlock* find_source_block_at_row(const CodeEditor& editor, int row);
std::string child_indent(const std::vector<SourceLine>& lines, size_t index, std::string_view indent);
std::vector<std::string> split_source_lines_indexed(const std::string& source, bool bom);
std::string join_source_lines_with_eol(const std::vector<std::string>& lines, bool bom,
                                       std::string_view eol, bool trailing_eol);
bool enter_source_statement(alg_widget self, CodeEditor& editor);
bool delete_selected_ranges(alg_widget self, CodeEditor& editor, const std::vector<RowRange>& ranges);
bool delete_selected_rows(alg_widget self, CodeEditor& editor, int lo, int hi);
bool delete_or_replace_flow_directive_row(alg_widget self, CodeEditor& editor, int row,
                                          std::string_view plain_replacement,
                                          bool focus_widget, bool start_edit,
                                          int target_row_offset = 0);
std::string extract_flow_parens_inner(std::string_view line);
bool convert_flow_block_from_edit(alg_widget self, CodeEditor& editor, int row,
                                  std::string_view raw_text,
                                  bool focus_widget, bool start_edit,
                                  bool enter_after = false);
bool expand_plain_row_to_flow_block(alg_widget self, CodeEditor& editor, int row,
                                    std::string_view raw_text, bool focus_widget);
const WrapBlockSpec* wrap_block_spec_for(int32_t kind) noexcept;
const Flow* find_innermost_enclosing_flow(const CodeEditor& editor, int row, bool switch_only) noexcept;
bool locate_flow_source_span(const CodeEditor& editor, const Flow& f,
                             size_t& out_open, size_t& out_fallback, size_t& out_close);
bool wrap_lines_in_block(alg_widget self, CodeEditor& editor, int32_t wrap_kind);
bool convert_enclosing_block(alg_widget self, CodeEditor& editor, int32_t wrap_kind);
bool insert_switch_branch_at_cur(alg_widget self, CodeEditor& editor);

// --- code_editor_clipboard.cpp ---
bool is_decl_source_line(std::string_view text);
bool handle_editor_paste(alg_widget self, CodeEditor& editor, bool edit_mode);
bool expand_row_range_to_source_lines(const CodeEditor& editor, int lo, int hi, bool for_delete,
                                      int& out_lo_row, int& out_hi_row,
                                      size_t& out_first_idx, size_t& out_last_idx);
std::vector<std::pair<size_t, size_t>> collect_merged_selection_line_spans(
    const CodeEditor& editor, const std::vector<RowRange>& ranges, bool for_delete,
    bool require_all = false, int* out_first_lo_row = nullptr);
std::vector<std::string> strip_common_indent(const std::vector<std::string>& raw_lines);
bool copy_selection_to_clipboard(alg_widget self, const CodeEditor& editor);
bool replace_row_selection_with_text(alg_widget self, CodeEditor& editor, const char* text_utf8);
bool paste_multiline_source(alg_widget self, CodeEditor& editor, std::string_view clip_utf8);
bool copy_selection_action(alg_widget self, CodeEditor& editor, bool edit_mode);
bool cut_selection_action(alg_widget self, CodeEditor& editor, bool edit_mode, bool fallback_first_row);
bool delete_selection_action(alg_widget self, CodeEditor& editor, bool whole_row_only);

// --- code_editor_input.cpp / code_editor_ctl.cpp ---
bool handle_editor_ctrl_text(alg_widget self, CodeEditor& editor, const char* text_utf8,
                             int32_t shift, int32_t ctrl, int32_t alt, bool edit_mode);
int32_t handle_code_editor_key_down(alg_widget self, CodeEditor& editor,
                                    const alg_widget_event_info* info, const alg_rect& body);
int32_t handle_code_editor_text_input(alg_widget self, CodeEditor& editor,
                                      const alg_widget_event_info* info);
bool handle_editor_shortcuts(alg_widget self, CodeEditor& editor, int32_t key, int32_t raw_key_code,
                             int32_t shift, int32_t ctrl, int32_t alt, bool edit_mode);
void ALG_CALL input_changed(alg_widget input, void* user);
void ALG_CALL input_caret_changed(alg_widget input, void* user);
int32_t input_drag(alg_widget input, int32_t phase, float x, float y,
                   int32_t shift, int32_t ctrl, void* user);
int32_t input_filter(alg_widget input, const char* text_utf8,
                     int32_t shift, int32_t ctrl, int32_t alt, void* user);
int32_t input_key(alg_widget input, int32_t key, int32_t key_code,
                  int32_t shift, int32_t ctrl, int32_t alt, void* user);
void ALG_CALL input_focus(alg_widget input, int32_t focused, void* user);
int32_t ALG_CALL input_context_menu(alg_widget input, float wx, float wy, void* user);
void update_active_drag(alg_widget self, CodeEditor& editor, const alg_rect& body,
                        float local_x, float local_y);
int32_t dispatch_code_context_menu(alg_widget self, CodeEditor& editor, const alg_rect& body,
                                   float local_x, float local_y, bool keyboard);

} // namespace algui::code_editor
