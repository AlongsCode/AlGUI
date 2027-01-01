#pragma once

#include <algui/algui.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../shared/utf8.h"   // clamp_caret / cluster_next / prev_codepoint

namespace algrich {

// 未设置的属性继承控件默认值。
constexpr int32_t kFormatInherit = -1;

// 字符格式。
struct RichFormat {
    float   font_size = static_cast<float>(kFormatInherit);
    /// 字体族（UTF-8；空 = 用控件默认）。
    std::string font_family{};
    int32_t bold = kFormatInherit;       ///< 0/1/kFormatInherit
    int32_t italic = kFormatInherit;     ///< 0/1/kFormatInherit
    int32_t underline = kFormatInherit;  ///< 0/1/kFormatInherit
    int32_t strike = kFormatInherit;     ///< 删除线
    /// 前景色。a == 0 = 继承控件默认（alg_color 的 alpha 就是"设过没有"的哨兵，
    /// 因为真实文字色不可能是全透明）。
    alg_color fg{0, 0, 0, 0};

    // 用于判断相邻格式段是否可以合并。
    bool same_visual(const RichFormat& o) const noexcept {
        // 比较时先将继承属性解析为实际值。
        return font_size == o.font_size && font_family == o.font_family && bold == o.bold &&
               italic == o.italic && underline == o.underline && strike == o.strike &&
               fg.r == o.fg.r && fg.g == o.fg.g && fg.b == o.fg.b && fg.a == o.fg.a;
    }
    bool operator==(const RichFormat& o) const noexcept { return same_visual(o); }
    bool operator!=(const RichFormat& o) const noexcept { return !same_visual(o); }

    /// 继承档折成的实际值（给"要不要重画"这类视觉判断用；判等不用它）。
    float eff_size() const noexcept {
        return font_size == static_cast<float>(kFormatInherit) ? 0.0f : font_size;
    }
    static int32_t eff_flag(int32_t v) noexcept { return v == kFormatInherit ? 0 : v; }
};

// 格式补丁只修改显式指定的字段。
struct RichFormatPatch {
    bool      has_font_size = false;
    float     font_size = 0.0f;
    bool      has_font_family = false;
    std::string font_family{};
    bool      has_bold = false;
    int32_t   bold = 0;
    bool      has_italic = false;
    int32_t   italic = 0;
    bool      has_underline = false;
    int32_t   underline = 0;
    bool      has_strike = false;
    int32_t   strike = 0;
    bool      has_fg = false;
    alg_color fg{0, 0, 0, 0};

    // 擦除掩码标记需要恢复为默认值的字段。
    bool      remove_font_size = false;
    bool      remove_font_family = false;
    bool      remove_bold = false;
    bool      remove_italic = false;
    bool      remove_underline = false;
    bool      remove_strike = false;
    bool      remove_fg = false;

    void apply_to(RichFormat& f) const {
        if (has_font_size) f.font_size = font_size;
        if (has_font_family) f.font_family = font_family;
        // 负值表示继承，仅正值表示开启。
        if (has_bold) f.bold = bold > 0 ? 1 : kFormatInherit;
        if (has_italic) f.italic = italic > 0 ? 1 : kFormatInherit;
        if (has_underline) f.underline = underline > 0 ? 1 : kFormatInherit;
        if (has_strike) f.strike = strike > 0 ? 1 : kFormatInherit;
        if (has_fg) f.fg = fg;
        // 擦除走独立的位（见上面为什么必须独立）
        if (remove_font_size) f.font_size = static_cast<float>(kFormatInherit);
        if (remove_font_family) f.font_family.clear();
        if (remove_bold) f.bold = kFormatInherit;
        if (remove_italic) f.italic = kFormatInherit;
        if (remove_underline) f.underline = kFormatInherit;
        if (remove_strike) f.strike = kFormatInherit;
        if (remove_fg) f.fg = alg_color{0, 0, 0, 0};
    }
    /// 空补丁无需拆分格式段。
    bool empty() const noexcept {
        return !has_font_size && !has_font_family && !has_bold && !has_italic &&
               !has_underline && !has_strike && !has_fg && !remove_font_size &&
               !remove_font_family && !remove_bold && !remove_italic && !remove_underline &&
               !remove_strike && !remove_fg;
    }
};

enum class RichAlign : int32_t { Left = 0, Center = 1, Right = 2, Justify = 3 };

// 段落格式包含对齐方式和左右缩进。
struct RichParaFormat {
    RichAlign align = RichAlign::Left;
    float     indent_left = 0.0f;    ///< 像素
    float     indent_right = 0.0f;   ///< 像素

    bool operator==(const RichParaFormat& o) const noexcept {
        return align == o.align && indent_left == o.indent_left &&
               indent_right == o.indent_right;
    }
    bool operator!=(const RichParaFormat& o) const noexcept { return !(*this == o); }
};

/// 段落格式的增量修改。
struct RichParaFormatPatch {
    bool       has_align = false;
    RichAlign  align = RichAlign::Left;
    bool       has_indent_left = false;
    float      indent_left = 0.0f;
    bool       has_indent_right = false;
    float      indent_right = 0.0f;

    void apply_to(RichParaFormat& f) const {
        if (has_align) f.align = align;
        if (has_indent_left) f.indent_left = indent_left;
        if (has_indent_right) f.indent_right = indent_right;
    }
    bool empty() const noexcept {
        return !has_align && !has_indent_left && !has_indent_right;
    }
};

// 连续使用相同格式的字符区间。
struct RichFormatRun {
    int32_t start = 0;       ///< 起始字节偏移（含）
    int32_t format = 0;      ///< 格式池下标
};

// 段落范围及格式。
struct RichParaRun {
    int32_t start = 0;       ///< 段落起始字节偏移（含）
    int32_t format = 0;      ///< 段落格式池下标
};

inline constexpr std::string_view kInlineObject = "\xef\xbf\xbc";

struct RichImage {
    std::string bytes;
    float width = 0.0f;
    float height = 0.0f;
    bool jpeg = false;
};

struct RichImageRun {
    int32_t start;
    std::shared_ptr<const RichImage> image;
};

// Accept PNG and JPEG within the editor's decoded-image and clipboard limits.
std::shared_ptr<const RichImage> make_rich_image(std::string encoded, float width, float height);

// 文档分别存储文本、格式段和格式池。排版与序列化使用同一份文档数据。
class RichDoc {
public:
    // 构造时为字符和段落分别建立默认格式与起始段，空文档也需要这四个条目。
    RichDoc();

    // 文本或格式变化时递增版本，供布局缓存检测更新。
    uint32_t revision = 0;

    // 文本
    const std::string& text() const noexcept { return text_; }
    int32_t size() const noexcept { return static_cast<int32_t>(text_.size()); }
    bool empty() const noexcept { return text_.empty(); }

    // 整体替换后重置为默认格式。
    bool assign(std::string_view utf8, bool reset_format = false);

    // 插入位置对齐到字符簇边界。
    int32_t insert(int32_t pos, std::string_view utf8);

    /// 删除 [from, to)。返回实际删掉的字节数（0 = 空区间）。
    /// 删除范围外的字符保留原格式。
    int32_t erase(int32_t from, int32_t to);
    // 替换区间只更新一次修订号。返回插入的字节数。
    int32_t replace(int32_t from, int32_t to, std::string_view utf8);

    /// 已验证的 UTF-8 字节区间。撤销时可精确移除刚插入的组合字符。
    int32_t replace_bytes(int32_t from, int32_t to, std::string_view utf8,
                          const RichFormat* insertion_format = nullptr);
    const std::vector<RichImageRun>& images() const noexcept { return images_; }
    void set_inline_image(int32_t pos, std::shared_ptr<const RichImage> image);

    const RichFormat& format_at(int32_t pos) const;

    // 对半开区间应用格式补丁。
    bool set_format(int32_t from, int32_t to, const RichFormatPatch& patch);
    bool set_format_bytes(int32_t from, int32_t to, const RichFormatPatch& patch);

    /// 整篇的默认字符格式（新插入字符在"没有可继承的 run"时用它）。
    /// 控件在 ALG_WE_INIT / 样式变化时把它设成"控件当前的字体"。
    const RichFormat& default_format() const noexcept { return formats_[0]; }
    void set_default_format(const RichFormatPatch& patch);

    /// 位置 pos 处的格式池下标（公开给需要判"两处格式是否相同"的调用方，
    /// 例如"格式刷"与测试；比较下标比比较结构快，且语义完全一样）。
    int32_t format_index_at(int32_t pos) const;

    /// 文档已使用的格式池，只读。
    const std::vector<RichFormat>& formats() const noexcept { return formats_; }

    // run 枚举（绘制/序列化要按 run 分段走）
    int32_t run_count() const noexcept { return static_cast<int32_t>(runs_.size()); }
    /// run 的范围 [start, end)；越界时返回空区间（不是崩溃、也不是最后一个）。
    void run_range(int32_t index, int32_t* start, int32_t* end) const;
    const RichFormat& run_format(int32_t index) const;

    void para_range_at(int32_t pos, int32_t* start, int32_t* end) const;
    /// 位置 pos 所在段落的格式。
    const RichParaFormat& para_format_at(int32_t pos) const;
    int32_t para_count() const noexcept { return static_cast<int32_t>(para_runs_.size()); }
    int32_t para_start(int32_t index) const { return para_runs_[static_cast<size_t>(index)].start; }
    const RichParaFormat& para_format(int32_t index) const {
        return para_formats_[static_cast<size_t>(para_runs_[static_cast<size_t>(index)].format)];
    }
    /// 修改与 [from, to) 相交的段落格式。
    bool set_para_format(int32_t from, int32_t to, const RichParaFormatPatch& patch);
    /// 段落的默认格式。
    const RichParaFormat& default_para_format() const noexcept { return para_formats_[0]; }
    void set_default_para_format(const RichParaFormatPatch& patch);

    int32_t serialize(char* buf, int32_t cap) const;

private:
    /// 将 pos 限制在 [0, size] 内，必要时向前退到字符簇边界。
    int32_t clamp(int32_t pos) const;
    // 非空区间向两侧扩展到完整字符簇。
    bool clamp_range(int32_t* a, int32_t* b) const;

    // 分别查找位置两侧的格式段，任意一侧可能为空。
    void decompose_at(int32_t pos, int32_t* left_start, int32_t* right_end);

    // 仅当 pos 位于字符段内部时拆分该段。
    int32_t run_index_at(int32_t pos) const;
    /// 位置 → 段落 run 下标。
    int32_t para_run_index_at(int32_t pos) const;
    /// 位置 → 段落格式池下标。
    int32_t para_format_index_at(int32_t pos) const;

    // 合并相邻且格式相同的文本段。
    void normalize_runs();

    /// 把一份格式进池（去重）。返回池下标。
    int32_t intern_format(const RichFormat& f);
    /// 删掉没有被任何 run 引用的池项（顺带重排下标）。formats_[0]（默认格式）恒保留。
    void compact_formats();

    /// 格式化后的收尾：revision+1、run 规范化、段落 run 重建。
    void on_changed();
    /// 全量重建段落 run：按 \r\n / \r / \n 扫一遍分隔符。
    void rebuild_para_runs();
    /// 重建段落 run，但尽量保留已有的段落格式：anchor_old 是重建前
    /// 已知的一个位置（通常是编辑点），用它所在段落的格式作为新划分段落
    /// 的默认格式。这样"在段落中间按回车"新段落会继承原段落格式。
    void rebuild_para_runs_keeping(int32_t anchor_old);

    std::string               text_{};
    std::vector<RichFormatRun> runs_{};        ///< 至少一项，runs_[0].start == 0
    std::vector<RichFormat>    formats_{};     ///< formats_[0] 恒为默认格式
    std::vector<RichParaRun>   para_runs_{};   ///< 至少一项
    std::vector<RichParaFormat> para_formats_{};
    std::vector<RichImageRun> images_{};
};

}  // namespace algrich
