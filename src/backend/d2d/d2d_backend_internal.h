// Internal declarations shared by the Windows Direct2D backend translation units.
#pragma once

#include "backend/backend.h"

#include <windows.h>

#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <d2d1effects.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace alg::d2d_detail {

using Microsoft::WRL::ComPtr;

// 内联标准 Direct2D 1.1 内置特效 CLSID，无需额外链接 dxguid.lib
inline constexpr GUID kClsidD2DGaussianBlur = {
    0x1feb6d69, 0x2fe6, 0x4ac9, {0x8c, 0x58, 0x1d, 0x7f, 0x93, 0xe7, 0xa6, 0xa5}};
inline constexpr GUID kClsidD2DColorMatrix = {
    0x921f03d6, 0x641c, 0x47df, {0x85, 0x2d, 0xb4, 0xbb, 0x61, 0x53, 0xae, 0x11}};
inline constexpr GUID kClsidD2DShadow = {
    0xc67ea361, 0x1863, 0x4e69, {0x89, 0xdb, 0x69, 0x5d, 0x3e, 0x9a, 0x5b, 0x6b}};

static_assert(sizeof(wchar_t) == sizeof(char16_t), "Windows 上 wchar_t 必须是 16 位");

/// UTF-16（内核边界类型）→ Windows WCHAR：Windows 上两者同宽同序，直接视图转换
inline const wchar_t* as_wide(const char16_t* s) noexcept {
    return reinterpret_cast<const wchar_t*>(s);
}

/// AlGUI 和 D2D1_COLOR_F 均使用非预乘 RGBA。通道值只需归一化到 [0, 1]，
/// 提前乘 alpha 会让 D2D 在混合时再次衰减半透明颜色。
inline D2D1_COLOR_F to_d2d(Color c) noexcept {
    return D2D1::ColorF(static_cast<float>(c.r) / 255.0f,
                        static_cast<float>(c.g) / 255.0f,
                        static_cast<float>(c.b) / 255.0f,
                        static_cast<float>(c.a) / 255.0f);
}

inline D2D1_RECT_F to_d2d(const RectF& r) noexcept {
    return D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h);
}

std::wstring widen_utf8(std::string_view utf8);
std::string narrow_utf8(std::wstring_view wide);
uint64_t hash_bytes(std::string_view s) noexcept;
uint64_t hash_mix(uint64_t h, uint64_t v) noexcept;
bool is_classic_bitmap_cjk_font(std::string_view family_utf8, float size_px) noexcept;

#ifdef ALGUI_D2D_RECOVERY_TEST
void    note_test_bitmap_upload() noexcept;
HRESULT take_test_draw_error() noexcept;
HRESULT take_test_readback_error() noexcept;
#endif

class D2DBackend;

// 位图随设备重建。自持一份紧密排列的 32bppPBGRA，不能依赖原路径或调用方的缓冲区。
class D2DImage final : public Image {
public:
    D2DImage(D2DBackend& owner, UINT w, UINT h, std::unique_ptr<BYTE[]> pixels)
        : owner_(owner), width_(w), height_(h), pixels_(std::move(pixels)) {}

    SizeF size() const noexcept override {
        return {static_cast<float>(width_), static_cast<float>(height_)};
    }

private:
    friend class D2DBackend;
    D2DBackend& owner_;
    UINT width_, height_;
    std::unique_ptr<BYTE[]> pixels_;
    mutable ComPtr<ID2D1Bitmap1> bitmap_;
};

// 表面：同时实现 Surface（生命周期）与 Canvas（绘制），窗口/离屏共用
class D2DSurface final : public Surface, public Canvas {
public:
    D2DSurface(D2DBackend& backend, void* native_window, int w, int h);
    ~D2DSurface() override;

    D2DSurface(const D2DSurface&) = delete;
    D2DSurface& operator=(const D2DSurface&) = delete;

    // Surface
    bool  resize(int w, int h) override;
    SizeF size() const override { return SizeF{static_cast<float>(width_), static_cast<float>(height_)}; }
    void  set_scale(float scale) override { scale_ = (scale > 0.1f) ? scale : 1.0f; }
    float scale() const override { return scale_; }
    void  begin() override;
    Canvas& canvas() override { return *this; }
    void  end() override;
    void  present() override;
    void  present_region(const RectF& region) override;
    bool  save_png(const std::string& path_utf8) override;

    // Canvas
    void  clear(Color c) override;
    void  fill_rect(const RectF& r, Color c) override;
    void  fill_round_rect(const RectF& r, float radius, Color c) override;
    void  stroke_rect(const RectF& r, Color c, float width) override;
    void  stroke_round_rect(const RectF& r, float radius, Color c, float width) override;
    void  fill_round_rect_gradient(const RectF& r, float radius, Color begin, Color end,
                                   bool horizontal) override;
    void  fill_round_rect_gradient_stops(const RectF& r, float radius, const float* positions,
                                         const Color* colors, int32_t n_stops, float x0, float y0,
                                         float x1, float y1, bool extend_wrap) override;
    void  fill_ellipse(const RectF& r, Color c) override;
    void  fill_ellipse_gradient(const RectF& r, Color inner, Color outer) override;
    void  fill_ring_sector(const RectF& r, float r_in, float start_deg, float sweep_deg,
                           Color c) override;
    void  fill_polygon(const PointF* points, int count, Color c) override;
    void  fill_path(const PathCmd* cmds, int32_t count, Color c, FillRule rule) override;
    void  stroke_path(const PathCmd* cmds, int32_t count, Color c,
                      const PathStrokeStyle& style) override;
    void  push_clip_path(const PathCmd* cmds, int32_t count, FillRule rule) override;
    void  push_clip_rect(const RectF& r) override;
    void  push_clip_round_rect(const RectF& r, float radius) override;
    void  pop_clip() override;
    void  push_translation(float x, float y) override;
    void  pop_translation() override;
    void  push_rotation(float angle_deg, float cx, float cy) override;
    void  pop_rotation() override;
    void  push_scale(float sx, float sy, float cx, float cy) override;
    void  pop_scale() override;
    void  push_skew(float skew_x, float skew_y, float cx, float cy) override;
    void  pop_skew() override;
    void  push_perspective_3d(const Transform3D& desc) override;
    void  push_matrix_44(const float row_major_16[16]) override;
    void  pop_transform() override;
    void  push_opacity(float alpha, const RectF* bounds) override;
    void  push_filter_layer(const RectF* bounds, const LayerFilterStyle& filter) override;
    void  pop_layer() override;
    void  draw_round_rect_shadow(const RectF& r, float radius, float dx, float dy,
                                 float blur_sigma, float spread, Color c) override;
    void  stroke_round_rect_gradient(const RectF& r, float radius, float width,
                                     const float* positions, const Color* colors, int32_t n_stops,
                                     float angle_deg, float glow_sigma) override;
    void  stroke_round_rect_sweep(const RectF& r, float radius, float width,
                                  const float* positions, const Color* colors, int32_t n_stops,
                                  float angle_deg, float glow_sigma) override;
    SizeF measure_text(const TextRun& run, float max_width) override;
    TextLineMetrics measure_text_lines(const TextRun& run, float max_width) override;
    std::vector<int32_t> text_line_starts(const TextRun& run, float max_width) override;
    void  draw_text(const TextRun& run, const RectF& rect, Color c, HAlign h, VAlign v) override;
    void  draw_edit_line(const TextRun& run, const RectF& rect, Color color) override;
    bool  draw_text_weighted(const TextRun& run, const RectF& rect, Color c, HAlign h, VAlign v,
                             int32_t weight) override;
    bool  draw_text_effect(const TextRun& run, const RectF& rect, HAlign h, VAlign v,
                           const TextEffectStyle& fx) override;
    void  draw_image(const Image& image, const RectF& dst, uint8_t opacity) override;
    void  draw_image_rect(const Image& image, const RectF& dst, const RectF& src,
                          uint8_t opacity) override;

private:
    friend class D2DBackend;
    void discard_device_resources();
    bool create_target_texture();          ///< 窗口与离屏共用的渲染目标
    bool create_encoding_bitmap();         ///< 仅离屏：PNG 编码与 CPU 回读用
    bool map_staging(D3D11_MAPPED_SUBRESOURCE& mapped);   ///< GPU → CPU 回读
    void unmap_staging();
    void present_physical(const RectF& region);
    bool set_brush(Color c);

    D2DBackend&                  backend_;
    ComPtr<ID2D1DeviceContext>   ctx_;
    ComPtr<ID2D1Bitmap1>         target_;
    ComPtr<ID3D11Texture2D>      texture_;    ///< 渲染目标纹理（窗口/离屏都是它）
    ComPtr<ID3D11Texture2D>      staging_;    ///< 回读用暂存纹理（复用）
    ComPtr<IWICBitmap>           wic_;        ///< 仅离屏：PNG 编码源
    std::vector<uint8_t>         present_buffer_;   ///< 呈现用：按行打包的连续缓冲
    ComPtr<ID2D1SolidColorBrush> brush_;
    /// 记录矩形裁剪、圆角图层与离屏滤镜图层的压栈顺序。弹出时须按后进先出选择对应 API。
    struct FilterLayerEntry {
        ComPtr<ID2D1DeviceContext>   prev_ctx;
        ComPtr<ID2D1SolidColorBrush> prev_brush;
        ComPtr<ID2D1CommandList>     cmd_list;
        LayerFilterStyle             filter{};
        D2D1_MATRIX_3X2_F            saved_xf{};
    };
    static constexpr int kMaxClipDepth = 32;
    uint8_t                        clip_kinds_[kMaxClipDepth] = {};
    ComPtr<ID2D1Geometry>          clip_geoms_[kMaxClipDepth];
    D2D1_RECT_F                    clip_rects_[kMaxClipDepth] = {};
    D2D1_MATRIX_3X2_F              clip_xfs_[kMaxClipDepth] = {};
    float                          clip_opacities_[kMaxClipDepth] = {};
    int                            clip_depth_ = 0;
    ComPtr<ID2D1Bitmap1>           backdrop_bmp_;
    int                            backdrop_w_ = 0;
    int                            backdrop_h_ = 0;
    std::vector<FilterLayerEntry>  filter_stack_;
    void*                        window_ = nullptr;    ///< 窗口表面的 HWND（离屏为 null）
    bool                         offscreen_ = false;
    bool                         drawing_ = false;
    HRESULT                      last_hr_ = S_OK;      // 最近一次 BeginDraw/EndDraw 的结果
    int                          width_ = 0;
    int                          height_ = 0;
    float                        scale_ = 1.0f;
    std::vector<D2D1_MATRIX_3X2_F> transform_stack_;
};

// 后端：设备与资源缓存
class D2DBackend final : public RenderBackend {
public:
    bool     edit_line_positions(const TextRun& run, const size_t* offsets, size_t count,
                                 float* positions) override;
    bool     init(std::string& err) override;
    void     shutdown() override;
    uint64_t device_generation() const noexcept override { return generation_; }
    Surface* create_window_surface(void* native_window, int w, int h) override;
    Surface* create_offscreen_surface(int w, int h) override;
    void     destroy_surface(Surface* s) override;
    Image*   load_image_from_file(const std::string& utf8_path, std::string& err) override;
    Image*   load_image_from_memory(const void* data, size_t size, std::string& err) override;
    Image*   create_image_bgra(int32_t width, int32_t height, const void* bgra_pixels,
                               int32_t stride, std::string& err) override;
    void     destroy_image(Image* image) override;
    int32_t  font_family_count() override;
    bool     font_family_at(int32_t index, FontFamilyInfo& out) override;
    Capabilities capabilities() const override;

    ID2D1Device*             device() const noexcept { return device_.d2d.Get(); }
    ID2D1Factory1*           factory() const noexcept { return d2d_factory_.Get(); }
    ID3D11Device*            d3d_device() const noexcept { return device_.d3d.Get(); }
    ID3D11DeviceContext*     d3d_context() const noexcept { return device_.context.Get(); }
    IDWriteFactory*          dwrite() const noexcept { return dwrite_.Get(); }
    IDWriteRenderingParams*  gdi_aliased_params() const noexcept { return gdi_aliased_params_.Get(); }
    IWICImagingFactory*      wic() const noexcept { return wic_.Get(); }

    IDWriteTextFormat* text_format(const TextStyle& style);
    IDWriteTextLayout* text_layout(const TextRun& run, float max_width);

private:
    friend class D2DSurface;
    bool create_device(D3D_DRIVER_TYPE driver);
    bool ensure_device();
    bool check_device_result(HRESULT hr);
    Image* cache_image(UINT width, UINT height, std::unique_ptr<BYTE[]> pixels, std::string& err);
    ID2D1Bitmap1* bitmap_for(const D2DImage& image);
    Image* wrap_wic_source(IWICBitmapSource* source, std::string& err);
    /// 惰性建系统字体族快照（见 `font_family_count` 上方那段说明）
    void   ensure_font_families();

    struct Device {
        ComPtr<ID3D11Device> d3d;
        ComPtr<ID3D11DeviceContext> context;
        ComPtr<ID2D1Device> d2d;
        ComPtr<ID2D1DeviceContext> loader;
        bool hardware = false;
    } device_;
    uint64_t generation_ = 0;
    unsigned consecutive_losses_ = 0;
    std::unordered_set<D2DSurface*> surfaces_;
    std::unordered_set<D2DImage*> images_;
    ComPtr<ID2D1Factory1>           d2d_factory_;
    ComPtr<IDWriteFactory>          dwrite_;
    ComPtr<IDWriteRenderingParams>  gdi_aliased_params_;
    ComPtr<IWICImagingFactory>      wic_;

    std::unordered_map<uint64_t, ComPtr<IDWriteTextFormat>> formats_;
    std::unordered_map<uint64_t, ComPtr<IDWriteTextLayout>> layouts_;

    /// 系统字体族在首次查询时枚举并缓存。运行时安装或移除字体不会更新这份快照。
    std::vector<FontFamilyInfo> font_families_;
    bool                        font_families_loaded_ = false;
};

} // namespace alg::d2d_detail
