// 富文本框控件的内部状态结构、常量、轻量内联辅助与跨编译单元声明。
#pragma once

#include <algui/algui.h>
#include <algui/algui_extras.h>

#include "rich_text_ctl.h"
#include "rich_text_engine.h"
#include "rich_text_layout.h"
#include "../shared/utf8.h"
#include "../shared/viewport.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace algui::rich_text {

using algrich::RichDoc;
using algrich::RichFormat;
using algrich::RichFormatPatch;
using algrich::RichLayout;
using algrich::RichParaFormatPatch;

// 容量与默认值

// 单个文档的 UTF-8 字节上限。
inline constexpr int32_t kRichTextCap = 1 * 1024 * 1024;

// 撤销历史容量。
inline constexpr int32_t kRichUndoCap = 100;
inline constexpr uint32_t kRichMagic = 0x52545854u;   // 'RTXT'

inline constexpr alg_color kRichBg[ALG_STATE_COUNT] = {
    {255, 255, 255, 255}, {255, 255, 255, 255}, {255, 255, 255, 255},
    {255, 255, 255, 255}, {246, 247, 249, 255}, {255, 255, 255, 255}};
inline constexpr alg_color kRichBorder[ALG_STATE_COUNT] = {
    {214, 219, 227, 255}, {214, 219, 227, 255}, {150, 170, 210, 255},
    {176, 184, 198, 255}, {224, 228, 235, 255}, {150, 170, 210, 255}};
inline constexpr alg_color kRichFg[ALG_STATE_COUNT] = {
    {23, 26, 33, 255}, {23, 26, 33, 255}, {23, 26, 33, 255},
    {23, 26, 33, 255}, {150, 158, 172, 255}, {23, 26, 33, 255}};
inline constexpr alg_color kRichSelBg{64, 112, 200, 90};
inline constexpr alg_color kRichSelBgBlur{200, 205, 214, 70};
inline constexpr alg_color kRichCaret{23, 26, 33, 255};

// 状态结构

enum class RichEditKind { Text, CharacterFormat, ParagraphFormat };
enum class RichFlagKind { Bold, Italic, Underline };

struct RichFmtSpan {
    int32_t start;
    int32_t end;
    RichFormat format;
};

struct RichParaSpan {
    int32_t start;
    algrich::RichParaFormat format;
};

struct RichUndoEntry {
    RichEditKind kind;
    int32_t at;
    int32_t length;
    int32_t anchor;
    int32_t caret;
    std::string text{};
    std::vector<RichFmtSpan> char_formats{};
    std::vector<RichParaSpan> para_formats{};
    std::vector<algrich::RichImageRun> images{};
};

struct RichCachedImage {
    RichCachedImage(alg_engine engine, std::shared_ptr<const algrich::RichImage> source)
        : image(std::move(source)),
          handle(alg_image_load_memory(engine, image->bytes.data(), image->bytes.size())) {}
    ~RichCachedImage() {
        if (handle) alg_image_destroy(handle);
    }
    RichCachedImage(const RichCachedImage&) = delete;
    RichCachedImage& operator=(const RichCachedImage&) = delete;

    std::shared_ptr<const algrich::RichImage> image;
    alg_image handle;
};

using RichImageCache = std::unordered_map<const algrich::RichImage*, RichCachedImage>;

struct RichTextState {
    uint32_t magic = 0;            ///< 必须第一个字段

    RichDoc    doc{};              ///< 文档模型
    RichLayout layout{};
    RichImageCache images;
    algui::extras::Viewport viewport{};
    bool reveal_caret = true;      ///< 显示几何

    // 选择状态。
    int32_t caret = 0;
    int32_t anchor = 0;
    std::optional<RichFormat> insertion_format;
    int32_t insertion_pos = 0;
    bool group_typing = false;
    // 插入符在软折行边界处的归属。
    int32_t caret_affinity = 0;
    // 垂直移动时保留目标列。
    float   goal_x = -1.0f;
    int32_t goal_caret = -1;

    int32_t focused = 0;
    int32_t dragging = 0;
    float caret_phase_ms = 0.0f;

    // 输入法组字状态。
    std::string ime_preedit{};
    /// 组字串内的光标字节偏移。
    int32_t ime_caret = 0;
    int32_t ime_flags = 0;

    // 与内核纯文本同步状态
    uint64_t    seen_revision = ~0ull;
    std::string seen_text{};

    // 基础排版（逐 run 画字时要临时改字体，画完恢复）
    uint32_t base_style_rev = ~0u;
    float    base_size = 0.0f;
    int32_t  base_weight = 400;
    int32_t  base_italic = 0;
    std::string base_family{};

    // 撤销（动态栈：避免每个 RichText 静态占用大块内存）
    std::vector<RichUndoEntry> undo;
    std::vector<RichUndoEntry> redo;

    int32_t readonly = 0;
};
static_assert(sizeof(RichTextState) < 2048, "RichTextState must not embed multi-MB static buffers");

struct RichPreeditGeometry {
    int32_t line = -1;
    float width = 0.0f;
    float caret_advance = 0.0f;
};

// ---------------------------------------------------------------- 内联轻量辅助

inline RichTextState* rich_state(alg_widget widget) {
    auto* raw = static_cast<RichTextState*>(alg_widget_user_data(widget));
    if (raw == nullptr || raw->magic != kRichMagic) return nullptr;
    return raw;
}

inline int32_t rich_sel_min(const RichTextState* s) {
    return s->caret < s->anchor ? s->caret : s->anchor;
}

inline int32_t rich_sel_max(const RichTextState* s) {
    return s->caret > s->anchor ? s->caret : s->anchor;
}

inline bool rich_has_sel(const RichTextState* s) {
    return s->caret != s->anchor;
}

inline int32_t rich_clamp(const RichTextState* s, int32_t pos) {
    if (pos <= 0) return 0;
    const int32_t n = s->doc.size();
    if (pos >= n) return n;
    return static_cast<int32_t>(clamp_caret(s->doc.text(), static_cast<size_t>(pos)));
}

/// 把一对端点规范化成合法、有序、落在字符簇边界上的区间。
inline void rich_range(const RichTextState* s, int32_t from, int32_t to, int32_t* out_a,
                       int32_t* out_b) {
    int32_t a = from;
    int32_t b = to;
    if (a > b) std::swap(a, b);
    a = rich_clamp(s, a);
    b = rich_clamp(s, b);
    *out_a = a;
    *out_b = b;
}

inline void rich_clear_preedit(RichTextState* state) {
    state->ime_preedit.clear();
    state->ime_caret = 0;
    state->ime_flags = 0;
}

inline const RichFormat& rich_insertion_format(const RichTextState* s, int32_t pos) {
    if (s->insertion_format && s->insertion_pos == pos) return *s->insertion_format;
    return s->doc.format_at(pos > 0 ? pos - 1 : 0);
}

inline float rich_line_x(const RichTextState* state, const algrich::RichLine& line, int32_t pos) {
    return pos >= line.end ? line.width : state->layout.x_at(pos);
}

// 插入前检查文档容量。
inline bool rich_can_insert(const RichTextState* s, int32_t added, int32_t removed) {
    return static_cast<int64_t>(s->doc.size()) - removed + added <= kRichTextCap;
}

// ---------------------------------------------------------------- 布局、几何与绘制（rich_text_ctl_paint.cpp）

alg_rect rich_inner_rect(alg_widget widget);
void rich_capture_base_font(alg_widget widget, RichTextState* state);
void rich_apply_format(alg_widget widget, RichTextState* state, const RichFormat& f);
void rich_restore_base_font(alg_widget widget, RichTextState* state);
alg_color rich_effective_fg(alg_widget widget, const RichFormat& f, int32_t slot);
void rich_ensure_layout(alg_widget widget, RichTextState* state);
float rich_line_align_dx(const RichTextState* state, int32_t line_index, float avail_w);
int32_t rich_caret_line(const RichTextState* state);
float rich_blink_ms(alg_widget widget);
void rich_reset_caret_blink(alg_widget widget, RichTextState* state);
void rich_sync_viewport(alg_widget widget, RichTextState* state, const alg_rect& inner);
alg_rect rich_caret_geometry(const RichTextState* state, const alg_rect& inner);
int32_t rich_pos_at(alg_widget widget, RichTextState* state, float lx, float ly);
int32_t rich_line_home(const RichTextState* s, int32_t pos);
int32_t rich_line_end(const RichTextState* s, int32_t pos);
int32_t rich_paint(alg_widget widget, RichTextState* state, alg_canvas* canvas);

// ---------------------------------------------------------------- 文档同步、编辑、历史、导航与事件（rich_text_ctl_edit.cpp）

bool rich_url_starts_at(std::string_view t, size_t i, size_t* len);
bool rich_url_at(std::string_view t, int32_t pos, int32_t* start, int32_t* end);
void rich_reset_document(RichTextState* state, std::string_view text, bool reset_format);
bool rich_settle(alg_widget widget, RichTextState* state);
void rich_publish(alg_widget widget, RichTextState* state);
void rich_move_selection(RichTextState* s, int32_t anchor, int32_t caret);
void rich_set_selection(RichTextState* s, int32_t cp_min, int32_t cp_most);
RichUndoEntry rich_capture_edit(const RichTextState* s, RichEditKind kind, int32_t from, int32_t to);
void rich_record_edit(RichTextState* s, RichUndoEntry entry);
RichFormatPatch rich_patch_from_format(const RichFormat& f);
int32_t rich_replay_edit(alg_widget widget, RichTextState* state,
                         std::vector<RichUndoEntry>& source, std::vector<RichUndoEntry>& target);
int32_t rich_apply_replace(alg_widget widget, RichTextState* state, int32_t from, int32_t to,
                           std::string_view text, bool typing = false,
                           const RichDoc* fragment = nullptr);
void rich_insert_text(alg_widget widget, RichTextState* state, std::string_view text,
                      bool typing = false);
void rich_backspace(alg_widget widget, RichTextState* state, bool by_word, bool typing = false);
void rich_delete_forward(alg_widget widget, RichTextState* state, bool by_word);
void rich_insert_para(alg_widget widget, RichTextState* state);
bool rich_format_range(alg_widget widget, RichTextState* state, int32_t from, int32_t to,
                       const RichFormatPatch& patch);
int32_t ALG_CALL rich_text_proc(alg_widget self, int32_t event,
                                const alg_widget_event_info* info, void* user);

} // namespace algui::rich_text
