// Windows Direct2D 后端：DirectWrite 字体枚举、文本排版、度量与绘制。
#include "backend/d2d/d2d_backend_internal.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace alg::d2d_detail {

// 从 DirectWrite 系统字体集合枚举字体族，缓存每族的类型和可用样式。
// 只记录真实字形，忽略 GetSimulations 标记的合成粗体和斜体。
void D2DBackend::ensure_font_families() {
    if (font_families_loaded_) return;
    font_families_loaded_ = true;      // 失败也不重试：字体集合拿不到就是这台机器的问题
    if (dwrite_ == nullptr) return;

    ComPtr<IDWriteFontCollection> collection;
    if (FAILED(dwrite_->GetSystemFontCollection(&collection, FALSE)) || collection == nullptr) {
        return;
    }

    // 用户界面语言（DirectWrite 内部按 BCP-47 小写存 locale，所以这里也转小写）
    std::wstring locale;
    {
        wchar_t buf[LOCALE_NAME_MAX_LENGTH] = {};
        if (::GetUserDefaultLocaleName(buf, LOCALE_NAME_MAX_LENGTH) > 0) {
            locale = buf;
            for (wchar_t& c : locale) {
                if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
            }
        }
    }

    const UINT32 count = collection->GetFontFamilyCount();
    font_families_.reserve(count);

    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<IDWriteFontFamily> family;
        if (FAILED(collection->GetFontFamily(i, &family)) || family == nullptr) continue;

        FontFamilyInfo info;

        // 族名：优先用户界面语言，其次 en-us，最后第 0 条
        ComPtr<IDWriteLocalizedStrings> names;
        if (SUCCEEDED(family->GetFamilyNames(&names)) && names != nullptr) {
            UINT32 index = 0;
            BOOL found = FALSE;
            if (!locale.empty()) names->FindLocaleName(locale.c_str(), &index, &found);
            if (!found) names->FindLocaleName(L"en-us", &index, &found);
            if (!found) index = 0;
            UINT32 len = 0;
            if (SUCCEEDED(names->GetStringLength(index, &len)) && len > 0) {
                std::wstring wide(static_cast<size_t>(len) + 1, L'\0');
                if (SUCCEEDED(names->GetString(index, wide.data(), len + 1))) {
                    wide.resize(len);
                    info.name_utf8 = narrow_utf8(wide);
                }
            }
        }
        if (info.name_utf8.empty()) continue;

        // 类型位 + 真实字形位：逐 face 看，跳过引擎合成的
        const UINT32 face_count = family->GetFontCount();
        for (UINT32 f = 0; f < face_count; ++f) {
            ComPtr<IDWriteFont> font;
            if (FAILED(family->GetFont(f, &font)) || font == nullptr) continue;
            if (font->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE) continue;

            const bool bold   = font->GetWeight() >= DWRITE_FONT_WEIGHT_BOLD;
            const DWRITE_FONT_STYLE style = font->GetStyle();
            const bool italic = (style == DWRITE_FONT_STYLE_ITALIC ||
                                 style == DWRITE_FONT_STYLE_OBLIQUE);
            if (bold && italic)   info.faces |= kFontFaceBoldItalic;
            else if (bold)        info.faces |= kFontFaceBold;
            else if (italic)      info.faces |= kFontFaceItalic;
            else                  info.faces |= kFontFaceRegular;

            ComPtr<IDWriteFontFace> face;
            if (FAILED(font->CreateFontFace(&face)) || face == nullptr) continue;
            switch (face->GetType()) {
                case DWRITE_FONT_FACE_TYPE_CFF:
                case DWRITE_FONT_FACE_TYPE_RAW_CFF:
                    info.type |= kFontTypePsOpenType;      // CFF = PostScript 轮廓
                    break;
                case DWRITE_FONT_FACE_TYPE_TRUETYPE:
                case DWRITE_FONT_FACE_TYPE_TRUETYPE_COLLECTION:
                    info.type |= kFontTypeTrueType;
                    break;
                case DWRITE_FONT_FACE_TYPE_TYPE1:
                    info.type |= kFontTypeType1;
                    break;
                case DWRITE_FONT_FACE_TYPE_BITMAP:
                    info.type |= kFontTypeRaster;          // 位图字体
                    break;
                default:
                    // 矢量字体与未知类型不设置以上标志。
                    break;
            }
        }

        font_families_.push_back(std::move(info));
    }
}

int32_t D2DBackend::font_family_count() {
    ensure_font_families();
    return static_cast<int32_t>(font_families_.size());
}

bool D2DBackend::font_family_at(int32_t index, FontFamilyInfo& out) {
    ensure_font_families();
    if (index < 0 || static_cast<size_t>(index) >= font_families_.size()) return false;
    out = font_families_[static_cast<size_t>(index)];
    return true;
}

IDWriteTextFormat* D2DBackend::text_format(const TextStyle& style) {
    uint64_t key = hash_bytes(style.font_family_utf8);
    key = hash_mix(key, static_cast<uint64_t>(style.size * 4.0f));
    key = hash_mix(key, static_cast<uint64_t>(style.weight));
    key = hash_mix(key, style.italic ? 1u : 0u);
    key = hash_mix(key, style.wrap ? 1u : 0u);
    key = hash_mix(key, style.ellipsis ? 1u : 0u);

    if (const auto it = formats_.find(key); it != formats_.end()) return it->second.Get();

    const std::wstring family = widen_utf8(style.font_family_utf8);
    ComPtr<IDWriteTextFormat> format;
    HRESULT hr = dwrite_->CreateTextFormat(
        family.c_str(), nullptr, static_cast<DWRITE_FONT_WEIGHT>(style.weight),
        style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, style.size, L"", &format);
    if (FAILED(hr)) return nullptr;

    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    format->SetWordWrapping(style.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    return formats_.emplace(key, std::move(format)).first->second.Get();
}

IDWriteTextLayout* D2DBackend::text_layout(const TextRun& run, float max_width) {
    if (run.text == nullptr || run.style == nullptr || run.text->empty()) return nullptr;

    const TextStore& text = *run.text;
    IDWriteTextFormat* format = text_format(*run.style);
    if (format == nullptr) return nullptr;

    const float width = max_width > 1.0f ? max_width : 1.0f;

    // 缓存键包含文本 revision —— set_text 之后自动失效，不需要手动打脏标记
    const auto* raw = reinterpret_cast<const char*>(text.utf16());
    uint64_t key = hash_bytes(std::string_view(raw, text.utf16_len() * sizeof(char16_t)));
    key = hash_mix(key, text.revision());
    key = hash_mix(key, static_cast<uint64_t>(width * 4.0f));
    key = hash_mix(key, static_cast<uint64_t>(run.style->size * 4.0f));
    key = hash_mix(key, static_cast<uint64_t>(run.style->weight));
    key = hash_mix(key, hash_bytes(run.style->font_family_utf8));
    key = hash_mix(key, run.style->ellipsis ? 1u : 0u);

    if (const auto it = layouts_.find(key); it != layouts_.end()) return it->second.Get();

    if (layouts_.size() > 512) layouts_.clear();   // 简单上限，避免无界增长

    ComPtr<IDWriteTextLayout> layout;
    HRESULT hr = E_FAIL;
    if (is_classic_bitmap_cjk_font(run.style->font_family_utf8, run.style->size)) {
        hr = dwrite_->CreateGdiCompatibleTextLayout(
            as_wide(text.utf16()), static_cast<UINT32>(text.utf16_len()), format,
            width, 1.0e6f, 1.0f, nullptr, FALSE, &layout);
    }
    if (FAILED(hr) || !layout) {
        hr = dwrite_->CreateTextLayout(as_wide(text.utf16()),
                                       static_cast<UINT32>(text.utf16_len()), format,
                                       width, 1.0e6f, &layout);
    }
    if (FAILED(hr)) return nullptr;

    // 在文本布局上设置单行省略规则。
    if (run.style->ellipsis) {
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        layout->SetTrimming(&trimming, nullptr);
    }

    return layouts_.emplace(key, std::move(layout)).first->second.Get();
}

bool D2DBackend::edit_line_positions(const TextRun& run, const size_t* offsets, size_t count,
                                     float* positions) {
    if (count == 0) return true;
    if (offsets == nullptr || positions == nullptr || run.text == nullptr || run.style == nullptr) {
        return false;
    }
    IDWriteTextLayout* layout = text_layout(run, 1.0e6f);
    if (layout == nullptr) return false;

    const std::string& utf8 = run.text->utf8();
    const size_t n = utf8.size();
    std::vector<UINT32> u8_to_u16(n + 1, 0);
    UINT32 u16_pos = 0;
    size_t i = 0;
    while (i < n) {
        const unsigned char b = static_cast<unsigned char>(utf8[i]);
        size_t adv = 1;
        UINT32 u16_adv = 1;
        if (b < 0x80u) { adv = 1; u16_adv = 1; }
        else if ((b & 0xE0u) == 0xC0u) { adv = 2; u16_adv = 1; }
        else if ((b & 0xF0u) == 0xE0u) { adv = 3; u16_adv = 1; }
        else if ((b & 0xF8u) == 0xF0u) { adv = 4; u16_adv = 2; }
        if (i + adv > n) adv = n - i;
        for (size_t k = 0; k < adv; ++k) u8_to_u16[i + k] = u16_pos;
        i += adv;
        u16_pos += u16_adv;
    }
    u8_to_u16[n] = u16_pos;

    for (size_t k = 0; k < count; ++k) {
        const size_t off = std::min(offsets[k], n);
        const UINT32 idx = u8_to_u16[off];
        FLOAT px = 0.0f, py = 0.0f;
        DWRITE_HIT_TEST_METRICS htm{};
        if (SUCCEEDED(layout->HitTestTextPosition(idx, FALSE, &px, &py, &htm))) {
            positions[k] = px;
        } else {
            positions[k] = 0.0f;
        }
    }
    return true;
}

SizeF D2DSurface::measure_text(const TextRun& run, float max_width) {
    IDWriteTextLayout* layout = backend_.text_layout(run, max_width);
    if (layout == nullptr) return SizeF{};
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) return SizeF{};
    // 使用包含行尾空白的推进宽度。width 会忽略尾随空格，导致光标位置和文本测量不一致。
    return SizeF{metrics.widthIncludingTrailingWhitespace, metrics.height};
}

// GetMetrics reads the cached layout in one call, including trailing spaces
// and mixed-direction runs. A hit-test fragment can cover only part of a line.
TextLineMetrics D2DSurface::measure_text_lines(const TextRun& run, float max_width) {
    auto* layout = backend_.text_layout(run, max_width);
    DWRITE_TEXT_METRICS metrics{};
    if (!layout || FAILED(layout->GetMetrics(&metrics))) return {0, 0.0f};
    return {static_cast<int32_t>(metrics.lineCount), metrics.widthIncludingTrailingWhitespace};
}

std::vector<int32_t> D2DSurface::text_line_starts(const TextRun& run, float max_width) {
    std::vector<int32_t> out;
    if (run.text == nullptr) return out;
    IDWriteTextLayout* layout = backend_.text_layout(run, max_width);
    if (layout == nullptr) return out;
    DWRITE_TEXT_METRICS tm{};
    if (FAILED(layout->GetMetrics(&tm)) || tm.lineCount == 0) return out;
    std::vector<DWRITE_LINE_METRICS> lm(tm.lineCount);
    UINT32 actual = 0;
    if (FAILED(layout->GetLineMetrics(lm.data(), tm.lineCount, &actual)) || actual == 0) return out;
    std::vector<size_t> starts;
    starts.reserve(actual);
    size_t u16 = 0;
    for (UINT32 i = 0; i < actual; ++i) {
        starts.push_back(u16);
        u16 += static_cast<size_t>(lm[i].length);
    }
    return alg::utf16_starts_to_utf8_offsets(run.text->utf8(), starts);
}

void D2DSurface::draw_text(const TextRun& run, const RectF& rect, Color c, HAlign h, VAlign v) {
    if (ctx_ == nullptr || !set_brush(c)) return;
    IDWriteTextLayout* layout = backend_.text_layout(run, rect.w);
    if (layout == nullptr) return;

    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) return;

    float x = rect.x;
    float y = rect.y;
    switch (h) {
        case HAlign::Center: x += (rect.w - metrics.width) * 0.5f; break;
        case HAlign::Right:  x += rect.w - metrics.width; break;
        case HAlign::Left:   break;
    }
    switch (v) {
        case VAlign::Middle: y += (rect.h - metrics.height) * 0.5f; break;
        case VAlign::Bottom: y += rect.h - metrics.height; break;
        case VAlign::Top:    break;
    }

    // 整数像素对齐，避免 1px 中文横画落在小数扫描线上发虚；经典点阵宋体在 1x DPI 下启用 GDI 点阵渲染
    const D2D1_POINT_2F origin{std::floor(x + 0.5f), std::floor(y + 0.5f)};
    const bool use_gdi_bitmap =
        scale_ <= 1.05f && run.style != nullptr &&
        is_classic_bitmap_cjk_font(run.style->font_family_utf8, run.style->size);
    if (use_gdi_bitmap) {
        ctx_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_ALIASED);
        if (auto* rp = backend_.gdi_aliased_params()) ctx_->SetTextRenderingParams(rp);
    }
    ctx_->DrawTextLayout(origin, layout, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    if (use_gdi_bitmap) {
        ctx_->SetTextRenderingParams(nullptr);
        ctx_->SetTextAntialiasMode(offscreen_ ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE
                                              : D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    }
}

void D2DSurface::draw_edit_line(const TextRun& run, const RectF& rect, Color color) {
    if (ctx_ == nullptr || !set_brush(color)) return;
    IDWriteTextLayout* layout = backend_.text_layout(run, 1.0e6f);
    if (layout == nullptr) return;
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) return;
    const float x = std::floor(rect.x + 0.5f);
    const float y = std::floor(rect.y + (rect.h - metrics.height) * 0.5f + 0.5f);
    const bool use_gdi_bitmap =
        scale_ <= 1.05f && run.style != nullptr &&
        is_classic_bitmap_cjk_font(run.style->font_family_utf8, run.style->size);
    if (use_gdi_bitmap) {
        ctx_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_ALIASED);
        if (auto* rp = backend_.gdi_aliased_params()) ctx_->SetTextRenderingParams(rp);
    }
    ctx_->DrawTextLayout(D2D1_POINT_2F{x, y}, layout, brush_.Get(),
                         D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    if (use_gdi_bitmap) {
        ctx_->SetTextRenderingParams(nullptr);
        ctx_->SetTextAntialiasMode(offscreen_ ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE
                                              : D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    }
}

bool D2DSurface::draw_text_weighted(const TextRun& run, const RectF& rect, Color c, HAlign h,
                                    VAlign v, int32_t weight) {
    if (ctx_ == nullptr || !set_brush(c) || run.text == nullptr || run.style == nullptr) {
        draw_text(run, rect, c, h, v);
        return false;
    }
    IDWriteTextLayout* cached = backend_.text_layout(run, rect.w);
    if (cached == nullptr) return false;
    const DWRITE_FONT_WEIGHT w = static_cast<DWRITE_FONT_WEIGHT>(std::clamp(weight, 100, 950));
    const DWRITE_TEXT_RANGE all{0u, static_cast<UINT32>(run.text->utf16_len())};
    cached->SetFontWeight(w, all);
    DWRITE_TEXT_METRICS metrics{};
    if (SUCCEEDED(cached->GetMetrics(&metrics))) {
        float x = rect.x;
        float y = rect.y;
        switch (h) {
            case HAlign::Center: x += (rect.w - metrics.width) * 0.5f; break;
            case HAlign::Right:  x += rect.w - metrics.width; break;
            case HAlign::Left:   break;
        }
        switch (v) {
            case VAlign::Middle: y += (rect.h - metrics.height) * 0.5f; break;
            case VAlign::Bottom: y += rect.h - metrics.height; break;
            case VAlign::Top:    break;
        }
        const bool use_gdi_bitmap =
            scale_ <= 1.05f && w <= DWRITE_FONT_WEIGHT_REGULAR &&
            is_classic_bitmap_cjk_font(run.style->font_family_utf8, run.style->size);
        if (use_gdi_bitmap) {
            ctx_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_ALIASED);
            if (auto* rp = backend_.gdi_aliased_params()) ctx_->SetTextRenderingParams(rp);
        }
        ctx_->DrawTextLayout(D2D1_POINT_2F{std::floor(x + 0.5f), std::floor(y + 0.5f)},
                             cached, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        if (use_gdi_bitmap) {
            ctx_->SetTextRenderingParams(nullptr);
            ctx_->SetTextAntialiasMode(offscreen_ ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE
                                                  : D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        }
    }
    cached->SetFontWeight(DWRITE_FONT_WEIGHT_REGULAR, all);
    return true;
}

bool D2DSurface::draw_text_effect(const TextRun& run, const RectF& rect, HAlign h, VAlign v,
                                  const TextEffectStyle& fx) {
    if (ctx_ == nullptr || run.text == nullptr || run.style == nullptr || run.text->empty()) {
        return false;
    }
    TextStyle st = *run.style;
    if (fx.size_pt > 0.0f) st.size = fx.size_pt;
    if (fx.weight > 0) st.weight = std::clamp(fx.weight, 100, 900);
    if (fx.italic) st.italic = true;
    const TextRun erun{run.text, &st};
    IDWriteTextLayout* layout = backend_.text_layout(erun, rect.w);
    if (layout == nullptr) return false;
    DWRITE_TEXT_METRICS m{};
    if (FAILED(layout->GetMetrics(&m))) return false;
    float x = rect.x;
    float y = rect.y;
    switch (h) {
        case HAlign::Center: x += (rect.w - m.width) * 0.5f; break;
        case HAlign::Right:  x += rect.w - m.width; break;
        case HAlign::Left:   break;
    }
    switch (v) {
        case VAlign::Middle: y += (rect.h - m.height) * 0.5f; break;
        case VAlign::Bottom: y += rect.h - m.height; break;
        case VAlign::Top:    break;
    }
    auto draw_at = [&](float ox, float oy, Color c) {
        if (c.a == 0 || !set_brush(c)) return;
        ctx_->DrawTextLayout(D2D1::Point2F(x + ox, y + oy), layout, brush_.Get(),
                             D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    };
    if (fx.kind == 1) {
        const float r = std::max(1.0f, fx.stroke_width * 0.6f);
        const Color sc = fx.stroke.a > 0 ? fx.stroke : Color{32, 36, 44, 255};
        for (int k = 0; k < 8; ++k) {
            const float a = static_cast<float>(k) * 0.78539816f;
            draw_at(std::cos(a) * r, std::sin(a) * r, sc);
        }
        draw_at(0.0f, 0.0f, fx.fill);
    } else if (fx.kind == 2) {
        draw_at(fx.shadow_dx, fx.shadow_dy, fx.shadow);
        draw_at(0.0f, 0.0f, fx.fill);
    } else if (fx.kind == 3) {
        const int32_t steps = std::clamp(fx.extrude_steps > 0 ? fx.extrude_steps : 5, 1, 20);
        for (int32_t k = steps; k >= 1; --k) {
            const float f = static_cast<float>(k) * 0.7f;
            draw_at(f * (fx.shadow_dx != 0.0f ? fx.shadow_dx : 1.0f),
                    f * (fx.shadow_dy != 0.0f ? fx.shadow_dy : 1.0f), fx.shadow);
        }
        draw_at(0.0f, 0.0f, fx.fill);
    } else if (fx.kind == 4) {
        draw_at(fx.shadow_dx, fx.shadow_dy, fx.shadow);
        D2D1_GRADIENT_STOP stops[2] = {{0.0f, to_d2d(fx.fill)}, {1.0f, to_d2d(fx.fill_end)}};
        ComPtr<ID2D1GradientStopCollection> coll;
        ComPtr<ID2D1LinearGradientBrush> gb;
        if (ctx_ && backend_.check_device_result(ctx_->CreateGradientStopCollection(stops, 2, &coll)) &&
            backend_.check_device_result(ctx_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y),
                                                    D2D1::Point2F(x + m.width, y + m.height)),
                coll.Get(), &gb))) {
            ctx_->DrawTextLayout(D2D1::Point2F(x, y), layout, gb.Get(),
                                 D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        } else {
            draw_at(0.0f, 0.0f, fx.fill);
        }
    } else if (fx.kind == 5 || fx.kind == 6) {
        const Color hi{255, 255, 255, 230};
        const Color lo = fx.shadow.a > 0 ? fx.shadow : Color{40, 48, 60, 210};
        draw_at(-1.1f, -1.1f, fx.kind == 5 ? hi : lo);
        draw_at(1.1f, 1.1f, fx.kind == 5 ? lo : hi);
        draw_at(0.0f, 0.0f, fx.fill);
    } else {
        draw_at(0.0f, 0.0f, fx.fill);
    }
    return true;
}

} // namespace alg::d2d_detail
