// Skia 后端：字体枚举、SkParagraph 排版、文本度量与特效绘制。
#include "backend/skia/skia_backend_internal.h"

#include <functional>

#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkFontStyle.h"
#include "include/core/SkFontTypes.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/effects/SkGradient.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skparagraph/include/ParagraphPainter.h"
#include "modules/skparagraph/include/ParagraphStyle.h"
#include "modules/skparagraph/include/TextStyle.h"

namespace alg::skia_detail {
namespace {

// Edit lines have no decorations or shadows. Substituting the foreground paint
// at draw time keeps the shaped glyph blobs and preserves intrinsic emoji colors.
class EditLinePainter final : public tlp::ParagraphPainter {
public:
    EditLinePainter(SkCanvas& canvas, SkColor color) : canvas_(canvas), color_(color) {}
    void drawTextBlob(const sk_sp<SkTextBlob>& blob, SkScalar x, SkScalar y,
                      const SkPaintOrID& source) override {
        SkPaint paint;
        if (const auto* original = std::get_if<SkPaint>(&source)) paint = *original;
        paint.setColor(color_);
        canvas_.drawTextBlob(blob, x, y, paint);
    }
    void drawTextShadow(const sk_sp<SkTextBlob>&, SkScalar, SkScalar, SkColor, SkScalar) override {}
    void drawRect(const SkRect&, const SkPaintOrID&) override {}
    void drawFilledRect(const SkRect&, const DecorationStyle&) override {}
    void drawPath(const SkPath&, const DecorationStyle&) override {}
    void drawLine(SkScalar, SkScalar, SkScalar, SkScalar, const DecorationStyle&) override {}
    void clipRect(const SkRect& rect) override { canvas_.clipRect(rect); }
    void translate(SkScalar x, SkScalar y) override { canvas_.translate(x, y); }
    void save() override { canvas_.save(); }
    void restore() override { canvas_.restore(); }

private:
    SkCanvas& canvas_;
    SkColor color_;
};

/// 按制表符拆分行，记录每段相对行首的位置与整行推进宽度。
/// SkParagraph 给制表符固定宽度，这里按下一个制表位对齐。
struct TabLine {
    std::vector<std::pair<size_t, size_t>> segs;   ///< 非 tab 段（行内字节偏移）
    std::vector<float>                     xs;     ///< 每段起点 x（相对行首）
    float                                  width = 0.0f;
};

TabLine layout_tab_line(SkFont& font, std::string_view line, float tab_w) {
    TabLine out;
    if (!(tab_w > 0.0f)) tab_w = 1.0f;
    float  pen = 0.0f;
    size_t i = 0;
    while (true) {
        const size_t tab = line.find('\t', i);
        const size_t end = (tab == std::string_view::npos) ? line.size() : tab;
        if (end > i) {
            out.segs.emplace_back(i, end);
            out.xs.push_back(pen);
            pen += font.measureText(line.data() + i, end - i, SkTextEncoding::kUTF8);
        }
        if (tab == std::string_view::npos) break;
        // 推进到下一个格点，+1e-3 避免浮点误差：刚好落在格点上时也走下一格
        pen = std::floor(pen / tab_w + 1e-3f) * tab_w + tab_w;
        i = tab + 1;
    }
    out.width = pen;
    return out;
}

// 测量保留行尾空白的推进宽度。SkParagraph 的可见行宽会排除尾随空格，
// 不折行的文本使用保留空白的度量，保证光标位置与排版一致。
bool is_crisp_bitmap_font(const TextStyle& style) {
    const float sz = style.size > 0.0f ? style.size : 14.0f;
    if (sz > 18.5f) return false;
    const std::string& f = style.font_family_utf8;
    return f == "SimSun" || f == "NSimSun" || f == "simsun" || f == "nsimsun" ||
           f == "宋体" || f == "新宋体";
}

void configure_sk_font(SkFont& font, const TextStyle& style) {
    if (is_crisp_bitmap_font(style)) {
        font.setSubpixel(false);
        font.setEdging(SkFont::Edging::kAlias);
        font.setHinting(SkFontHinting::kFull);
        font.setEmbeddedBitmaps(true);
    } else {
        font.setSubpixel(true);
        font.setEdging(skia_port::font_edging());
    }
}

} // namespace

// 字体枚举与缓存

// 缓存字体族与可用样式，避免每次打开字体对话框都重新枚举。
void SkiaBackend::ensure_font_families() {
    if (font_families_loaded_) return;
    font_families_loaded_ = true;
    if (!fonts_.manager()) return;

    const int count = fonts_.manager()->countFamilies();
    font_families_.reserve(static_cast<size_t>(count > 0 ? count : 0));

    for (int i = 0; i < count; ++i) {
        SkString name;
        fonts_.manager()->getFamilyName(i, &name);
        if (name.isEmpty()) continue;

        FontFamilyInfo info;
        info.name_utf8 = name.c_str();
        info.type = kFontTypeTrueType;

        if (sk_sp<SkFontStyleSet> set = fonts_.manager()->createStyleSet(i)) {
            const int styles = set->count();
            for (int k = 0; k < styles; ++k) {
                SkFontStyle style;
                SkString    face_name;
                set->getStyle(k, &style, &face_name);   // m153：返回 void
                const bool bold = style.weight() >= SkFontStyle::kBold_Weight;
                const bool italic = style.slant() != SkFontStyle::kUpright_Slant;
                if (bold && italic)   info.faces |= kFontFaceBoldItalic;
                else if (bold)        info.faces |= kFontFaceBold;
                else if (italic)      info.faces |= kFontFaceItalic;
                else                  info.faces |= kFontFaceRegular;
            }
        }

        font_families_.push_back(std::move(info));
    }
}

int32_t SkiaBackend::font_family_count() {
    ensure_font_families();
    return static_cast<int32_t>(font_families_.size());
}

bool SkiaBackend::font_family_at(int32_t index, FontFamilyInfo& out) {
    ensure_font_families();
    if (index < 0 || static_cast<size_t>(index) >= font_families_.size()) return false;
    out = font_families_[static_cast<size_t>(index)];
    return true;
}

sk_sp<SkTypeface> SkiaBackend::typeface(const TextStyle& style) {
    uint64_t key = hash_bytes(style.font_family_utf8);
    key = hash_mix(key, static_cast<uint64_t>(style.weight));
    key = hash_mix(key, style.italic ? 1u : 0u);

    if (const auto it = typefaces_.find(key); it != typefaces_.end()) return it->second;

    const SkFontStyle fs(style.weight, SkFontStyle::kNormal_Width,
                         style.italic ? SkFontStyle::kItalic_Slant : SkFontStyle::kUpright_Slant);
    sk_sp<SkTypeface> tf = fonts_.manager()->matchFamilyStyle(style.font_family_utf8.c_str(), fs);
    if (!tf) tf = fonts_.manager()->matchFamilyStyle(nullptr, fs);   // 回退到系统默认族
    if (!tf) return nullptr;
    return typefaces_.emplace(key, std::move(tf)).first->second;
}

/// 制表位网格宽度：向引擎要（排一个 `"\t"` 量它的宽度），按族+字号缓存。
/// 语义（"推进到下一个格点"）由 `layout_tab_line` 补，不在这里。
float SkiaBackend::tab_width(const TextStyle& style) {
    uint64_t key = hash_bytes(style.font_family_utf8);
    key = hash_mix(key, static_cast<uint64_t>(style.size * 4.0f));
    key = hash_mix(key, static_cast<uint64_t>(style.weight));
    key = hash_mix(key, style.italic ? 1u : 0u);
    if (const auto it = tab_widths_.find(key); it != tab_widths_.end()) return it->second;

    float w = 0.0f;
    if (unicode_ && font_collection_) {
        tlp::ParagraphStyle ps;
        tlp::TextStyle ts;
        ts.setColor(SK_ColorWHITE);
        ts.setFontSize(style.size > 0.0f ? style.size : 14.0f);
        ts.setFontFamilies({SkString(style.font_family_utf8.c_str())});
        if (auto b = tlp::ParagraphBuilder::make(ps, font_collection_, unicode_)) {
            b->pushStyle(ts);
            b->addText("\t", 1);
            if (auto p = b->Build()) {
                p->layout(1.0e6f);
                w = p->getLongestLine();
            }
        }
    }
    if (!(w > 0.0f)) w = (style.size > 0.0f ? style.size : 14.0f) * 4.0f;   // 默认按 4em 宽度回退
    return tab_widths_.emplace(key, w).first->second;
}

const SkiaBackend::Layout* SkiaBackend::layout_text(const TextRun& run, float max_width,
                                                    SkColor color, bool edit_line) {
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) return nullptr;
    if (!unicode_) return nullptr;

    const TextStore& text = *run.text;
    const TextStyle& style = *run.style;

    uint64_t key = hash_bytes(text.utf8());
    key = hash_mix(key, text.revision());
    key = hash_mix(key, std::hash<float>{}(max_width));
    key = hash_mix(key, std::hash<float>{}(style.size));
    key = hash_mix(key, static_cast<uint64_t>(style.weight));
    key = hash_mix(key, hash_bytes(style.font_family_utf8));
    key = hash_mix(key, style.wrap ? 1u : 0u);
    key = hash_mix(key, style.ellipsis ? 1u : 0u);
    key = hash_mix(key, style.italic ? 1u : 0u);
    key = hash_mix(key, edit_line ? 1u : 0u);
    key = hash_mix(key, static_cast<uint64_t>(color));   // 颜色烘进 paragraph，必须进键

    if (const auto it = layouts_.find(key); it != layouts_.end()) return &it->second;
    if (layouts_.size() > 4096) layouts_.clear();   // 上限 4096，避免几千行代码页反复清缓存

    tlp::ParagraphStyle ps;
    ps.setTextAlign(tlp::TextAlign::kLeft);
    if (edit_line) ps.setApplyRoundingHack(false);
    if (style.ellipsis) {
        // 省略号是段落上的属性（m153 起不在 TextStyle 上），且必须配 maxLines=1
        ps.setMaxLines(1);
        ps.setEllipsis(SkString("\xE2\x80\xA6"));   // U+2026 …
    }

    tlp::TextStyle ts;
    ts.setColor(color);
    ts.setFontSize(style.size > 0.0f ? style.size : 14.0f);
    ts.setFontFamilies({SkString(style.font_family_utf8.c_str())});
    ts.setFontStyle(SkFontStyle(style.weight, SkFontStyle::kNormal_Width,
                                style.italic ? SkFontStyle::kItalic_Slant
                                             : SkFontStyle::kUpright_Slant));
    if (is_crisp_bitmap_font(style)) {
        ts.setFontEdging(SkFont::Edging::kAlias);
        ts.setSubpixel(false);
        ts.setFontHinting(SkFontHinting::kFull);
    } else {
        ts.setFontEdging(skia_port::font_edging());
    }

    auto builder = tlp::ParagraphBuilder::make(ps, font_collection_, unicode_);
    if (!builder) return nullptr;
    builder->pushStyle(ts);
    builder->addText(text.utf8().data(), text.utf8().size());
    std::unique_ptr<tlp::Paragraph> para = builder->Build();
    if (!para) return nullptr;

    // 不折行：给一个极大的宽度让引擎不折（相当于 DWrite 的 NO_WRAP）
    const float layout_width = style.wrap || (style.ellipsis && max_width > 0.0f)
        ? std::max(max_width, 1.0f) : 1.0e6f;
    para->layout(layout_width);

    Layout out;
    out.width = para->getLongestLine();
    out.height = para->getHeight();
    out.lines = static_cast<int32_t>(para->lineNumber());
    float widest = 0.0f;
    std::vector<tlp::LineMetrics> lines;
    para->getLineMetrics(lines);
    for (const auto& lm : lines) {
        if (lm.fWidth > widest) widest = static_cast<float>(lm.fWidth);
    }
    out.widest = widest > 0.0f ? widest : out.width;
    out.paragraph = std::move(para);
    return &layouts_.emplace(key, std::move(out)).first->second;
}

bool SkiaBackend::edit_line_positions(const TextRun& run, const size_t* offsets, size_t count,
                                      float* positions) {
    const std::string& utf8 = run.text->utf8();
    if (utf8.empty() || utf8.find('\t') != std::string::npos) return false;
    const Layout* layout = layout_text(run, 0.0f, SK_ColorBLACK, true);
    if (layout == nullptr) return false;

    // Only take the bulk path for one complete, unadjusted ASCII run. Painted
    // glyph origins can differ from caret boundaries (e.g. kerned AV pairs).
    const size_t n = utf8.size();
    if (layout->lines == 1 && count == n + 1 &&
        std::all_of(utf8.begin(), utf8.end(), [](unsigned char c) { return c >= 32 && c < 127; })) {
        bool complete = false;
        layout->paragraph->visit([&](int, const tlp::Paragraph::VisitorInfo* run_info) {
            if (!run_info || static_cast<size_t>(run_info->count) != n || run_info->origin.x() != 0 ||
                run_info->utf8Starts[n] != n) return;
            run_info->font.getXPos({run_info->glyphs, n}, {positions, n});
            for (size_t i = 0; i < n; ++i) {
                if (run_info->utf8Starts[i] != offsets[i] || run_info->positions[i].x() != positions[i]) return;
            }
            positions[n] = run_info->advanceX;
            complete = true;
        });
        if (complete) return true;
    }

    // SkParagraph 的选取接口使用 UTF-16；外层仍用 UTF-8 字符簇边界。
    size_t byte = 0;
    size_t units = 0;
    positions[0] = 0.0f;
    for (size_t i = 1; i < count; ++i) {
        const size_t start = units;
        for (; byte < offsets[i]; ++byte) {
            const auto ch = static_cast<unsigned char>(utf8[byte]);
            if ((ch & 0xc0u) != 0x80u) units += ch >= 0xf0u ? 2u : 1u;
        }
        float advance = 0.0f;
        for (size_t at = start; at < units;) {
            tlp::Paragraph::GlyphInfo glyph{};
            if (!layout->paragraph->getGlyphInfoAtUTF16Offset(at, &glyph)) {
                ++at;
                continue;
            }
            const auto& range = glyph.fGraphemeClusterTextRange;
            // ICU can attach a zero-width character to the previous editor cluster.
            // Attribute its shared box once, at the start of the shaped cluster.
            if (range.start >= start) advance += glyph.fGraphemeLayoutBounds.width();
            at = std::max(at + 1, range.end);
        }
        positions[i] = positions[i - 1] + advance;
    }
    return true;
}

// SkiaSurface 文本度量与绘制

SizeF SkiaSurface::measure_text(const TextRun& run, float max_width) {
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) return SizeF{};
    const TextStyle& style = *run.style;

    // 不折行、不省略 ⇒ 用 SkFont 的 advance（含行尾空白），这才是编辑框逐簇宽度表要的口径。
    //
    // `\t` 由 `layout_tab_line` 补上"推进到下一个制表位"的语义（SkParagraph 只有固定宽度、
    // 而且会把尾随 tab 裁掉 ⇒ 前缀相减会把它算成 0）。draw_text 走同一个函数，两边自洽。
    const bool has_tab = run.text->utf8().find('\t') != std::string::npos;
    if (!style.wrap && !style.ellipsis) {
        sk_sp<SkTypeface> tf = backend_.typeface(style);
        if (!tf) return SizeF{};
        SkFont font(tf, style.size > 0.0f ? style.size : 14.0f);
        configure_sk_font(font, style);

        SkFontMetrics fm{};
        if (!font.getMetrics(&fm)) return SizeF{};
        const float line_h = -fm.fAscent + fm.fDescent + fm.fLeading;
        const float tab_w = has_tab ? backend_.tab_width(style) : 0.0f;

        float widest = 0.0f;
        int   lines = 0;
        const std::string& utf8 = run.text->utf8();
        size_t start = 0;
        while (true) {
            const size_t nl = utf8.find('\n', start);
            const size_t end = (nl == std::string::npos) ? utf8.size() : nl;
            const std::string_view line(utf8.data() + start, end - start);
            const float w = has_tab
                                ? layout_tab_line(font, line, tab_w).width
                                : font.measureText(line.data(), line.size(), SkTextEncoding::kUTF8);
            if (w > widest) widest = w;
            ++lines;
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
        return SizeF{widest, line_h * static_cast<float>(lines)};
    }

    const SkiaBackend::Layout* layout =
        backend_.layout_text(run, max_width, to_sk(rgba(255, 255, 255, 255)));
    if (layout == nullptr) return SizeF{};
    return SizeF{layout->width, layout->height};
}

TextLineMetrics SkiaSurface::measure_text_lines(const TextRun& run, float max_width) {
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) {
        return TextLineMetrics{0, 0.0f};
    }
    const SkiaBackend::Layout* layout =
        backend_.layout_text(run, max_width, to_sk(rgba(255, 255, 255, 255)));
    if (layout == nullptr) return TextLineMetrics{0, 0.0f};
    return TextLineMetrics{layout->lines, layout->widest};
}

std::vector<int32_t> SkiaSurface::text_line_starts(const TextRun& run, float max_width) {
    std::vector<int32_t> out;
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) return out;
    const SkiaBackend::Layout* layout =
        backend_.layout_text(run, max_width, to_sk(rgba(255, 255, 255, 255)));
    if (layout == nullptr || !layout->paragraph) return out;
    std::vector<tlp::LineMetrics> lines;
    layout->paragraph->getLineMetrics(lines);
    if (lines.empty()) return out;
    std::vector<size_t> starts;
    starts.reserve(lines.size());
    for (const auto& lm : lines) starts.push_back(static_cast<size_t>(lm.fStartIndex));
    return alg::utf16_starts_to_utf8_offsets(run.text->utf8(), starts);
}

void SkiaSurface::draw_edit_line(const TextRun& run, const RectF& rect, Color color) {
    if (!surface_) return;
    if (run.text->utf8().find('\t') != std::string::npos) {
        draw_text(run, rect, color, HAlign::Left, VAlign::Middle);
        return;
    }
    const auto* layout = backend_.layout_text(run, 0.0f, SK_ColorBLACK, true);
    if (layout == nullptr) return;
    EditLinePainter painter(*surface_->getCanvas(), to_sk(color));
    const float draw_x = (run.style && is_crisp_bitmap_font(*run.style)) ? std::round(rect.x) : rect.x;
    layout->paragraph->paint(&painter, draw_x,
                             std::round(rect.y + (rect.h - layout->height) * 0.5f));
}

void SkiaSurface::draw_text(const TextRun& run, const RectF& rect, Color c, HAlign h, VAlign v) {
    if (!surface_ || run.text == nullptr || run.style == nullptr || run.text->empty()) return;
    SkCanvas* canvas = surface_->getCanvas();

    // 含 `\t`：与 `measure_text` 走同一个 `layout_tab_line` ⇒ 量到的与画出来的一致。
    // （SkParagraph 的 tab 是固定宽度且会裁掉尾随 tab，用它画就会与光标位置脱节）
    if (run.text->utf8().find('\t') != std::string::npos) {
        sk_sp<SkTypeface> tf = backend_.typeface(*run.style);
        if (!tf) return;
        SkFont font(tf, run.style->size > 0.0f ? run.style->size : 14.0f);
        configure_sk_font(font, *run.style);
        SkFontMetrics fm{};
        if (!font.getMetrics(&fm)) return;
        const float line_h = -fm.fAscent + fm.fDescent + fm.fLeading;
        const float tab_w = backend_.tab_width(*run.style);
        const SizeF size = measure_text(run, rect.w);

        float x = rect.x;
        float y = rect.y;
        switch (h) {
            case HAlign::Center: x += (rect.w - size.w) * 0.5f; break;
            case HAlign::Right:  x += rect.w - size.w; break;
            case HAlign::Left:   break;
        }
        switch (v) {
            case VAlign::Middle: y += (rect.h - size.h) * 0.5f; break;
            case VAlign::Bottom: y += rect.h - size.h; break;
            case VAlign::Top:    break;
        }
        y = std::round(y);

        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(to_sk(c));

        canvas->save();
        canvas->clipRect(to_sk(rect), SkClipOp::kIntersect, false);
        const std::string& utf8 = run.text->utf8();
        float  baseline = std::round(y - fm.fAscent);
        size_t start = 0;
        while (true) {
            const size_t nl = utf8.find('\n', start);
            const size_t end = (nl == std::string::npos) ? utf8.size() : nl;
            const std::string_view line(utf8.data() + start, end - start);
            const TabLine tl = layout_tab_line(font, line, tab_w);
            for (size_t k = 0; k < tl.segs.size(); ++k) {
                const size_t from = tl.segs[k].first;
                const size_t len = tl.segs[k].second - tl.segs[k].first;
                canvas->drawString(SkString(line.data() + from, len), x + tl.xs[k], baseline, font,
                                   p);
            }
            if (nl == std::string::npos) break;
            start = nl + 1;
            baseline += line_h;
        }
        canvas->restore();
        return;
    }

    const SkiaBackend::Layout* layout = backend_.layout_text(run, rect.w, to_sk(c));
    if (layout != nullptr && layout->paragraph) {
        float x = rect.x;
        float y = rect.y;
        switch (h) {
            case HAlign::Center: x += (rect.w - layout->width) * 0.5f; break;
            case HAlign::Right:  x += rect.w - layout->width; break;
            case HAlign::Left:   break;
        }
        switch (v) {
            case VAlign::Middle: y += (rect.h - layout->height) * 0.5f; break;
            case VAlign::Bottom: y += rect.h - layout->height; break;
            case VAlign::Top:    break;
        }
        y = std::round(y);
        if (is_crisp_bitmap_font(*run.style)) x = std::round(x);
        canvas->save();
        canvas->clipRect(to_sk(rect), SkClipOp::kIntersect, false);   // 与 D2D 的 layout 边界等价
        layout->paragraph->paint(canvas, x, y);
        canvas->restore();
        return;
    }

    // 回退路径：没有 SkParagraph（ICU 数据缺失）时用 SkFont 直接画，不折行、不省略
    sk_sp<SkTypeface> tf = backend_.typeface(*run.style);
    if (!tf) return;
    SkFont font(tf, run.style->size > 0.0f ? run.style->size : 14.0f);
    configure_sk_font(font, *run.style);
    SkFontMetrics fm{};
    if (!font.getMetrics(&fm)) return;
    const float line_h = -fm.fAscent + fm.fDescent + fm.fLeading;
    const SizeF size = measure_text(run, rect.w);

    float x = rect.x;
    float y = rect.y;
    switch (h) {
        case HAlign::Center: x += (rect.w - size.w) * 0.5f; break;
        case HAlign::Right:  x += rect.w - size.w; break;
        case HAlign::Left:   break;
    }
    switch (v) {
        case VAlign::Middle: y += (rect.h - size.h) * 0.5f; break;
        case VAlign::Bottom: y += rect.h - size.h; break;
        case VAlign::Top:    break;
    }
    y = std::round(y);

    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(to_sk(c));
    const std::string& utf8 = run.text->utf8();
    size_t start = 0;
    float  baseline = std::round(y - fm.fAscent);
    while (true) {
        const size_t nl = utf8.find('\n', start);
        const size_t end = (nl == std::string::npos) ? utf8.size() : nl;
        canvas->drawString(SkString(utf8.data() + start, end - start), x, baseline, font, p);
        if (nl == std::string::npos) break;
        start = nl + 1;
        baseline += line_h;
    }
}

/// 指定字号绘制：只换字号，其余排版属性照 owner 的样式（与 D2D 实现同义）
bool SkiaSurface::draw_text_sized(const TextRun& run, const RectF& rect, Color c, HAlign h,
                                  VAlign v, float size_pt) {
    if (size_pt <= 0.0f || run.style == nullptr) {
        draw_text(run, rect, c, h, v);
        return false;
    }
    TextStyle sized = *run.style;
    sized.size = size_pt;
    const TextRun sized_run{run.text, &sized};
    draw_text(sized_run, rect, c, h, v);
    return true;
}

/// 指定字重绘制：只换 weight（100..900），其余排版属性照 owner 样式，不污染控件状态
bool SkiaSurface::draw_text_weighted(const TextRun& run, const RectF& rect, Color c, HAlign h,
                                     VAlign v, int32_t weight) {
    if (weight <= 0 || run.style == nullptr) {
        draw_text(run, rect, c, h, v);
        return false;
    }
    TextStyle weighted = *run.style;
    weighted.weight = std::clamp(weight, 100, 900);
    const TextRun w_run{run.text, &weighted};
    draw_text(w_run, rect, c, h, v);
    return true;
}

bool SkiaSurface::draw_text_effect(const TextRun& run, const RectF& rect, HAlign h, VAlign v,
                                   const TextEffectStyle& fx) {
    if (!surface_ || run.text == nullptr || run.style == nullptr || run.text->empty()) return false;
    TextStyle st = *run.style;
    if (fx.size_pt > 0.0f) st.size = fx.size_pt;
    if (fx.weight > 0) st.weight = std::clamp(fx.weight, 100, 900);
    if (fx.italic) st.italic = true;

    // 普通模式直接走 SkParagraph（具备完整多脚本/CJK/Emoji 回退链，避免移动端中文变方块）
    if (fx.kind == 0) {
        const TextRun plain_run{run.text, &st};
        draw_text(plain_run, rect, fx.fill, h, v);
        return true;
    }

    sk_sp<SkTypeface> tf = backend_.typeface(st);
    const std::string& utf8 = run.text->utf8();
    // 若当前字体缺少非 ASCII 字形（例如拉丁字体画中文），优先按码点查系统回退字体（Android NotoSansCJK 等）
    for (size_t i = 0; i < utf8.size(); ++i) {
        const unsigned char b = static_cast<unsigned char>(utf8[i]);
        if (b >= 0x80u) {
            SkUnichar cp = 0;
            if ((b & 0xE0u) == 0xC0u && i + 1 < utf8.size()) {
                cp = ((b & 0x1Fu) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu);
            } else if ((b & 0xF0u) == 0xE0u && i + 2 < utf8.size()) {
                cp = ((b & 0x0Fu) << 12) |
                     ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 6) |
                     (static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu);
            } else if ((b & 0xF8u) == 0xF0u && i + 3 < utf8.size()) {
                cp = ((b & 0x07u) << 18) |
                     ((static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 12) |
                     ((static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu) << 6) |
                     (static_cast<unsigned char>(utf8[i + 3]) & 0x3Fu);
            }
            if (cp != 0 && (!tf || tf->unicharToGlyph(cp) == 0)) {
                const SkFontStyle fs(st.weight, SkFontStyle::kNormal_Width,
                                     st.italic ? SkFontStyle::kItalic_Slant : SkFontStyle::kUpright_Slant);
                if (SkFontMgr* mgr = backend_.font_manager()) {
                    if (auto matched = mgr->matchFamilyStyleCharacter(nullptr, fs, nullptr, 0, cp)) {
                        tf = std::move(matched);
                    }
                }
                if (!tf || tf->unicharToGlyph(cp) == 0) {
                    TextStyle fb = st;
                    fb.font_family_utf8 = default_font_family;
                    if (auto cjk = backend_.typeface(fb)) tf = std::move(cjk);
                }
            }
            break;
        }
    }
    if (!tf) return false;

    const float fsize = st.size > 0.0f ? st.size : 14.0f;
    SkFont font(tf, fsize);
    font.setSubpixel(true);
    font.setEdging(SkFont::Edging::kAntiAlias);
    SkFontMetrics fm{};
    if (!font.getMetrics(&fm)) return false;

    const float text_w = font.measureText(utf8.data(), utf8.size(), SkTextEncoding::kUTF8);
    const float text_h = -fm.fAscent + fm.fDescent;
    float x = rect.x;
    float y = rect.y;
    switch (h) {
        case HAlign::Center: x += (rect.w - text_w) * 0.5f; break;
        case HAlign::Right:  x += rect.w - text_w; break;
        case HAlign::Left:   break;
    }
    switch (v) {
        case VAlign::Middle: y += (rect.h - text_h) * 0.5f; break;
        case VAlign::Bottom: y += rect.h - text_h; break;
        case VAlign::Top:    break;
    }
    const float baseline = y - fm.fAscent;
    const SkString str(utf8.data(), utf8.size());
    SkCanvas* canvas = surface_->getCanvas();

    auto make_stroke_paint = [&](Color sc, float sw) {
        SkPaint p;
        p.setAntiAlias(true);
        p.setStyle(SkPaint::kStroke_Style);
        p.setStrokeWidth(sw > 0.0f ? sw : 1.5f);
        p.setStrokeJoin(SkPaint::kRound_Join);
        p.setStrokeCap(SkPaint::kRound_Cap);
        p.setColor(to_sk(sc));
        return p;
    };
    auto make_fill_paint = [&](Color fc) {
        SkPaint p;
        p.setAntiAlias(true);
        p.setStyle(SkPaint::kFill_Style);
        p.setColor(to_sk(fc));
        return p;
    };

    switch (fx.kind) {
        case 1: { // OUTLINE / HOLLOW
            if (fx.fill.a > 0) {
                canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            }
            const Color sc = fx.stroke.a > 0 ? fx.stroke : Color{32, 36, 44, 255};
            canvas->drawString(str, x, baseline, font, make_stroke_paint(sc, fx.stroke_width));
            break;
        }
        case 2: { // SHADOW
            if (fx.shadow.a > 0) {
                SkPaint sp = make_fill_paint(fx.shadow);
                sp.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 1.4f));
                canvas->drawString(str, x + fx.shadow_dx, baseline + fx.shadow_dy, font, sp);
            }
            if (fx.stroke.a > 0 && fx.stroke_width > 0.0f) {
                canvas->drawString(str, x, baseline, font, make_stroke_paint(fx.stroke, fx.stroke_width));
            }
            canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            break;
        }
        case 3: { // CUBE3D (extruded steps)
            const int32_t steps = std::clamp(fx.extrude_steps > 0 ? fx.extrude_steps : 5, 1, 20);
            const float step_x = (fx.shadow_dx != 0.0f ? fx.shadow_dx : 1.0f) / static_cast<float>(steps) *
                                 static_cast<float>(std::min(steps, 6));
            const float step_y = (fx.shadow_dy != 0.0f ? fx.shadow_dy : 1.0f) / static_cast<float>(steps) *
                                 static_cast<float>(std::min(steps, 6));
            const Color base_s = fx.shadow.a > 0 ? fx.shadow : Color{40, 56, 84, 255};
            for (int32_t k = steps; k >= 1; --k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                const float shade = 0.65f + 0.35f * (1.0f - t);
                Color layer{
                    static_cast<uint8_t>(std::clamp(base_s.r * shade, 0.0f, 255.0f)),
                    static_cast<uint8_t>(std::clamp(base_s.g * shade, 0.0f, 255.0f)),
                    static_cast<uint8_t>(std::clamp(base_s.b * shade, 0.0f, 255.0f)),
                    base_s.a,
                };
                const float ox = step_x * (static_cast<float>(k) / static_cast<float>(steps)) * 2.4f;
                const float oy = step_y * (static_cast<float>(k) / static_cast<float>(steps)) * 2.4f;
                canvas->drawString(str, x + ox, baseline + oy, font, make_fill_paint(layer));
            }
            if (fx.stroke.a > 0 && fx.stroke_width > 0.0f) {
                canvas->drawString(str, x, baseline, font, make_stroke_paint(fx.stroke, fx.stroke_width));
            }
            canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            break;
        }
        case 4: { // GRADIENT
            if (fx.shadow.a > 0 && (fx.shadow_dx != 0.0f || fx.shadow_dy != 0.0f)) {
                SkPaint sp = make_fill_paint(fx.shadow);
                sp.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 1.2f));
                canvas->drawString(str, x + fx.shadow_dx, baseline + fx.shadow_dy, font, sp);
            }
            constexpr float kPi = 3.14159265358979323846f;
            const float theta = (fx.gradient_angle_deg - 90.0f) * (kPi / 180.0f);
            const float dx = std::cos(theta);
            const float dy = std::sin(theta);
            const float cx = x + text_w * 0.5f;
            const float cy = y + text_h * 0.5f;
            const float hl = std::max(1.0f, std::fabs(dx) * text_w * 0.5f + std::fabs(dy) * text_h * 0.5f);
            const SkPoint pts[2] = {SkPoint::Make(cx - dx * hl, cy - dy * hl),
                                    SkPoint::Make(cx + dx * hl, cy + dy * hl)};
            const SkColor4f cols[2] = {to_sk4f(fx.fill), to_sk4f(fx.fill_end)};
            const float pos[2] = {0.0f, 1.0f};
            const SkGradient grad(
                SkGradient::Colors(SkSpan<const SkColor4f>(cols, 2), SkSpan<const float>(pos, 2),
                                   SkTileMode::kClamp),
                SkGradient::Interpolation{});
            SkPaint gp;
            gp.setAntiAlias(true);
            gp.setShader(SkShaders::LinearGradient(pts, grad));
            if (fx.stroke.a > 0 && fx.stroke_width > 0.0f) {
                canvas->drawString(str, x, baseline, font, make_stroke_paint(fx.stroke, fx.stroke_width));
            }
            canvas->drawString(str, x, baseline, font, gp);
            break;
        }
        case 5:   // EMBOSS (Sunrise: top-left highlight, bottom-right dark)
        case 6: { // ENGRAVE (Sunset: top-left dark, bottom-right highlight)
            const Color hi{255, 255, 255, 230};
            const Color lo = fx.shadow.a > 0 ? fx.shadow : Color{40, 48, 60, 210};
            const Color tl = (fx.kind == 5) ? hi : lo;
            const Color br = (fx.kind == 5) ? lo : hi;
            canvas->drawString(str, x - 1.2f, baseline - 1.2f, font, make_fill_paint(tl));
            canvas->drawString(str, x + 1.2f, baseline + 1.2f, font, make_fill_paint(br));
            canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            break;
        }
        default: { // PLAIN
            canvas->drawString(str, x, baseline, font, make_fill_paint(fx.fill));
            break;
        }
    }
    return true;
}

} // namespace alg::skia_detail
