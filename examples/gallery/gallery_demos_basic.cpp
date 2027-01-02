// ============================================================================
//  AlGUI 控件画廊：基础输入 / 选择容器 / 导航布局（24 个独立交互子窗）
//  每个子窗均自带右侧实时 StyleInspector（前景色/背景色/选中色/边框默认与焦点色/圆角/字号等）
// ============================================================================
#include "gallery_common.h"

namespace gallery {
namespace {

int32_t copy_str_out(const std::string& s, char* buf, int32_t cap) {
    const int32_t n = static_cast<int32_t>(s.size());
    if (buf != nullptr && cap > 0) {
        const int32_t take = std::min(n, cap - 1);
        if (take > 0) std::memcpy(buf, s.data(), static_cast<size_t>(take));
        buf[take] = '\0';
    }
    return n;
}

// ---------------------------------------------------------------------------
// 1. 按钮与开关
// ---------------------------------------------------------------------------
void demo_buttons(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "三态按钮 / 可选中按钮 / 开关（点击右侧配置面板实时改色）", 12.5f,
               rgba(51, 65, 85), 600);
    struct St : DemoStateBase { int clicks = 0; alg_widget lbl = 0; alg_widget sw = 0; };
    auto st = std::make_unique<St>();
    auto* p = st.get();

    alg_widget b1 = make_btn(ctx.root, s.x, s.y + 30, 146, 38, "主操作按钮",
                             rgba(37, 99, 235), rgba(255, 255, 255), 8.0f);
    alg_widget b2 = make_btn(ctx.root, s.x + 160, s.y + 30, 146, 38, "次级按钮",
                             rgba(241, 245, 249), rgba(30, 41, 59), 8.0f);
    alg_widget b3 = make_btn(ctx.root, s.x + 320, s.y + 30, 146, 38, "可选中按钮",
                             rgba(238, 242, 248), rgba(30, 41, 59), 8.0f);
    alg_button_set_checkable(b3, 1);
    alg_button_set_checked(b3, 1);
    alg_widget_set_style_color(b3, ALG_STYLE_BACKGROUND, rgba(22, 163, 74), ALG_STATE_CHECKED);
    alg_widget_set_style_color(b3, ALG_STYLE_TEXT_COLOR, rgba(255, 255, 255), ALG_STATE_CHECKED);

    alg_widget b4 = make_btn(ctx.root, s.x, s.y + 84, 220, 42, "渐变高亮按钮（带圆角与按压位移）",
                             rgba(79, 70, 229), rgba(255, 255, 255), 10.0f);
    alg_widget_set_style_color(b4, ALG_STYLE_GRADIENT_START, rgba(59, 130, 246), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(b4, ALG_STYLE_GRADIENT_END, rgba(139, 92, 246), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(b4, ALG_STYLE_GRADIENT_AXIS, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(b4, ALG_STYLE_PRESS_OFFSET_Y, 1.5f, ALG_STYLE_ANY_STATE);

    make_label(ctx.root, s.x, s.y + 148, 240, 20, "平滑动画开关（algui.switch）：", 12.0f,
               rgba(71, 85, 105), 600);
    const alg_rect sw1_r{s.x, s.y + 174, 52, 28};
    alg_widget sw1 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_SWITCH, &sw1_r);
    algui_switch_set_on(sw1, 1);
    const alg_rect sw2_r{s.x + 70, s.y + 174, 52, 28};
    alg_widget sw2 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_SWITCH, &sw2_r);
    algui_switch_set_on(sw2, 0);
    p->sw = sw1;

    p->lbl = make_label(ctx.root, s.x, s.y + 224, s.w, 24, "点击次数：0", 12.5f, rgba(37, 99, 235), 600);
    auto on_clk = [](alg_widget, void* u) {
        auto* q = static_cast<St*>(u);
        ++q->clicks;
        char b[64];
        std::snprintf(b, sizeof(b), "按钮已触发！累计点击：%d 次", q->clicks);
        alg_widget_set_text(q->lbl, b);
    };
    alg_button_on_click(b1, on_clk, p);
    alg_button_on_click(b2, on_clk, p);
    alg_button_on_click(b3, on_clk, p);
    alg_button_on_click(b4, on_clk, p);

    ctx.inspector.targets = {b1, b2, b3, b4, sw1, sw2};
    ctx.inspector.add_category("颜色配置");
    ctx.inspector.add_color("默认背景色", ALG_STYLE_BACKGROUND, rgba(37, 99, 235), ALG_STATE_NORMAL);
    ctx.inspector.add_color("悬停背景色", ALG_STYLE_BACKGROUND, rgba(29, 78, 216), ALG_STATE_HOVER);
    ctx.inspector.add_color("按下背景色", ALG_STYLE_BACKGROUND, rgba(30, 64, 175), ALG_STATE_PRESSED);
    ctx.inspector.add_color("选中背景色", ALG_STYLE_BACKGROUND, rgba(22, 163, 74), ALG_STATE_CHECKED);
    ctx.inspector.add_color("前景色/文字色", ALG_STYLE_TEXT_COLOR, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    ctx.inspector.add_color("边框默认色", ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STATE_NORMAL);
    ctx.inspector.add_color("边框焦点色", ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);
    ctx.inspector.add_color("开关手柄色", ALGUI_STYLE_THUMB_COLOR, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    ctx.inspector.add_category("几何与状态");
    ctx.inspector.add_number("圆角半径", ALG_STYLE_BORDER_RADIUS, 8.0f, 0.0f, 24.0f);
    ctx.inspector.add_number("边框宽度", ALG_STYLE_BORDER_WIDTH, 1.0f, 0.0f, 5.0f);
    ctx.inspector.add_number("字号(pt)", ALG_STYLE_FONT_SIZE, 12.0f, 9.0f, 24.0f);
    ctx.inspector.add_number("开关动画(ms)", ALGUI_STYLE_SWITCH_DURATION, 160.0f, 0.0f, 600.0f);
    ctx.inspector.add_enabled(true);
    ctx.demo_state = std::move(st);
}

// ---------------------------------------------------------------------------
// 2. 图标按钮 / 五态图片按钮 / 九宫格拉伸
// ---------------------------------------------------------------------------
void demo_icon_image_buttons(SubWindowCtx& ctx, alg_engine eng, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "图标按钮（左/右/上排）+ 五态图片按钮（程序化精灵图 + 九宫格）",
               12.5f, rgba(51, 65, 85), 600);
    alg_image ico1 = make_procedural_icon(eng, rgba(59, 130, 246), rgba(37, 99, 235), 0);
    alg_image ico2 = make_procedural_icon(eng, rgba(16, 185, 129), rgba(5, 150, 105), 1);
    alg_image ico3 = make_procedural_icon(eng, rgba(245, 158, 11), rgba(217, 119, 6), 2);
    alg_image nine = make_procedural_nine_slice(eng);
    ctx.owned_images.push_back(ico1);
    ctx.owned_images.push_back(ico2);
    ctx.owned_images.push_back(ico3);
    ctx.owned_images.push_back(nine);

    const alg_rect r1{s.x, s.y + 32, 150, 40};
    alg_widget ib1 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_ICON_BUTTON, &r1);
    style_cjk(ib1, 12.5f);
    alg_widget_set_text(ib1, "左图标按钮");
    algui_icon_button_set_icon(ib1, ico1);
    algui_icon_button_set_icon_align(ib1, ALGUI_ICON_LEFT);
    algui_icon_button_set_bg(ib1, ALG_STATE_NORMAL, rgba(239, 246, 255));
    algui_icon_button_set_bg(ib1, ALG_STATE_HOVER, rgba(219, 234, 254));
    algui_icon_button_set_fg(ib1, ALG_STATE_NORMAL, rgba(30, 58, 138));
    algui_icon_button_set_radius(ib1, 8.0f);

    const alg_rect r2{s.x + 164, s.y + 32, 150, 40};
    alg_widget ib2 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_ICON_BUTTON, &r2);
    style_cjk(ib2, 12.5f);
    alg_widget_set_text(ib2, "右图标按钮");
    algui_icon_button_set_icon(ib2, ico2);
    algui_icon_button_set_icon_align(ib2, ALGUI_ICON_RIGHT);
    algui_icon_button_set_bg(ib2, ALG_STATE_NORMAL, rgba(236, 253, 245));
    algui_icon_button_set_bg(ib2, ALG_STATE_HOVER, rgba(209, 250, 229));
    algui_icon_button_set_fg(ib2, ALG_STATE_NORMAL, rgba(6, 95, 70));
    algui_icon_button_set_radius(ib2, 8.0f);

    const alg_rect r3{s.x + 328, s.y + 32, 120, 74};
    alg_widget ib3 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_ICON_BUTTON, &r3);
    style_cjk(ib3, 12.0f);
    alg_widget_set_text(ib3, "上图标大卡");
    algui_icon_button_set_icon(ib3, ico3);
    algui_icon_button_set_icon_align(ib3, ALGUI_ICON_TOP);
    algui_icon_button_set_icon_size(ib3, 26.0f);
    algui_icon_button_set_bg(ib3, ALG_STATE_NORMAL, rgba(255, 251, 235));
    algui_icon_button_set_bg(ib3, ALG_STATE_HOVER, rgba(254, 243, 199));
    algui_icon_button_set_fg(ib3, ALG_STATE_NORMAL, rgba(146, 64, 14));
    algui_icon_button_set_radius(ib3, 10.0f);

    make_label(ctx.root, s.x, s.y + 126, s.w, 20, "九宫格图片按钮（algui.image_button，四角不拉伸）：",
               12.0f, rgba(71, 85, 105), 600);
    const alg_rect im1_r{s.x, s.y + 154, 210, 44};
    alg_widget imb1 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_IMAGE_BUTTON, &im1_r);
    style_cjk(imb1, 13.0f);
    alg_widget_set_text(imb1, "九宫格自适应按钮（窄）");
    algui_image_button_set_image(imb1, ALG_STATE_NORMAL, nine);
    algui_image_button_set_nine_margins(imb1, 10.0f, 10.0f, 10.0f, 10.0f);
    algui_image_button_set_text_color(imb1, rgba(255, 255, 255), rgba(200, 200, 200));

    const alg_rect im2_r{s.x, s.y + 210, 380, 62};
    alg_widget imb2 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_IMAGE_BUTTON, &im2_r);
    style_cjk(imb2, 14.0f);
    alg_widget_set_text(imb2, "九宫格自适应按钮（宽大拉伸四角保持锐利）");
    algui_image_button_set_image(imb2, ALG_STATE_NORMAL, nine);
    algui_image_button_set_nine_margins(imb2, 10.0f, 10.0f, 10.0f, 10.0f);
    algui_image_button_set_text_color(imb2, rgba(255, 255, 255), rgba(200, 200, 200));

    ctx.inspector.targets = {ib1, ib2, ib3};
    ctx.inspector.add_common_appearance(rgba(239, 246, 255), rgba(30, 58, 138));
    ctx.inspector.add_category("图标布局");
    ctx.inspector.add_custom_enum("图标方位", "切换左/右/上图标排版", "左侧\n右侧\n顶部", 0,
        [](const std::vector<alg_widget>& ts, int32_t idx) {
            const int32_t aligns[3] = {ALGUI_ICON_LEFT, ALGUI_ICON_RIGHT, ALGUI_ICON_TOP};
            for (auto w : ts) {
                algui_icon_button_set_icon_align(w, aligns[idx % 3]);
                alg_widget_invalidate(w);
            }
        });
    ctx.inspector.add_custom_int("图标尺寸", "图标边长 px (12..36)", 20, 12, 36,
        [](const std::vector<alg_widget>& ts, int32_t v) {
            for (auto w : ts) { algui_icon_button_set_icon_size(w, static_cast<float>(v)); alg_widget_invalidate(w); }
        });
    ctx.inspector.add_enabled(true);
}

// ---------------------------------------------------------------------------
// 3. 分体按钮（带底部实时色带/线型条）
// ---------------------------------------------------------------------------
void demo_split_button(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "分体按钮（主区即时应用 / 右侧箭头展开下拉选择器）",
               12.5f, rgba(51, 65, 85), 600);
    struct St : DemoStateBase { alg_widget log = 0; int main_cnt = 0; int drop_cnt = 0; };
    auto st = std::make_unique<St>();
    auto* p = st.get();

    const alg_rect r1{s.x, s.y + 36, 152, 40};
    alg_widget sp1 = algui_split_button_create(ctx.root, &r1);
    style_cjk(sp1, 12.5f);
    algui_split_button_set_text(sp1, "字体颜色");
    algui_split_button_set_indicator(sp1, rgba(220, 38, 38), ALGUI_LINE_SOLID);

    const alg_rect r2{s.x + 166, s.y + 36, 152, 40};
    alg_widget sp2 = algui_split_button_create(ctx.root, &r2);
    style_cjk(sp2, 12.5f);
    algui_split_button_set_text(sp2, "双线边框");
    algui_split_button_set_indicator(sp2, rgba(37, 99, 235), ALGUI_LINE_DOUBLE_EQUAL);

    const alg_rect r3{s.x + 332, s.y + 36, 152, 40};
    alg_widget sp3 = algui_split_button_create(ctx.root, &r3);
    style_cjk(sp3, 12.5f);
    algui_split_button_set_text(sp3, "点划连线");
    algui_split_button_set_indicator(sp3, rgba(22, 163, 74), ALGUI_LINE_DASH_DOT);

    p->log = make_label(ctx.root, s.x, s.y + 96, s.w, 24, "主按钮点击 0 次 ｜ 下拉触发 0 次", 12.0f,
                        rgba(37, 99, 235), 600);
    auto on_m = [](alg_widget, void* u) {
        auto* q = static_cast<St*>(u);
        ++q->main_cnt;
        char b[96];
        std::snprintf(b, sizeof(b), "主按钮点击 %d 次 ｜ 下拉触发 %d 次", q->main_cnt, q->drop_cnt);
        alg_widget_set_text(q->log, b);
    };
    auto on_d = [](alg_widget w, void* u) {
        auto* q = static_cast<St*>(u);
        ++q->drop_cnt;
        algui_split_button_set_dropdown_open(w, (q->drop_cnt % 2));
        char b[96];
        std::snprintf(b, sizeof(b), "主按钮点击 %d 次 ｜ 下拉触发 %d 次", q->main_cnt, q->drop_cnt);
        alg_widget_set_text(q->log, b);
    };
    for (auto sp : {sp1, sp2, sp3}) {
        algui_split_button_on_click(sp, on_m, p);
        algui_split_button_on_dropdown(sp, on_d, p);
    }

    ctx.inspector.targets = {sp1, sp2, sp3};
    ctx.inspector.add_category("指示条与外观");
    ctx.inspector.add_custom_color("指示条颜色", "实时修改分体按钮底部样式条颜色", rgba(37, 99, 235),
        [](const std::vector<alg_widget>& ts, alg_color c) {
            for (auto w : ts) { algui_split_button_set_indicator(w, c, ALGUI_LINE_SOLID); alg_widget_invalidate(w); }
        });
    ctx.inspector.add_custom_enum("指示条线型", "切换实线/虚线/双线/点划线",
        "实线\n虚线\n双线\n粗细双线\n点划线", 0,
        [](const std::vector<alg_widget>& ts, int32_t idx) {
            const int32_t ls[5] = {ALGUI_LINE_SOLID, ALGUI_LINE_DASH, ALGUI_LINE_DOUBLE_EQUAL,
                                   ALGUI_LINE_THICK_THIN, ALGUI_LINE_DASH_DOT};
            for (auto w : ts) { algui_split_button_set_indicator(w, rgba(37, 99, 235), ls[idx % 5]); alg_widget_invalidate(w); }
        });
    ctx.inspector.add_common_appearance(rgba(255, 255, 255), rgba(30, 41, 59));
    ctx.inspector.add_enabled(true);
    ctx.demo_state = std::move(st);
}

// ---------------------------------------------------------------------------
// 4. 标签与超链接
// ---------------------------------------------------------------------------
void demo_label_hyperlink(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "文本标签与多链接超链接（支持未访问/悬停/已访问配色与下划线）",
               12.5f, rgba(51, 65, 85), 600);
    alg_widget lbl = make_label(ctx.root, s.x, s.y + 34, s.w, 34,
                                "AlGUI 跨平台渲染：Skia m153 + Direct2D + X11，支持任意字号/字重/前景色定制。",
                                14.0f, rgba(30, 41, 59), 600);
    const alg_rect hr1{s.x, s.y + 84, s.w, 28};
    alg_widget hl1 = algui_hyperlink_create(
        ctx.root, &hr1,
        "阅读 <a href=\"https://algui.dev/docs\">开发文档</a> 或访问 <a href=\"https://algui.dev/api\">纯 C ABI 参考</a>（点击自动变已访问色）");
    style_cjk(hl1, 13.0f);

    const alg_rect hr2{s.x, s.y + 122, s.w, 28};
    alg_widget hl2 = algui_hyperlink_create(
        ctx.root, &hr2,
        "键盘 Tab 聚焦后按 Enter 激活：<a href=\"mailto:dev@algui.dev\">联系研发团队</a> · <a href=\"action://release\">查看更新日志</a>");
    style_cjk(hl2, 13.0f);

    alg_widget hit_lbl = make_label(ctx.root, s.x, s.y + 168, s.w, 24, "尚未点击链接", 12.0f,
                                    rgba(37, 99, 235), 600);
    auto on_act = [](alg_widget, int32_t /*idx*/, const char* url, void* u) {
        std::string msg = std::string("已激活超链接：") + (url ? url : "");
        alg_widget_set_text(alg_widget_from_user(u), msg.c_str());
    };
    algui_hyperlink_on_activate(hl1, on_act, alg_widget_to_user(hit_lbl));
    algui_hyperlink_on_activate(hl2, on_act, alg_widget_to_user(hit_lbl));

    ctx.inspector.targets = {lbl, hl1, hl2};
    ctx.inspector.add_category("超链接与文字配色");
    ctx.inspector.add_color("普通文字前景色", ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59));
    ctx.inspector.add_color("链接常态色", ALGUI_STYLE_HYPERLINK_COLOR, rgba(46, 110, 208));
    ctx.inspector.add_color("链接悬停色", ALGUI_STYLE_HYPERLINK_HOVER_COLOR, rgba(90, 155, 234));
    ctx.inspector.add_color("链接已访问色", ALGUI_STYLE_HYPERLINK_VISITED_COLOR, rgba(122, 90, 200));
    ctx.inspector.add_bool_style("显示下划线", ALGUI_STYLE_HYPERLINK_UNDERLINE, true);
    ctx.inspector.add_bool_style("点击自动置已访问", ALGUI_STYLE_HYPERLINK_AUTO_VISITED, true);
    ctx.inspector.add_number("字号(pt)", ALG_STYLE_FONT_SIZE, 13.0f, 10.0f, 24.0f);
    ctx.inspector.add_enabled(true);
}

// ---------------------------------------------------------------------------
// 5. 单选与复选框
// ---------------------------------------------------------------------------
void demo_check_radio(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "复选框（左右对齐/自定义勾号色）+ 互斥单选框组", 12.5f,
               rgba(51, 65, 85), 600);
    std::vector<alg_widget> all;
    const char* cks[4] = {"启用硬件光栅加速", "自动保存工作区布局", "开启高对比焦点环", "显示调试帧率"};
    for (int i = 0; i < 4; ++i) {
        const alg_rect r{s.x, s.y + 32.0f + i * 32.0f, 220, 26};
        alg_widget ck = alg_widget_create_ex(ctx.root, ALGUI_CLASS_CHECK_BOX, &r);
        style_cjk(ck, 12.5f);
        alg_widget_set_style_color(ck, ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59), ALG_STYLE_ANY_STATE);
        alg_widget_set_text(ck, cks[i]);
        algui_check_box_set_checked(ck, (i % 2 == 0) ? 1 : 0);
        all.push_back(ck);
    }

    const alg_rect gb_r{s.x + 240, s.y + 32, 230, 144};
    alg_widget gb = alg_widget_create_ex(ctx.root, ALGUI_CLASS_GROUP_BOX, &gb_r);
    style_cjk(gb, 12.0f);
    alg_widget_set_style_color(gb, ALG_STYLE_BACKGROUND, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(gb, ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59), ALG_STYLE_ANY_STATE);
    alg_widget_set_text(gb, "渲染方式");
    const char* rds[3] = {"Skia m153（跨平台）", "Direct2D（Win32）", "纯 CPU 离屏测试"};
    for (int i = 0; i < 3; ++i) {
        const alg_rect r{gb_r.x + 16, gb_r.y + 32.0f + i * 32.0f, 196, 26};
        alg_widget rd = alg_widget_create_ex(gb, ALGUI_CLASS_RADIO, &r);
        style_cjk(rd, 12.5f);
        alg_widget_set_style_color(rd, ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59), ALG_STYLE_ANY_STATE);
        alg_widget_set_text(rd, rds[i]);
        algui_radio_set_checked(rd, i == 0 ? 1 : 0);
        all.push_back(rd);
    }

    ctx.inspector.targets = all;
    ctx.inspector.add_category("勾选与外观");
    ctx.inspector.add_color("前景色/文字色", ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59));
    ctx.inspector.add_color("选中填充色", ALG_STYLE_BACKGROUND, rgba(37, 99, 235), ALG_STATE_CHECKED);
    ctx.inspector.add_color("勾号颜色", ALGUI_STYLE_CHECK_COLOR, rgba(255, 255, 255));
    ctx.inspector.add_color("边框默认色", ALG_STYLE_BORDER_COLOR, rgba(110, 116, 130), ALG_STATE_NORMAL);
    ctx.inspector.add_number("方框边长", ALGUI_STYLE_INDICATOR_SIZE, 16.0f, 12.0f, 24.0f);
    ctx.inspector.add_bool_style("勾选框靠右", ALGUI_STYLE_CHECK_SIDE, false);
    ctx.inspector.add_number("字号(pt)", ALG_STYLE_FONT_SIZE, 12.5f, 10.0f, 20.0f);
    ctx.inspector.add_enabled(true);
}

// ---------------------------------------------------------------------------
// 6. 编辑框与选区配色
// ---------------------------------------------------------------------------
void demo_edit_box(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20,
               "选中一些文字，再从右边的属性栏更改选区颜色。",
               12.0f, rgba(30, 58, 138), 700);

    make_label(ctx.root, s.x, s.y + 28, s.w, 18, "1. 焦点单行编辑框（已预选中一段文本，便于实时观察选中前景/背景与焦点边框）：",
               11.5f, rgba(71, 85, 105));
    const alg_rect e1_r{s.x, s.y + 48, s.w, 36};
    alg_widget e1 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_EDIT_BOX, &e1_r);
    style_cjk(e1, 13.5f);
    alg_widget_set_text(e1, "双击选词，或用鼠标拖选一段文字。");
    alg_widget_set_style_color(e1, ALG_STYLE_BACKGROUND, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(e1, ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(e1, ALG_STYLE_BORDER_COLOR, rgba(196, 204, 216), ALG_STATE_NORMAL);
    alg_widget_set_style_color(e1, ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);
    alg_widget_set_style_color(e1, ALGUI_STYLE_SELECTION_COLOR, rgba(191, 219, 254), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(e1, ALGUI_STYLE_SELECTION_TEXT_COLOR, rgba(30, 58, 138), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(e1, ALGUI_STYLE_CARET_COLOR, rgba(37, 99, 235), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(e1, ALG_STYLE_BORDER_RADIUS, 6.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(e1, ALG_STYLE_BORDER_WIDTH, 1.5f, ALG_STYLE_ANY_STATE);
    algui_edit_box_set_selection(e1, 6, 16);

    make_label(ctx.root, s.x, s.y + 94, s.w, 18, "2. 失焦选区降级 + 占位文字（空时可见占位色）：",
               11.5f, rgba(71, 85, 105));
    const alg_rect e2_r{s.x, s.y + 114, s.w * 0.5f - 6, 34};
    alg_widget e2 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_EDIT_BOX, &e2_r);
    style_cjk(e2, 13.0f);
    alg_widget_set_text(e2, "失焦选区降级预览");
    alg_widget_set_style_color(e2, ALG_STYLE_BACKGROUND, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(e2, ALG_STYLE_BORDER_COLOR, rgba(196, 204, 216), ALG_STATE_NORMAL);
    alg_widget_set_style_color(e2, ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);
    alg_widget_set_style_color(e2, ALGUI_STYLE_SELECTION_BLURRED_COLOR, rgba(216, 222, 232), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(e2, ALGUI_STYLE_SELECTION_KEEP_ON_BLUR, 1.0f, ALG_STYLE_ANY_STATE);
    algui_edit_box_set_selection(e2, 2, 6);

    const alg_rect e3_r{s.x + s.w * 0.5f + 6, s.y + 114, s.w * 0.5f - 6, 34};
    alg_widget e3 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_EDIT_BOX, &e3_r);
    style_cjk(e3, 13.0f);
    algui_edit_box_set_placeholder(e3, "请输入搜索关键词（占位文字色可调）");
    alg_widget_set_style_color(e3, ALG_STYLE_BACKGROUND, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(e3, ALG_STYLE_BORDER_COLOR, rgba(196, 204, 216), ALG_STATE_NORMAL);
    alg_widget_set_style_color(e3, ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);
    alg_widget_set_style_color(e3, ALGUI_STYLE_PLACEHOLDER_COLOR, rgba(148, 163, 184), ALG_STYLE_ANY_STATE);

    make_label(ctx.root, s.x, s.y + 158, s.w, 18, "3. 密码掩码框 + 只读可复制框：", 11.5f, rgba(71, 85, 105));
    const alg_rect ep_r{s.x, s.y + 178, s.w * 0.5f - 6, 34};
    alg_widget ep = alg_widget_create_ex(ctx.root, ALGUI_CLASS_EDIT_BOX, &ep_r);
    style_cjk(ep, 13.0f);
    alg_widget_set_text(ep, "AlGUI-2026");
    algui_edit_box_set_password(ep, 1);
    alg_widget_set_style_color(ep, ALG_STYLE_BACKGROUND, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(ep, ALG_STYLE_BORDER_COLOR, rgba(196, 204, 216), ALG_STATE_NORMAL);
    alg_widget_set_style_color(ep, ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);

    const alg_rect er_r{s.x + s.w * 0.5f + 6, s.y + 178, s.w * 0.5f - 6, 34};
    alg_widget er = alg_widget_create_ex(ctx.root, ALGUI_CLASS_EDIT_BOX, &er_r);
    style_cjk(er, 13.0f);
    alg_widget_set_text(er, "只读文本（仍可拖选并 Ctrl+C 复制）");
    algui_edit_box_set_readonly(er, 1);
    alg_widget_set_style_color(er, ALG_STYLE_BACKGROUND, rgba(241, 245, 249), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(er, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STATE_NORMAL);

    make_label(ctx.root, s.x, s.y + 222, s.w, 18, "4. 多行可滚动编辑框（支持软折行 / 目标列记忆 / 滚轮 / 撤销重做）：",
               11.5f, rgba(71, 85, 105));
    const alg_rect em_r{s.x, s.y + 242, s.w, s.h - 248};
    alg_widget em = alg_widget_create_ex(ctx.root, ALGUI_CLASS_EDIT_BOX, &em_r);
    style_cjk(em, 12.5f);
    algui_edit_box_set_multiline(em, 1);
    alg_widget_set_style_color(em, ALG_STYLE_BACKGROUND, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(em, ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(em, ALG_STYLE_BORDER_COLOR, rgba(196, 204, 216), ALG_STATE_NORMAL);
    alg_widget_set_style_color(em, ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);
    alg_widget_set_style_color(em, ALGUI_STYLE_SELECTION_COLOR, rgba(191, 219, 254), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(em, ALGUI_STYLE_SELECTION_TEXT_COLOR, rgba(30, 58, 138), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(em, ALGUI_STYLE_CARET_COLOR, rgba(37, 99, 235), ALG_STYLE_ANY_STATE);
    std::string lines;
    for (int i = 1; i <= 14; ++i) {
        char b[96];
        std::snprintf(b, sizeof(b), "第 %02d 行：AlGUI 多行编辑框支持独立前景/背景/选中色/焦点边框色配置。\n", i);
        lines += b;
    }
    alg_widget_set_text(em, lines.c_str());
    alg_widget_set_focus(e1);

    ctx.inspector.targets = {e1, e2, e3, ep, er, em};
    ctx.inspector.add_category("文字与背景");
    ctx.inspector.add_color("前景色/文字色", ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59));
    ctx.inspector.add_color("背景色", ALG_STYLE_BACKGROUND, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    ctx.inspector.add_color("选中背景色", ALGUI_STYLE_SELECTION_COLOR, rgba(191, 219, 254));
    ctx.inspector.add_color("选中前景色", ALGUI_STYLE_SELECTION_TEXT_COLOR, rgba(30, 58, 138));
    ctx.inspector.add_color("失焦选中背景", ALGUI_STYLE_SELECTION_BLURRED_COLOR, rgba(216, 222, 232));
    ctx.inspector.add_color("失焦选中前景", ALGUI_STYLE_SELECTION_BLURRED_TEXT_COLOR, rgba(51, 65, 85));
    ctx.inspector.add_color("边框默认色", ALG_STYLE_BORDER_COLOR, rgba(196, 204, 216), ALG_STATE_NORMAL);
    ctx.inspector.add_color("边框焦点色", ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);
    ctx.inspector.add_color("光标颜色", ALGUI_STYLE_CARET_COLOR, rgba(37, 99, 235));
    ctx.inspector.add_color("占位文字色", ALGUI_STYLE_PLACEHOLDER_COLOR, rgba(148, 163, 184));
    ctx.inspector.add_category("几何与排版");
    ctx.inspector.add_number("圆角半径", ALG_STYLE_BORDER_RADIUS, 6.0f, 0.0f, 20.0f);
    ctx.inspector.add_number("边框宽度", ALG_STYLE_BORDER_WIDTH, 1.5f, 0.0f, 5.0f);
    ctx.inspector.add_number("字号(pt)", ALG_STYLE_FONT_SIZE, 13.0f, 9.0f, 24.0f);
    ctx.inspector.add_number("水平内边距", ALG_STYLE_PADDING_X, 10.0f, 2.0f, 24.0f);
    ctx.inspector.add_category("行为开关");
    ctx.inspector.add_bool_style("只读模式", ALGUI_STYLE_READONLY, false);
    ctx.inspector.add_bool_style("密码掩码", ALGUI_STYLE_PASSWORD, false);
    ctx.inspector.add_bool_style("仅允许数字", ALGUI_STYLE_EDIT_DIGITS_ONLY, false);
    ctx.inspector.add_bool_style("失焦保留选区", ALGUI_STYLE_SELECTION_KEEP_ON_BLUR, true);
    ctx.inspector.add_enabled(true);
}

// ---------------------------------------------------------------------------
// 7. 富文本框（自建文本引擎 + 逐段字号/粗斜体/下划线/前景色）
// ---------------------------------------------------------------------------
void demo_rich_text(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "富文本编辑与段落格式",
               12.5f, rgba(51, 65, 85), 600);
    const alg_rect rr{s.x, s.y + 30, s.w, s.h - 80};
    alg_widget rt = alg_widget_create_ex(ctx.root, ALGUI_CLASS_RICH_TEXT, &rr);
    style_cjk(rt, 13.5f);
    alg_widget_set_style_color(rt, ALG_STYLE_BACKGROUND, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(rt, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STATE_NORMAL);
    alg_widget_set_style_color(rt, ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);
    alg_widget_set_style_number(rt, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(rt, ALG_STYLE_BORDER_RADIUS, 6.0f, ALG_STYLE_ANY_STATE);
    algui_rich_text_set_text(
        rt,
        "项目周会 · 会议纪要\n\n"
        "周三前整理本月的销售数据，按区域汇总。\n"
        "周五下午核对订单状态，向各组发送确认邮件。\n\n"
        "选中一段文字，点击下方按钮即可加粗，再点一次恢复。");
    alg_rich_format_patch heading{};
    heading.has_bold = heading.bold = heading.has_font_size = 1;
    heading.font_size = 20;
    algui_rich_text_range_set_format(rt, 0, sizeof("项目周会 · 会议纪要") - 1, &heading, nullptr, nullptr);

    alg_widget b_bold = make_btn(ctx.root, s.x, s.y + s.h - 38, 100, 30, "粗体开关", rgba(238, 242, 248));
    alg_widget b_blue = make_btn(ctx.root, s.x + 110, s.y + s.h - 38, 110, 30, "插入示例行", rgba(219, 234, 254), rgba(29, 78, 216));
    alg_button_on_click(b_bold, [](alg_widget, void* u) {
        alg_widget w = alg_widget_from_user(u);
        int32_t a = 0, b = 0;
        algui_rich_text_selection(w, &a, &b);
        if (a > b) std::swap(a, b);
        alg_rich_format current{};
        current.struct_size = sizeof(current);
        algui_rich_text_range_get_format(w, a, b, &current);
        alg_rich_format_patch patch{};
        patch.has_bold = 1;
        patch.bold = current.bold != 1;
        algui_rich_text_range_set_format(w, a, b, &patch, nullptr, nullptr);
    }, alg_widget_to_user(rt));
    alg_button_on_click(b_blue, [](alg_widget, void* u) {
        alg_widget w = alg_widget_from_user(u);
        const auto end = algui_rich_text_length(w);
        algui_rich_text_set_selection(w, end, end);
        algui_rich_text_insert(w, "\n下次会议时间待定。");
    }, alg_widget_to_user(rt));

    ctx.inspector.targets = {rt};
    ctx.inspector.add_common_appearance(rgba(255, 255, 255), rgba(30, 41, 59));
    ctx.inspector.add_color("选中背景色", ALGUI_STYLE_SELECTION_COLOR, rgba(191, 219, 254));
    ctx.inspector.add_color("光标颜色", ALGUI_STYLE_CARET_COLOR, rgba(37, 99, 235));
    ctx.inspector.add_enabled(true);
}

// ---------------------------------------------------------------------------
// 8. 数字微调框与热键框
// ---------------------------------------------------------------------------
void demo_number_hotkey(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "数字微调与快捷键录入",
               12.5f, rgba(51, 65, 85), 600);
    make_label(ctx.root, s.x, s.y + 34, 200, 20, "整数范围 [0, 1000]，步长 10：", 12.0f, rgba(71, 85, 105));
    const alg_rect nr1{s.x, s.y + 58, 180, 34};
    alg_widget nb1 = algui_number_box_create(ctx.root, &nr1);
    style_cjk(nb1, 13.0f);
    algui_number_box_set_range(nb1, 0, 1000);
    algui_number_box_set_step(nb1, 10);
    algui_number_box_set(nb1, 240);

    make_label(ctx.root, s.x + 210, s.y + 34, 200, 20, "循环微调 [0, 59]（wrap=1）：", 12.0f, rgba(71, 85, 105));
    const alg_rect nr2{s.x + 210, s.y + 58, 180, 34};
    alg_widget nb2 = algui_number_box_create(ctx.root, &nr2);
    style_cjk(nb2, 13.0f);
    algui_number_box_set_range(nb2, 0, 59);
    algui_number_box_set_wrap(nb2, 1);
    algui_number_box_set(nb2, 45);

    make_label(ctx.root, s.x, s.y + 118, s.w, 20, "全局热键框（聚焦后直接按 Ctrl+Shift+K 等组合键录入）：",
               12.0f, rgba(71, 85, 105));
    const alg_rect hr{s.x, s.y + 144, 260, 36};
    alg_widget hk = algui_hotkey_box_create(ctx.root, &hr);
    style_cjk(hk, 13.0f);
    algui_hotkey_box_set(hk, ALGUI_HOTKEYF_CONTROL | ALGUI_HOTKEYF_SHIFT, 'K');

    alg_widget out = make_label(ctx.root, s.x, s.y + 200, s.w, 24, "当前值：240 ｜ 热键：Ctrl+Shift+K",
                                12.0f, rgba(37, 99, 235), 600);
    algui_number_box_on_change(nb1, [](alg_widget, int32_t v, void* u) {
        char b[64];
        std::snprintf(b, sizeof(b), "数字微调框当前值：%d", v);
        alg_widget_set_text(alg_widget_from_user(u), b);
    }, alg_widget_to_user(out));
    algui_hotkey_box_on_change(hk, [](alg_widget w, int32_t, int32_t, void* u) {
        char t[64]{};
        algui_hotkey_box_text(w, t, sizeof(t));
        std::string msg = std::string("热键已更新：") + t;
        alg_widget_set_text(alg_widget_from_user(u), msg.c_str());
    }, alg_widget_to_user(out));

    ctx.inspector.targets = {nb1, nb2, hk};
    ctx.inspector.add_common_appearance(rgba(255, 255, 255), rgba(30, 41, 59));
    ctx.inspector.add_custom_int("微调步长", "设置数字框每次点击箭头步长", 10, 1, 100,
        [](const std::vector<alg_widget>& ts, int32_t v) {
            if (!ts.empty()) algui_number_box_set_step(ts[0], v);
        });
    ctx.inspector.add_enabled(true);
}

// ---------------------------------------------------------------------------
// 9. IP 地址框与文件路径编辑框
// ---------------------------------------------------------------------------
void demo_ip_edit_file(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "IPv4 地址与文件选择",
               12.5f, rgba(51, 65, 85), 600);
    make_label(ctx.root, s.x, s.y + 34, 240, 20, "IPv4 地址（方向键/小数点自动跳格）：", 12.0f, rgba(71, 85, 105));
    const alg_rect ipr{s.x, s.y + 60, 240, 36};
    alg_widget ip = algui_ip_address_create(ctx.root, &ipr);
    style_cjk(ip, 13.0f);
    const int32_t addr[4] = {192, 168, 1, 108};
    algui_ip_address_set(ip, addr);

    make_label(ctx.root, s.x, s.y + 120, s.w, 20, "文件路径编辑框（algui.edit_file，支持手输与点击 ... 浏览）：",
               12.0f, rgba(71, 85, 105));
    const alg_rect efr{s.x, s.y + 146, s.w, 36};
    alg_widget ef = algui_edit_file_create(ctx.root, &efr);
    style_cjk(ef, 12.5f);
    algui_edit_file_set_path(ef, "README.md");

    alg_widget out = make_label(ctx.root, s.x, s.y + 202, s.w, 24, "当前 IP：192.168.1.108",
                                12.0f, rgba(37, 99, 235), 600);
    algui_ip_address_on_change(ip, [](alg_widget w, const int32_t*, void* u) {
        char b[64];
        std::snprintf(b, sizeof(b), "当前 IP：%d.%d.%d.%d",
                      algui_ip_address_field(w, 0), algui_ip_address_field(w, 1),
                      algui_ip_address_field(w, 2), algui_ip_address_field(w, 3));
        alg_widget_set_text(alg_widget_from_user(u), b);
    }, alg_widget_to_user(out));

    ctx.inspector.targets = {ip, ef};
    ctx.inspector.add_common_appearance(rgba(255, 255, 255), rgba(30, 41, 59));
    ctx.inspector.add_enabled(true);
}

// ---------------------------------------------------------------------------
// 10. 组合框的列表操作与文本编辑
// ---------------------------------------------------------------------------
void demo_combo_box(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20,
               "组合框的列表操作与文本编辑",
               12.0f, rgba(30, 58, 138), 700);

    struct ComboDemoState : DemoStateBase {
        std::vector<std::string> items = {
            "选项 1", "选项 2", "选项 3",
            "Skia 跨平台引擎", "Direct2D 原生渲染", "Linux X11 后端"
        };
        int seq = 7;
        alg_widget cb1 = 0;
        alg_widget cb2 = 0;
        alg_widget cb3 = 0;
        alg_widget log = 0;
        alg_item_model model{};

        void refresh() {
            algui_combo_box_set_model(cb1, &model);
            alg_widget_invalidate(cb1);
        }
    };
    auto st = std::make_unique<ComboDemoState>();
    auto* p = st.get();
    p->model.struct_size = sizeof(alg_item_model);
    p->model.user = p;
    p->model.row_count = [](void* u) -> int32_t {
        return static_cast<int32_t>(static_cast<ComboDemoState*>(u)->items.size());
    };
    p->model.cell_text = [](void* u, int32_t id, int32_t /*col*/, char* buf, int32_t cap) -> int32_t {
        auto* q = static_cast<ComboDemoState*>(u);
        if (id < 0 || id >= static_cast<int32_t>(q->items.size())) return 0;
        return copy_str_out(q->items[static_cast<size_t>(id)], buf, cap);
    };

    const alg_rect cb1_r{s.x, s.y + 34, 240, 34};
    p->cb1 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_COMBO_BOX, &cb1_r);
    style_cjk(p->cb1, 13.0f);
    algui_combo_box_set_model(p->cb1, &p->model);
    algui_combo_box_set_selected(p->cb1, 0);

    // 列表操作按钮
    const float bx1 = s.x + 256.0f;
    const float bx2 = s.x + 382.0f;
    alg_widget btn_add = make_btn(ctx.root, bx1, s.y + 34, 116, 32, "添加项目", rgba(239, 246, 255), rgba(29, 78, 216));
    alg_widget btn_set = make_btn(ctx.root, bx2, s.y + 34, 116, 32, "置内容", rgba(241, 245, 249));
    alg_widget btn_ins = make_btn(ctx.root, bx1, s.y + 74, 116, 32, "插入项目", rgba(241, 245, 249));
    alg_widget btn_clr = make_btn(ctx.root, bx2, s.y + 74, 116, 32, "清空表项", rgba(254, 242, 242), rgba(185, 28, 28));
    alg_widget btn_get = make_btn(ctx.root, bx1, s.y + 114, 116, 32, "取内容", rgba(241, 245, 249));
    alg_widget btn_pop = make_btn(ctx.root, bx2, s.y + 114, 116, 32, "弹出列表", rgba(220, 252, 231), rgba(22, 101, 52));
    alg_widget btn_del = make_btn(ctx.root, bx1, s.y + 154, 116, 32, "删除项目", rgba(254, 242, 242), rgba(185, 28, 28));

    alg_button_on_click(btn_add, [](alg_widget, void* u) {
        auto* q = static_cast<ComboDemoState*>(u);
        q->items.push_back("动态新增项 #" + std::to_string(q->seq++));
        q->refresh();
        algui_combo_box_set_selected(q->cb1, static_cast<int32_t>(q->items.size()) - 1);
        alg_widget_set_text(q->log, ("已添加新项目，总数：" + std::to_string(q->items.size())).c_str());
    }, p);
    alg_button_on_click(btn_ins, [](alg_widget, void* u) {
        auto* q = static_cast<ComboDemoState*>(u);
        q->items.insert(q->items.begin(), "首部插入项 #" + std::to_string(q->seq++));
        q->refresh();
        algui_combo_box_set_selected(q->cb1, 0);
        alg_widget_set_text(q->log, ("已在索引 0 插入项目，总数：" + std::to_string(q->items.size())).c_str());
    }, p);
    alg_button_on_click(btn_get, [](alg_widget, void* u) {
        auto* q = static_cast<ComboDemoState*>(u);
        char b[128]{};
        algui_combo_box_selected_text(q->cb1, b, sizeof(b));
        std::string msg = std::string("取内容：id=") + std::to_string(algui_combo_box_selected(q->cb1)) +
                          " 文本=「" + b + "」";
        alg_widget_set_text(q->log, msg.c_str());
    }, p);
    alg_button_on_click(btn_del, [](alg_widget, void* u) {
        auto* q = static_cast<ComboDemoState*>(u);
        int32_t sel = algui_combo_box_selected(q->cb1);
        if (sel < 0 && !q->items.empty()) sel = 0;
        if (sel >= 0 && sel < static_cast<int32_t>(q->items.size())) {
            q->items.erase(q->items.begin() + sel);
            q->refresh();
            if (!q->items.empty()) algui_combo_box_set_selected(q->cb1, std::min<int32_t>(sel, static_cast<int32_t>(q->items.size()) - 1));
            else algui_combo_box_set_selected(q->cb1, -1);
            alg_widget_set_text(q->log, ("已删除项目，剩余：" + std::to_string(q->items.size())).c_str());
        }
    }, p);
    alg_button_on_click(btn_set, [](alg_widget, void* u) {
        auto* q = static_cast<ComboDemoState*>(u);
        algui_combo_box_set_editable(q->cb2, 1);
        algui_combo_box_set_text(q->cb2, "自定义置入内容 2026");
        alg_widget_set_text(q->log, "已设置自定义文本");
    }, p);
    alg_button_on_click(btn_clr, [](alg_widget, void* u) {
        auto* q = static_cast<ComboDemoState*>(u);
        q->items.clear();
        q->refresh();
        algui_combo_box_set_selected(q->cb1, -1);
        alg_widget_set_text(q->log, "已清空组合框1全部表项");
    }, p);
    alg_button_on_click(btn_pop, [](alg_widget, void* u) {
        auto* q = static_cast<ComboDemoState*>(u);
        algui_combo_box_set_open(q->cb1, algui_combo_box_is_open(q->cb1) ? 0 : 1);
    }, p);

    // 底部两个组合框（测试组合框2=可编辑模式，测试组合框3=常规下拉）
    make_label(ctx.root, s.x, s.y + 218, 240, 18, "可编辑的组合框", 11.5f, rgba(71, 85, 105));
    const alg_rect cb2_r{s.x, s.y + 240, 240, 34};
    p->cb2 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_COMBO_BOX, &cb2_r);
    style_cjk(p->cb2, 12.5f);
    algui_combo_box_set_editable(p->cb2, 1);
    algui_combo_box_add_item(p->cb2, "可编辑组合框：自由键入");
    algui_combo_box_add_item(p->cb2, "支持前缀查找与回填");
    algui_combo_box_add_item(p->cb2, "支持上下键切换");
    algui_combo_box_set_selected(p->cb2, 0);

    make_label(ctx.root, s.x + 256, s.y + 218, 240, 18, "只读下拉列表", 11.5f, rgba(71, 85, 105));
    const alg_rect cb3_r{s.x + 256, s.y + 240, 242, 34};
    p->cb3 = alg_widget_create_ex(ctx.root, ALGUI_CLASS_COMBO_BOX, &cb3_r);
    style_cjk(p->cb3, 12.5f);
    algui_combo_box_add_item(p->cb3, "默认项");
    algui_combo_box_add_item(p->cb3, "选项 Alpha");
    algui_combo_box_add_item(p->cb3, "选项 Beta");
    algui_combo_box_add_item(p->cb3, "选项 Gamma");
    algui_combo_box_set_selected(p->cb3, 0);

    p->log = make_label(ctx.root, s.x, s.y + 300, s.w, 26, "就绪：点击右侧操作按钮，或切换最右侧样式配置器配色",
                        12.0f, rgba(37, 99, 235), 600);
    algui_combo_box_on_change(p->cb1, [](alg_widget w, int32_t id, void* u) {
        auto* q = static_cast<ComboDemoState*>(u);
        char b[128]{};
        algui_combo_box_selected_text(w, b, sizeof(b));
        alg_widget_set_text(q->log, ("选中变化：id=" + std::to_string(id) + " 「" + b + "」").c_str());
    }, p);

    ctx.inspector.targets = {p->cb1, p->cb2, p->cb3};
    ctx.inspector.add_category("框体与弹层配色");
    ctx.inspector.add_color("背景色", ALG_STYLE_BACKGROUND, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    ctx.inspector.add_color("前景色/文字色", ALGUI_STYLE_COMBO_TEXT, rgba(30, 41, 59));
    ctx.inspector.add_color("下拉箭头色", ALGUI_STYLE_COMBO_ARROW, rgba(71, 85, 105));
    ctx.inspector.add_color("边框默认色", ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STATE_NORMAL);
    ctx.inspector.add_color("边框焦点色", ALG_STYLE_BORDER_COLOR, rgba(37, 99, 235), ALG_STATE_FOCUSED);
    ctx.inspector.add_color("弹层底色", ALGUI_STYLE_COMBO_POPUP_BG, rgba(255, 255, 255));
    ctx.inspector.add_color("弹层边框色", ALGUI_STYLE_COMBO_POPUP_BORDER, rgba(203, 213, 225));
    ctx.inspector.add_color("弹层选中底色", ALGUI_STYLE_COMBO_SELECT_BG, rgba(219, 234, 254));
    ctx.inspector.add_color("弹层悬停底色", ALGUI_STYLE_COMBO_HOVER_BG, rgba(241, 245, 249));
    ctx.inspector.add_category("几何与模式");
    ctx.inspector.add_number("弹层行高", ALGUI_STYLE_COMBO_ROW_H, 26.0f, 18.0f, 44.0f);
    ctx.inspector.add_number("弹层最大高", ALGUI_STYLE_COMBO_POPUP_H, 160.0f, 60.0f, 320.0f);
    ctx.inspector.add_number("圆角半径", ALG_STYLE_BORDER_RADIUS, 6.0f, 0.0f, 18.0f);
    ctx.inspector.add_number("字号(pt)", ALG_STYLE_FONT_SIZE, 12.5f, 10.0f, 22.0f);
    ctx.inspector.add_enabled(true);
    ctx.demo_state = std::move(st);
}

// ---------------------------------------------------------------------------
// 11. 列表框与数据表格（Data-Grid：矩形选区/冻结列/填充柄/撤销/TSV）
// ---------------------------------------------------------------------------
void demo_list_view(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20,
               "项目预算表 · 双击编辑，按 Tab 切换到下一格。",
               11.8f, rgba(51, 65, 85), 600);
    const alg_rect lr{s.x, s.y + 28, s.w, s.h - 34};
    alg_widget lv = alg_widget_create_ex(ctx.root, ALGUI_CLASS_LIST_VIEW, &lr);
    style_cjk(lv, 12.0f);
    const alg_list_column cols[5] = {
        {"编号", 74, 50, ALG_ALIGN_LEFT, ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE, ALG_LIST_CELL_TEXT},
        {"项目名称", 130, 80, ALG_ALIGN_LEFT, ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE, ALG_LIST_CELL_TEXT},
        {"负责人", 86, 60, ALG_ALIGN_LEFT, ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE, ALG_LIST_CELL_TEXT},
        {"预算(万)", 86, 60, ALG_ALIGN_RIGHT, ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE, ALG_LIST_CELL_TEXT},
        {"状态", 96, 60, ALG_ALIGN_CENTER, ALG_LIST_COL_SORTABLE | ALG_LIST_COL_RESIZABLE, ALG_LIST_CELL_TEXT},
    };
    algui_list_view_set_column_defs(lv, cols, 5);
    const char* status_choices[3] = {"进行中", "已完成", "评审中"};
    algui_list_view_set_column_editor(lv, 4, ALG_LIST_EDIT_CHOICE);
    algui_list_view_set_column_choices(lv, 4, status_choices, 3);
    algui_list_view_set_cell_mode(lv, 1);
    algui_list_view_set_tab_enter_edit(lv, 1);
    algui_list_view_set_frozen_columns(lv, 1);
    algui_list_view_set_fill_handle(lv, 1);
    algui_list_view_set_undo_enabled(lv, 1);
    alg_widget_set_style_color(lv, ALGUI_STYLE_LIST_COL_LINE_COLOR, rgba(226, 232, 240), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(lv, ALGUI_STYLE_LIST_LINE_COLOR, rgba(226, 232, 240), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(lv, ALGUI_STYLE_LIST_STRIPE, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);

    const char* rows[12][5] = {
        {"PRJ-01", "装配线改造", "张明", "120", "进行中"},
        {"PRJ-02", "车间照明", "李华", "95", "已完成"},
        {"PRJ-03", "仓储盘点", "王芳", "48", "已完成"},
        {"PRJ-04", "质量追溯", "陈强", "160", "进行中"},
        {"PRJ-05", "设备检修", "刘洋", "210", "评审中"},
        {"PRJ-06", "考勤升级", "赵敏", "88", "已完成"},
        {"PRJ-07", "生产排班", "周杰", "72", "进行中"},
        {"PRJ-08", "工位调整", "吴磊", "145", "评审中"},
        {"PRJ-09", "备件采购", "孙悦", "90", "已完成"},
        {"PRJ-10", "机房布线", "郑涛", "64", "进行中"},
        {"PRJ-11", "货架维护", "林雪", "76", "已完成"},
        {"PRJ-12", "年度培训", "何峰", "42", "进行中"},
    };
    for (int r = 0; r < 12; ++r) algui_list_view_add_row(lv, rows[r], 5);
    algui_list_view_select_cell_range(lv, 1, 1, 3, 3, 0);

    ctx.inspector.targets = {lv};
    ctx.inspector.add_category("表格配色");
    ctx.inspector.add_color("表头背景色", ALGUI_STYLE_LIST_HEADER_COLOR, rgba(241, 245, 249));
    ctx.inspector.add_color("表头文字色", ALGUI_STYLE_LIST_HEADER_TEXT_COLOR, rgba(30, 41, 59));
    ctx.inspector.add_color("单元格文字色", ALGUI_STYLE_LIST_TEXT_COLOR, rgba(51, 65, 85));
    ctx.inspector.add_color("斑马纹底色", ALGUI_STYLE_LIST_STRIPE, rgba(248, 250, 252));
    ctx.inspector.add_color("悬停行底色", ALGUI_STYLE_LIST_HOVER_COLOR, rgba(238, 244, 252));
    ctx.inspector.add_color("选中行底色", ALGUI_STYLE_LIST_SELECT_COLOR, rgba(219, 234, 254));
    ctx.inspector.add_color("单元格选区色", ALGUI_STYLE_LIST_CELL_SELECT_COLOR, rgba(191, 219, 254));
    ctx.inspector.add_color("横向分隔线", ALGUI_STYLE_LIST_LINE_COLOR, rgba(226, 232, 240));
    ctx.inspector.add_color("竖向网格线", ALGUI_STYLE_LIST_COL_LINE_COLOR, rgba(226, 232, 240));
    ctx.inspector.add_category("表格功能开关");
    ctx.inspector.add_number("行高(px)", ALGUI_STYLE_LIST_ROW_HEIGHT, 30.0f, 22.0f, 48.0f);
    ctx.inspector.add_custom_int("冻结左侧列数", "冻结前 N 列（0..3）", 1, 0, 3,
        [](const std::vector<alg_widget>& ts, int32_t n) {
            if (!ts.empty()) { algui_list_view_set_frozen_columns(ts[0], n); alg_widget_invalidate(ts[0]); }
        });
    ctx.inspector.add_custom_bool("自动填充柄", "选区右下角 7x7 拖拽填充柄", true,
        [](const std::vector<alg_widget>& ts, int32_t on) {
            if (!ts.empty()) { algui_list_view_set_fill_handle(ts[0], on); alg_widget_invalidate(ts[0]); }
        });
    ctx.inspector.add_custom_bool("矩形单元格选区", "开启电子表格框选模式", true,
        [](const std::vector<alg_widget>& ts, int32_t on) {
            if (!ts.empty()) { algui_list_view_set_cell_mode(ts[0], on); alg_widget_invalidate(ts[0]); }
        });
}

// ---------------------------------------------------------------------------
// 12. 树形列表
// ---------------------------------------------------------------------------
void demo_tree(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "虚拟树形列表（algui.tree，支持多级展开/折叠/键盘导航/复选框）",
               12.5f, rgba(51, 65, 85), 600);
    struct TreeNode { std::string text; int32_t parent; std::vector<int32_t> children; bool checked = false; };
    struct TreeState : DemoStateBase {
        std::vector<TreeNode> nodes;
        alg_item_model model{};
    };
    auto st = std::make_unique<TreeState>();
    auto* p = st.get();
    auto add = [&](int32_t par, const char* txt) -> int32_t {
        const int32_t id = static_cast<int32_t>(p->nodes.size());
        p->nodes.push_back(TreeNode{txt, par, {}, false});
        if (par >= 0) p->nodes[static_cast<size_t>(par)].children.push_back(id);
        return id;
    };
    int32_t r0 = add(-1, "AlGUI");
    int32_t r0_1 = add(r0, "examples");
    add(r0_1, "basic_window.c");
    add(r0_1, "data_grid.cpp");
    add(r0_1, "office.cpp");
    add(r0_1, "micro_interactions_demo.cpp");
    int32_t r0_2 = add(r0, "include/algui");
    add(r0_2, "algui.h");
    add(r0_2, "algui_extras.h");
    int32_t r1 = add(-1, "文档");
    add(r1, "快速上手");
    add(r1, "控件手册");
    add(r1, "示例画廊");

    p->model.struct_size = sizeof(alg_item_model);
    p->model.user = p;
    p->model.row_count = [](void* u) -> int32_t {
        return static_cast<int32_t>(static_cast<TreeState*>(u)->nodes.size());
    };
    p->model.cell_text = [](void* u, int32_t id, int32_t, char* buf, int32_t cap) -> int32_t {
        auto* q = static_cast<TreeState*>(u);
        if (id < 0 || id >= static_cast<int32_t>(q->nodes.size())) return 0;
        return copy_str_out(q->nodes[static_cast<size_t>(id)].text, buf, cap);
    };
    p->model.child_count = [](void* u, int32_t par) -> int32_t {
        auto* q = static_cast<TreeState*>(u);
        if (par < 0) {
            int32_t cnt = 0;
            for (const auto& n : q->nodes) if (n.parent < 0) ++cnt;
            return cnt;
        }
        return static_cast<int32_t>(q->nodes[static_cast<size_t>(par)].children.size());
    };
    p->model.child_at = [](void* u, int32_t par, int32_t idx) -> int32_t {
        auto* q = static_cast<TreeState*>(u);
        if (par < 0) {
            int32_t k = 0;
            for (size_t i = 0; i < q->nodes.size(); ++i) {
                if (q->nodes[i].parent < 0 && k++ == idx) return static_cast<int32_t>(i);
            }
            return -1;
        }
        const auto& ch = q->nodes[static_cast<size_t>(par)].children;
        return (idx >= 0 && idx < static_cast<int32_t>(ch.size())) ? ch[static_cast<size_t>(idx)] : -1;
    };

    const alg_rect tr{s.x, s.y + 30, s.w, s.h - 36};
    alg_widget tree = alg_widget_create_ex(ctx.root, ALGUI_CLASS_TREE, &tr);
    style_cjk(tree, 12.5f);
    algui_tree_set_model(tree, &p->model);
    algui_tree_expand_all(tree);
    algui_tree_set_selected(tree, r0_1);

    ctx.inspector.targets = {tree};
    ctx.inspector.add_common_appearance(rgba(255, 255, 255), rgba(30, 41, 59));
    ctx.inspector.add_color("选中行底色", ALGUI_STYLE_LIST_SELECT_COLOR, rgba(219, 234, 254));
    ctx.inspector.add_color("悬停行底色", ALGUI_STYLE_LIST_HOVER_COLOR, rgba(238, 244, 252));
    ctx.inspector.add_number("行高(px)", ALGUI_STYLE_LIST_ROW_HEIGHT, 28.0f, 20.0f, 44.0f);
    ctx.inspector.add_number("层级缩进", ALGUI_STYLE_LIST_INDENT, 18.0f, 10.0f, 36.0f);
    ctx.demo_state = std::move(st);
}

// ---------------------------------------------------------------------------
// 13. 属性表格（经典易语言 / 现代 VS 2026 双风格）
// ---------------------------------------------------------------------------
void demo_property_grid(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "属性表格（algui.property_grid，支持折叠分类/文本/整数/布尔/枚举/32色调色板）",
               12.0f, rgba(51, 65, 85), 600);
    const alg_rect pr{s.x, s.y + 30, s.w, s.h - 36};
    alg_widget pg = algui_prop_grid_create(ctx.root, &pr);
    style_cjk(pg, 12.0f);
    alg_widget_set_style_number(pg, ALGUI_STYLE_PROP_BORDER_STYLE, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(pg, ALGUI_STYLE_PROP_ROW_HEIGHT, 25.0f, ALG_STYLE_ANY_STATE);

    auto add_row = [&](const char* name, int32_t kind, const char* val, const char* opts = nullptr,
                       uint32_t col = 0) {
        algui_prop_row_desc d{};
        d.struct_size = sizeof(d);
        d.name_utf8 = name;
        d.value_utf8 = val;
        d.options_utf8 = opts;
        d.kind = kind;
        d.color_argb = col;
        algui_prop_grid_add_row(pg, &d);
    };
    add_row("外观", ALGUI_PROP_CATEGORY, nullptr);
    add_row("标题", ALGUI_PROP_TEXT, "主窗口1");
    add_row("背景颜色", ALGUI_PROP_COLOR, nullptr, nullptr, 0x2563EB);
    add_row("文字颜色", ALGUI_PROP_COLOR, nullptr, nullptr, 0x1E293B);
    add_row("边框样式", ALGUI_PROP_ENUM, "现代扁平", "经典3D\n现代扁平\n无边框");
    add_row("布局", ALGUI_PROP_CATEGORY, nullptr);
    add_row("宽度", ALGUI_PROP_INT, "960");
    add_row("高度", ALGUI_PROP_INT, "640");
    add_row("可视", ALGUI_PROP_BOOL, "真");
    add_row("允许缩放", ALGUI_PROP_BOOL, "真");
    add_row("事件与资源", ALGUI_PROP_CATEGORY, nullptr);
    add_row("字体", ALGUI_PROP_ELLIPSIS, "Microsoft YaHei UI, 12pt");
    add_row("背景图", ALGUI_PROP_TEXT_ELLIPSIS, "assets/alpine.png");

    ctx.inspector.targets = {pg};
    ctx.inspector.add_category("属性表配色");
    ctx.inspector.add_color("名称列底色", ALGUI_STYLE_PROP_BG, rgba(248, 250, 252));
    ctx.inspector.add_color("值列底色", ALGUI_STYLE_PROP_CELL_BG, rgba(255, 255, 255));
    ctx.inspector.add_color("分类行底色", ALGUI_STYLE_PROP_CATEGORY_BG, rgba(238, 243, 250));
    ctx.inspector.add_color("选中行底色", ALGUI_STYLE_PROP_SEL_BG, rgba(0, 96, 192));
    ctx.inspector.add_color("网格线颜色", ALGUI_STYLE_PROP_LINE_COLOR, rgba(158, 162, 180));
    ctx.inspector.add_enum_style("边框风格", ALGUI_STYLE_PROP_BORDER_STYLE, "经典3D凹陷\n现代1px平边",
                                 {0.0f, 1.0f}, 1);
    ctx.inspector.add_number("行高(px)", ALGUI_STYLE_PROP_ROW_HEIGHT, 25.0f, 17.0f, 36.0f);
}

// ---------------------------------------------------------------------------
// 14. 菜单与菜单栏
// ---------------------------------------------------------------------------
void demo_menu_bar(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "菜单栏（algui.menu_bar）+ 多级弹出菜单（快捷键/勾选/禁用项）",
               12.5f, rgba(51, 65, 85), 600);
    const alg_rect mbr{s.x, s.y + 30, s.w, 30};
    alg_widget mbar = alg_widget_create_ex(ctx.root, ALGUI_CLASS_MENU_BAR, &mbr);
    style_cjk(mbar, 12.5f);

    alg_widget log = make_label(ctx.root, s.x, s.y + 130, s.w, 24, "点击上方菜单栏或下方按钮体验弹出菜单",
                                12.0f, rgba(37, 99, 235), 600);
    auto on_pick = [](alg_widget m, int32_t id, void* u) {
        const char* t = algui_menu_item_text(m, id);
        std::string msg = std::string("触发菜单命令：#") + std::to_string(id) + " 「" + (t ? t : "") + "」";
        alg_widget_set_text(alg_widget_from_user(u), msg.c_str());
    };

    const alg_rect hold{0, 0, 10, 10};
    alg_widget m_file = alg_widget_create_ex(ctx.root, ALGUI_CLASS_MENU, &hold);
    style_cjk(m_file, 12.0f);
    int32_t i_new = algui_menu_add_item(m_file, -1, "新建工程", 0);
    algui_menu_set_item_shortcut(m_file, i_new, "Ctrl+N");
    int32_t i_open = algui_menu_add_item(m_file, -1, "打开文件...", 0);
    algui_menu_set_item_shortcut(m_file, i_open, "Ctrl+O");
    algui_menu_add_separator(m_file, -1);
    int32_t i_save = algui_menu_add_item(m_file, -1, "保存全部", 0);
    algui_menu_set_item_shortcut(m_file, i_save, "Ctrl+Shift+S");
    algui_menu_on_pick(m_file, on_pick, alg_widget_to_user(log));

    alg_widget m_view = alg_widget_create_ex(ctx.root, ALGUI_CLASS_MENU, &hold);
    style_cjk(m_view, 12.0f);
    int32_t v1 = algui_menu_add_item(m_view, -1, "显示侧边栏", ALGUI_MENU_ITEM_CHECK);
    algui_menu_set_item_check(m_view, v1, 1);
    int32_t v2 = algui_menu_add_item(m_view, -1, "显示状态栏", ALGUI_MENU_ITEM_CHECK);
    algui_menu_set_item_check(m_view, v2, 1);
    algui_menu_add_item(m_view, -1, "禁用示例项", ALGUI_MENU_ITEM_DISABLED);
    algui_menu_on_pick(m_view, on_pick, alg_widget_to_user(log));

    algui_menu_bar_add(mbar, "文件(F)", m_file);
    algui_menu_bar_add(mbar, "视图(V)", m_view);

    alg_widget pop_btn = make_btn(ctx.root, s.x, s.y + 80, 180, 34, "就地弹出上下文菜单",
                                  rgba(239, 246, 255), rgba(29, 78, 216));
    alg_button_on_click(pop_btn, [](alg_widget b, void* u) {
        const alg_rect br = alg_widget_get_bounds(b);
        algui_menu_popup(alg_widget_from_user(u), br.x, br.y + br.h + 4);
    }, alg_widget_to_user(m_file));

    ctx.inspector.targets = {mbar, m_file, m_view};
    ctx.inspector.add_common_appearance(rgba(248, 250, 252), rgba(30, 41, 59));
    ctx.inspector.add_enabled(true);
}

// ---------------------------------------------------------------------------
// 15. 工具栏与状态栏
// ---------------------------------------------------------------------------
void demo_toolbar_statusbar(SubWindowCtx& ctx, alg_engine eng, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "工具栏（图标+弹簧+分隔+溢回收）与多栏状态栏（algui.statusbar）",
               12.5f, rgba(51, 65, 85), 600);
    alg_image ic1 = make_procedural_icon(eng, rgba(59, 130, 246), rgba(37, 99, 235), 0);
    alg_image ic2 = make_procedural_icon(eng, rgba(16, 185, 129), rgba(5, 150, 105), 1);
    alg_image ic3 = make_procedural_icon(eng, rgba(245, 158, 11), rgba(217, 119, 6), 2);
    ctx.owned_images.push_back(ic1);
    ctx.owned_images.push_back(ic2);
    ctx.owned_images.push_back(ic3);

    const alg_rect tbr{s.x, s.y + 34, s.w, 38};
    alg_widget tb = alg_widget_create_ex(ctx.root, ALGUI_CLASS_TOOLBAR, &tbr);
    style_cjk(tb, 12.0f);
    algui_toolbar_add_item(tb, ic1, "新建", 101);
    algui_toolbar_add_item(tb, ic2, "编译", 102);
    algui_toolbar_add_separator(tb);
    algui_toolbar_add_item(tb, ic3, "调试运行", 103);
    algui_toolbar_add_spacer(tb, 0.0f);
    algui_toolbar_add_item(tb, ic1, "设置", 104);

    const alg_rect sbr{s.x, s.y + s.h - 32, s.w, 28};
    alg_widget sb = alg_widget_create_ex(ctx.root, ALGUI_CLASS_STATUSBAR, &sbr);
    style_cjk(sb, 11.5f);
    algui_status_bar_add_panel(sb, "就绪", 120.0f);
    algui_status_bar_add_spring(sb, "点击上方工具栏按钮查看实时状态反馈");
    algui_status_bar_add_panel(sb, "UTF-8", 72.0f);
    algui_status_bar_add_panel(sb, "UTF-8", 76.0f);

    algui_toolbar_on_command(tb, [](alg_widget, int32_t cmd, void* u) {
        char b[64];
        std::snprintf(b, sizeof(b), "已执行工具栏命令 ID = %d", cmd);
        algui_status_bar_set_panel_text(alg_widget_from_user(u), 1, b);
    }, alg_widget_to_user(sb));

    ctx.inspector.targets = {tb, sb};
    ctx.inspector.add_common_appearance(rgba(248, 250, 252), rgba(30, 41, 59));
    ctx.inspector.add_bool_style("工具栏仅图标", ALGUI_STYLE_TOOLBAR_ICON_ONLY, false);
}

// ---------------------------------------------------------------------------
// 16. 选项卡（VS 2026 现代文档卡片，四方位切换）
// ---------------------------------------------------------------------------
void demo_tab(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "选项卡（algui.tab，支持上/下/左/右四方位切换与动画指示条）",
               12.5f, rgba(51, 65, 85), 600);
    const alg_rect tr{s.x, s.y + 30, s.w, s.h - 38};
    alg_widget tab = alg_widget_create_ex(ctx.root, ALGUI_CLASS_TAB, &tr);
    style_cjk(tab, 12.5f);
    const char* titles[4] = {"概览仪表盘", "编译输出", "依赖清单", "性能分析"};
    for (int i = 0; i < 4; ++i) {
        alg_widget page = algui_tab_add_page(tab, titles[i]);
        make_label(page, 0, 0, 420, 26, (std::string("当前页内容：") + titles[i]).c_str(),
                   14.0f, rgba(30, 41, 59), 600);
        make_label(page, 0, 0, 420, 22, "可在右侧配置面板实时切换标签方位（上/下/左/右）与配色。",
                   12.0f, rgba(100, 116, 139));
    }
    algui_tab_set_selected(tab, 0);

    ctx.inspector.targets = {tab};
    ctx.inspector.add_common_appearance(rgba(255, 255, 255), rgba(30, 41, 59));
    ctx.inspector.add_enum_style("标签方位", ALGUI_STYLE_TAB_PLACEMENT, "顶部\n底部\n左侧\n右侧",
                                 {0.0f, 1.0f, 2.0f, 3.0f}, 0);
}

// ---------------------------------------------------------------------------
// 17. 分组框与分段控件
// ---------------------------------------------------------------------------
void demo_group_segmented(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "分组框（algui.group_box）+ 滑块动画分段控件（algui.segmented）",
               12.5f, rgba(51, 65, 85), 600);
    const alg_rect segr{s.x, s.y + 36, 360, 36};
    alg_widget seg = alg_widget_create_ex(ctx.root, ALGUI_CLASS_SEGMENTED, &segr);
    style_cjk(seg, 12.5f);
    algui_segmented_add(seg, "日视图");
    algui_segmented_add(seg, "周视图");
    algui_segmented_add(seg, "月视图");
    algui_segmented_add(seg, "年视图");
    algui_segmented_set_selected(seg, 1);

    const alg_rect gbr{s.x, s.y + 92, s.w, 160};
    alg_widget gb = alg_widget_create_ex(ctx.root, ALGUI_CLASS_GROUP_BOX, &gbr);
    style_cjk(gb, 12.5f);
    alg_widget_set_text(gb, "可视化分组框容器");
    alg_widget_set_style_color(gb, ALG_STYLE_BACKGROUND, rgba(255, 255, 255), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(gb, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(gb, ALG_STYLE_BORDER_RADIUS, 8.0f, ALG_STYLE_ANY_STATE);
    alg_widget lbl = make_label(gb, gbr.x + 18, gbr.y + 42, gbr.w - 36, 26,
                                "当前分段选择：周视图（点击上方分段控件查看平滑胶囊滑动）",
                                13.0f, rgba(37, 99, 235), 600);
    algui_segmented_on_change(seg, [](alg_widget, int32_t idx, void* u) {
        const char* names[4] = {"日视图", "周视图", "月视图", "年视图"};
        std::string msg = std::string("当前分段选择：") + names[idx % 4];
        alg_widget_set_text(alg_widget_from_user(u), msg.c_str());
    }, alg_widget_to_user(lbl));

    ctx.inspector.targets = {seg, gb};
    ctx.inspector.add_category("分段与分组框配色");
    ctx.inspector.add_color("轨道/容器底色", ALG_STYLE_BACKGROUND, rgba(238, 240, 244));
    ctx.inspector.add_color("选中胶囊底色", ALGUI_STYLE_SEGMENT_PILL, rgba(255, 255, 255));
    ctx.inspector.add_color("未选文字色", ALGUI_STYLE_SEGMENT_TEXT, rgba(100, 116, 139));
    ctx.inspector.add_color("选中文字色", ALGUI_STYLE_SEGMENT_TEXT_ACTIVE, rgba(15, 23, 42));
    ctx.inspector.add_color("边框颜色", ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225));
    ctx.inspector.add_number("圆角半径", ALG_STYLE_BORDER_RADIUS, 8.0f, 0.0f, 20.0f);
}

// ---------------------------------------------------------------------------
// 18. 分隔条（横纵嵌套可拖拽 + 拖柄样式）
// ---------------------------------------------------------------------------
void demo_splitter(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "嵌套分隔板（algui.splitter，拖拽手柄/双击折叠/支持锁定与拖柄风格）",
               12.0f, rgba(51, 65, 85), 600);
    const alg_rect sr{s.x, s.y + 30, s.w, s.h - 38};
    alg_widget hsp = algui_splitter_create(ctx.root, &sr);
    algui_splitter_set_orientation(hsp, ALGUI_SPLITTER_HORIZONTAL);

    auto mk_pane = [&](alg_widget par, const char* txt, alg_color bg) -> alg_widget {
        const alg_rect z{0, 0, 10, 10};
        alg_widget g = alg_widget_create_ex(par, ALGUI_CLASS_GROUP_BOX, &z);
        style_cjk(g, 12.0f);
        alg_widget_set_text(g, txt);
        alg_widget_set_style_color(g, ALG_STYLE_TEXT_COLOR, rgba(30, 41, 59), ALG_STYLE_ANY_STATE);
        alg_widget_set_style_color(g, ALG_STYLE_BACKGROUND, bg, ALG_STYLE_ANY_STATE);
        alg_widget_set_style_color(g, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STYLE_ANY_STATE);
        return g;
    };
    alg_widget p1 = mk_pane(hsp, "左侧导航栏（拖右侧手柄）", rgba(248, 250, 252));
    alg_widget p2 = mk_pane(hsp, "右侧工作区", rgba(255, 255, 255));
    alg_widget p3 = mk_pane(hsp, "属性检查栏", rgba(248, 250, 252));
    algui_splitter_add(hsp, p1);
    algui_splitter_add(hsp, p2);
    algui_splitter_add(hsp, p3);
    const float sz[3] = {150.0f, 220.0f, 130.0f};
    algui_splitter_set_sizes(hsp, sz, 3);

    ctx.inspector.targets = {hsp};
    ctx.inspector.add_category("分隔手柄配置");
    ctx.inspector.add_color("手柄默认色", ALGUI_STYLE_SPLITTER_HANDLE_COLOR, rgba(226, 230, 236));
    ctx.inspector.add_color("手柄悬停色", ALGUI_STYLE_SPLITTER_HOVER_COLOR, rgba(191, 219, 254));
    ctx.inspector.add_color("手柄按下色", ALGUI_STYLE_SPLITTER_PRESSED_COLOR, rgba(59, 130, 246));
    ctx.inspector.add_color("拖柄点颜色", ALGUI_STYLE_SPLITTER_GRIP_COLOR, rgba(100, 116, 139));
    ctx.inspector.add_number("手柄厚度", ALGUI_STYLE_SPLITTER_HANDLE_SIZE, 6.0f, 2.0f, 14.0f);
    ctx.inspector.add_enum_style("拖柄样式", ALGUI_STYLE_SPLITTER_GRIP_STYLE, "无拖柄\n点阵拖柄\n双线拖柄",
                                 {0.0f, 1.0f, 2.0f}, 1);
    ctx.inspector.add_custom_bool("锁定首条手柄", "锁定后不可拖拽", false,
        [](const std::vector<alg_widget>& ts, int32_t lk) {
            if (!ts.empty()) algui_splitter_set_handle_locked(ts[0], 0, lk);
        });
}

// ---------------------------------------------------------------------------
// 19. 手风琴侧栏（既有 algui.accordion）
// ---------------------------------------------------------------------------
void demo_accordion(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "手风琴容器（algui.accordion，支持放入任意自定义子控件）",
               12.5f, rgba(51, 65, 85), 600);
    const alg_rect ar{s.x, s.y + 30, s.w, s.h - 38};
    alg_widget acc = algui_accordion_create(ctx.root, &ar);
    style_cjk(acc, 12.5f);
    alg_widget_set_style_color(acc, ALGUI_STYLE_ACCORDION_HEADER_BG, rgba(241, 245, 249), ALG_STATE_NORMAL);
    alg_widget_set_style_color(acc, ALGUI_STYLE_ACCORDION_HEADER_BG, rgba(226, 236, 248), ALG_STATE_HOVER);
    alg_widget_set_style_color(acc, ALGUI_STYLE_ACCORDION_LINE_COLOR, rgba(226, 232, 240), ALG_STYLE_ANY_STATE);

    auto mk_content = [&](const char* txt, float h, alg_color bg) -> alg_widget {
        const alg_rect cr{0, 0, s.w, h};
        alg_widget l = alg_label_create(acc, &cr, txt);
        style_cjk(l, 12.0f);
        alg_widget_set_bg_color(l, bg);
        alg_widget_set_text_color(l, rgba(30, 41, 59));
        return l;
    };
    const int32_t g0 = algui_accordion_add_group(acc, "基础配置面板", mk_content("  这里可放任意子控件（表单/按钮/列表）", 84, rgba(255, 255, 255)));
    const int32_t g1 = algui_accordion_add_group(acc, "外观主题面板", mk_content("  支持单开/多开切换与 InOutCubic 展开动画", 96, rgba(248, 250, 252)));
    algui_accordion_add_group(acc, "高级选项面板", mk_content("  键盘 ↑↓ 移动焦点，Enter/Space 切换展收", 84, rgba(255, 255, 255)));
    algui_accordion_set_expanded(acc, g0, 1);
    algui_accordion_set_expanded(acc, g1, 1);

    ctx.inspector.targets = {acc};
    ctx.inspector.add_category("手风琴配置");
    ctx.inspector.add_color("分组头底色", ALGUI_STYLE_ACCORDION_HEADER_BG, rgba(241, 245, 249), ALG_STATE_NORMAL);
    ctx.inspector.add_color("指示器颜色", ALGUI_STYLE_ACCORDION_INDICATOR_COLOR, rgba(100, 116, 139));
    ctx.inspector.add_color("分隔线颜色", ALGUI_STYLE_ACCORDION_LINE_COLOR, rgba(226, 232, 240));
    ctx.inspector.add_number("分组头高度", ALGUI_STYLE_ACCORDION_HEADER_H, 34.0f, 24.0f, 52.0f);
    ctx.inspector.add_bool_style("单开模式", ALGUI_STYLE_ACCORDION_SINGLE, false);
    ctx.inspector.add_enum_style("指示器形状", ALGUI_STYLE_ACCORDION_INDICATOR, "加减号\n三角箭头", {0.0f, 1.0f}, 1);
}

// ---------------------------------------------------------------------------
// 20. 卷帘导航菜单（新交付 algui.roll_menu：普通多开/单开 + Outlook 铺满）
// ---------------------------------------------------------------------------
void demo_roll_menu(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20,
               "卷帘导航菜单（algui.roll_menu：稳定 ID / 三类独立事件 / 普通与 Outlook 双模式）",
               12.0f, rgba(30, 58, 138), 700);

    struct RollSt : DemoStateBase {
        alg_widget rm = 0;
        alg_widget log = 0;
        int32_t g1 = 0, g2 = 0, g3 = 0;
        int grp_cnt = 0, sel_cnt = 0, clk_cnt = 0, seq = 1;
        void update(const char* last) {
            char b[200];
            std::snprintf(b, sizeof(b), "组变化:%d ｜ 选中变化:%d ｜ 点击:%d ｜ %s",
                          grp_cnt, sel_cnt, clk_cnt, last);
            alg_widget_set_text(log, b);
        }
    };
    auto st = std::make_unique<RollSt>();
    auto* p = st.get();

    const alg_rect rmr{s.x, s.y + 30, 290, s.h - 68};
    p->rm = algui_roll_menu_create(ctx.root, &rmr);
    style_cjk(p->rm, 12.5f);
    p->g1 = algui_roll_menu_add_group(p->rm, "工作台与看板", 1);
    algui_roll_menu_add_item(p->rm, p->g1, "实时概览");
    const int32_t i_hot = algui_roll_menu_add_item(p->rm, p->g1, "待办审批");
    algui_roll_menu_set_item_badge(p->rm, i_hot, "12");
    algui_roll_menu_add_item(p->rm, p->g1, "消息通知");
    algui_roll_menu_add_item(p->rm, p->g1, "我的收藏");

    p->g2 = algui_roll_menu_add_group(p->rm, "核心业务管理", 1);
    const int32_t i_sel = algui_roll_menu_add_item(p->rm, p->g2, "订单全链路");
    algui_roll_menu_set_item_badge(p->rm, i_sel, "HOT");
    for (int k = 1; k <= 8; ++k) {
        algui_roll_menu_add_item(p->rm, p->g2, ("业务子模块 " + std::to_string(k)).c_str());
    }
    p->g3 = algui_roll_menu_add_group(p->rm, "系统设置", 0);
    algui_roll_menu_add_item(p->rm, p->g3, "角色与权限");
    algui_roll_menu_add_item(p->rm, p->g3, "审计日志");
    algui_roll_menu_select_item(p->rm, p->g2, i_sel);

    // 右侧操作按钮验证稳定 ID 插删
    const float bx = s.x + 308.0f;
    alg_widget b_ins_g = make_btn(ctx.root, bx, s.y + 30, 176, 32, "首部插入新分组（测稳定ID）", rgba(239, 246, 255), rgba(29, 78, 216));
    alg_widget b_ins_i = make_btn(ctx.root, bx, s.y + 70, 176, 32, "在业务组首部插入菜单项", rgba(241, 245, 249));
    alg_widget b_out = make_btn(ctx.root, bx, s.y + 110, 176, 32, "切换 普通 / Outlook 模式", rgba(220, 252, 231), rgba(22, 101, 52));
    alg_widget b_sng = make_btn(ctx.root, bx, s.y + 150, 176, 32, "切换 多开 / 单开 模式", rgba(254, 243, 199), rgba(146, 64, 14));
    alg_button_on_click(b_ins_g, [](alg_widget, void* u) {
        auto* q = static_cast<RollSt*>(u);
        const int32_t ng = algui_roll_menu_insert_group(q->rm, 0, ("置顶组 #" + std::to_string(q->seq++)).c_str(), 0);
        algui_roll_menu_add_item(q->rm, ng, "新分组项");
        q->update(("插入新组后选中ID仍为 #" + std::to_string(algui_roll_menu_selected_item(q->rm))).c_str());
    }, p);
    alg_button_on_click(b_ins_i, [](alg_widget, void* u) {
        auto* q = static_cast<RollSt*>(u);
        algui_roll_menu_insert_item(q->rm, q->g2, 0, ("首插项 #" + std::to_string(q->seq++)).c_str());
        q->update(("插入项后选中ID仍为 #" + std::to_string(algui_roll_menu_selected_item(q->rm))).c_str());
    }, p);
    alg_button_on_click(b_out, [](alg_widget, void* u) {
        auto* q = static_cast<RollSt*>(u);
        const int32_t next = algui_roll_menu_layout_mode(q->rm) == ALGUI_ROLL_LAYOUT_NORMAL
            ? ALGUI_ROLL_LAYOUT_OUTLOOK : ALGUI_ROLL_LAYOUT_NORMAL;
        algui_roll_menu_set_layout_mode(q->rm, next);
        if (next == ALGUI_ROLL_LAYOUT_OUTLOOK) algui_roll_menu_set_single_expand(q->rm, 1);
        q->update(next == ALGUI_ROLL_LAYOUT_OUTLOOK ? "已切为 Outlook 铺满模式" : "已切为普通整列滚动模式");
    }, p);
    alg_button_on_click(b_sng, [](alg_widget, void* u) {
        auto* q = static_cast<RollSt*>(u);
        const int32_t next = algui_roll_menu_single_expand(q->rm) ? 0 : 1;
        algui_roll_menu_set_single_expand(q->rm, next);
        q->update(next ? "已切为单开模式" : "已切为多开模式");
    }, p);

    p->log = make_label(ctx.root, s.x, s.y + s.h - 28, s.w, 22, "点击左侧分组或重复点击同一菜单项观察三类独立事件",
                        11.5f, rgba(37, 99, 235), 600);
    algui_roll_menu_on_group_change(p->rm, [](alg_widget, int32_t gid, int32_t exp, void* u) {
        auto* q = static_cast<RollSt*>(u);
        ++q->grp_cnt;
        q->update(("组#" + std::to_string(gid) + (exp ? "展开" : "收起")).c_str());
    }, p);
    algui_roll_menu_on_item_select(p->rm, [](alg_widget, int32_t gid, int32_t iid, void* u) {
        auto* q = static_cast<RollSt*>(u);
        ++q->sel_cnt;
        q->update(("选中 组#" + std::to_string(gid) + "/项#" + std::to_string(iid)).c_str());
    }, p);
    algui_roll_menu_on_item_click(p->rm, [](alg_widget, int32_t gid, int32_t iid, void* u) {
        auto* q = static_cast<RollSt*>(u);
        ++q->clk_cnt;
        q->update(("点击 组#" + std::to_string(gid) + "/项#" + std::to_string(iid)).c_str());
    }, p);

    ctx.inspector.targets = {p->rm};
    ctx.inspector.add_category("卷帘菜单配色");
    ctx.inspector.add_color("分组头底色", ALGUI_STYLE_ROLL_HEADER_BG, rgba(241, 245, 250));
    ctx.inspector.add_color("分组头文字色", ALGUI_STYLE_ROLL_HEADER_TEXT, rgba(30, 41, 59));
    ctx.inspector.add_color("菜单项底色", ALGUI_STYLE_ROLL_ITEM_BG, rgba(255, 255, 255));
    ctx.inspector.add_color("菜单项悬停色", ALGUI_STYLE_ROLL_ITEM_HOVER, rgba(238, 244, 252));
    ctx.inspector.add_color("菜单项选中底色", ALGUI_STYLE_ROLL_ITEM_SELECTED, rgba(222, 236, 255));
    ctx.inspector.add_color("菜单项选中文字", ALGUI_STYLE_ROLL_ITEM_SEL_TEXT, rgba(29, 78, 216));
    ctx.inspector.add_color("左侧强调指示条", ALGUI_STYLE_ROLL_ACCENT, rgba(37, 99, 235));
    ctx.inspector.add_category("布局与动画");
    ctx.inspector.add_enum_style("布局模式", ALGUI_STYLE_ROLL_LAYOUT_MODE, "普通整列滚动\nOutlook 填满剩余", {0.0f, 1.0f}, 0);
    ctx.inspector.add_bool_style("单开模式", ALGUI_STYLE_ROLL_SINGLE_EXPAND, false);
    ctx.inspector.add_number("分组头高", ALGUI_STYLE_ROLL_HEADER_H, 36.0f, 24.0f, 52.0f);
    ctx.inspector.add_number("菜单项高", ALGUI_STYLE_ROLL_ITEM_H, 32.0f, 22.0f, 48.0f);
    ctx.inspector.add_number("动画时长(ms)", ALGUI_STYLE_ROLL_ANIM_MS, 220.0f, 0.0f, 600.0f);
    ctx.demo_state = std::move(st);
}

// ---------------------------------------------------------------------------
// 21. 滚动容器（scroll_view + 共享 Viewport 滚动条参数配置）
// ---------------------------------------------------------------------------
void demo_scroll_view(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "滚动视口容器（algui.scroll_view，支持滚轮/拖滑块/自动淡隐模式）",
               12.5f, rgba(51, 65, 85), 600);
    const alg_rect svr{s.x, s.y + 30, s.w, s.h - 38};
    alg_widget sv = alg_widget_create_ex(ctx.root, ALGUI_CLASS_SCROLL_VIEW, &svr);
    alg_widget_set_style_color(sv, ALG_STYLE_BACKGROUND, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(sv, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(sv, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(sv, ALG_STYLE_BORDER_RADIUS, 8.0f, ALG_STYLE_ANY_STATE);

    for (int i = 0; i < 16; ++i) {
        const alg_rect cr{svr.x + 12, svr.y + 10.0f + i * 54.0f, svr.w - 36, 46};
        alg_widget card = make_panel(sv, cr.x, cr.y, cr.w, cr.h, rgba(255, 255, 255), rgba(226, 232, 240), 6.0f);
        char b[96];
        std::snprintf(b, sizeof(b), "滚动卡片 #%02d — 滚轮或拖动右侧滚动条体验视口裁剪", i + 1);
        make_label(card, cr.x + 14, cr.y + 13, cr.w - 28, 20, b, 12.5f, rgba(30, 41, 59));
    }

    ctx.inspector.targets = {sv};
    ctx.inspector.add_category("滚动条与视口");
    ctx.inspector.add_color("容器背景色", ALG_STYLE_BACKGROUND, rgba(248, 250, 252));
    ctx.inspector.add_color("滚动条颜色", ALGUI_STYLE_SCROLLBAR_COLOR, rgba(140, 148, 164, 190));
    ctx.inspector.add_number("滚动条宽度", ALGUI_STYLE_SCROLLBAR_WIDTH, 6.0f, 3.0f, 16.0f);
    ctx.inspector.add_enum_style("显示模式", ALGUI_STYLE_SCROLLBAR_MODE, "常驻显示\n滚动时淡显\n隐藏",
                                 {static_cast<float>(ALGUI_SCROLLBAR_ALWAYS),
                                  static_cast<float>(ALGUI_SCROLLBAR_AUTO),
                                  static_cast<float>(ALGUI_SCROLLBAR_NEVER)}, 0);
    ctx.inspector.add_number("滚轮步长", ALGUI_STYLE_SCROLL_STEP, 48.0f, 16.0f, 140.0f);
}

// ---------------------------------------------------------------------------
// 22. 弹性流式布局（Flex Row / Wrap / Justify）
// ---------------------------------------------------------------------------
void demo_flex_layout(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "现代 Flexbox 流式布局（algui.row，支持 wrap/gap/justify-content 实时调参）",
               12.0f, rgba(51, 65, 85), 600);
    const alg_rect fr{s.x, s.y + 30, s.w, s.h - 38};
    alg_widget row = alg_widget_create_ex(ctx.root, ALGUI_CLASS_ROW, &fr);
    alg_widget_set_style_color(row, ALG_STYLE_BACKGROUND, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(row, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(row, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(row, ALG_STYLE_BORDER_RADIUS, 8.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(row, ALGUI_STYLE_PADDING, 14.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(row, ALGUI_STYLE_GAP, 10.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_string(row, ALGUI_STYLE_FLEX_WRAP, "wrap", ALG_STYLE_ANY_STATE);
    alg_widget_set_style_string(row, ALGUI_STYLE_ALIGN_ITEMS, "start", ALG_STYLE_ANY_STATE);

    const alg_color cols[6] = {
        rgba(59, 130, 246), rgba(16, 185, 129), rgba(245, 158, 11),
        rgba(139, 92, 246), rgba(236, 72, 153), rgba(20, 184, 166)
    };
    for (int i = 0; i < 9; ++i) {
        const float w = (i % 3 == 0) ? 132.0f : ((i % 3 == 1) ? 98.0f : 116.0f);
        alg_widget b = make_btn(row, 0, 0, w, 44, ("Flex 项 #" + std::to_string(i + 1)).c_str(),
                                cols[i % 6], rgba(255, 255, 255), 8.0f);
        alg_widget_set_style_number(b, ALGUI_STYLE_WIDTH, w, ALG_STYLE_ANY_STATE);
        alg_widget_set_style_number(b, ALGUI_STYLE_HEIGHT, 44.0f, ALG_STYLE_ANY_STATE);
    }
    algui_layout_apply(row);

    ctx.inspector.targets = {row};
    ctx.inspector.add_category("Flexbox 实时调参");
    ctx.inspector.add_number("项间距(gap)", ALGUI_STYLE_GAP, 10.0f, 0.0f, 36.0f);
    ctx.inspector.add_number("容器内边距", ALGUI_STYLE_PADDING, 14.0f, 0.0f, 40.0f);
    ctx.inspector.add_enum_style("主轴对齐", ALGUI_STYLE_JUSTIFY_CONTENT,
        "起点(start)\n居中(center)\n终点(end)\n两端对齐(space-between)\n环绕(space-around)\n等距(space-evenly)",
        {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f}, 0);
    ctx.inspector.add_enum_style("自动换行", ALGUI_STYLE_FLEX_WRAP, "单行不换\n自动换行(wrap)",
                                 {0.0f, 1.0f}, 1);
    ctx.inspector.on_after_change = [row]() { algui_layout_apply(row); alg_widget_invalidate(row); };
}

// ---------------------------------------------------------------------------
// 23. 网格与四边锚定布局（algui.grid + algui.anchor）
// ---------------------------------------------------------------------------
void demo_grid_anchor(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "多列网格布局（algui.grid）+ 四边百分比锚定布局（algui.anchor）",
               12.5f, rgba(51, 65, 85), 600);
    const alg_rect gr{s.x, s.y + 30, s.w, 190};
    alg_widget grid = alg_widget_create_ex(ctx.root, ALGUI_CLASS_GRID, &gr);
    alg_widget_set_style_color(grid, ALG_STYLE_BACKGROUND, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(grid, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(grid, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(grid, ALGUI_STYLE_GRID_COLUMNS, 3.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(grid, ALGUI_STYLE_GAP, 8.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(grid, ALGUI_STYLE_PADDING, 10.0f, ALG_STYLE_ANY_STATE);
    for (int i = 0; i < 6; ++i) {
        make_btn(grid, 0, 0, 80, 40, ("Grid 格 " + std::to_string(i + 1)).c_str(),
                 rgba(239, 246, 255), rgba(30, 58, 138), 6.0f);
    }
    algui_layout_apply(grid);

    const alg_rect ar{s.x, s.y + 236, s.w, s.h - 244};
    alg_widget anc = alg_widget_create_ex(ctx.root, ALGUI_CLASS_ANCHOR, &ar);
    alg_widget_set_style_color(anc, ALG_STYLE_BACKGROUND, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(anc, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(anc, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget tl = make_btn(anc, 0, 0, 110, 32, "左上锚定", rgba(219, 234, 254), rgba(29, 78, 216));
    alg_widget_set_style_number(tl, ALGUI_STYLE_LEFT, 12.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(tl, ALGUI_STYLE_TOP, 12.0f, ALG_STYLE_ANY_STATE);
    alg_widget br = make_btn(anc, 0, 0, 110, 32, "右下锚定", rgba(220, 252, 231), rgba(22, 101, 52));
    alg_widget_set_style_number(br, ALGUI_STYLE_RIGHT, 12.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(br, ALGUI_STYLE_BOTTOM, 12.0f, ALG_STYLE_ANY_STATE);
    alg_widget mid = make_btn(anc, 0, 0, 150, 36, "中心 50% 枢轴居中", rgba(254, 243, 199), rgba(146, 64, 14));
    alg_widget_set_style_string(mid, ALGUI_STYLE_LEFT, "50%", ALG_STYLE_ANY_STATE);
    alg_widget_set_style_string(mid, ALGUI_STYLE_TOP, "50%", ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(mid, ALGUI_STYLE_ANCHOR_X, 0.5f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(mid, ALGUI_STYLE_ANCHOR_Y, 0.5f, ALG_STYLE_ANY_STATE);
    algui_layout_apply(anc);

    ctx.inspector.targets = {grid};
    ctx.inspector.add_category("网格参数");
    ctx.inspector.add_number("列数(columns)", ALGUI_STYLE_GRID_COLUMNS, 3.0f, 1.0f, 6.0f);
    ctx.inspector.add_number("间距(gap)", ALGUI_STYLE_GAP, 8.0f, 0.0f, 28.0f);
    ctx.inspector.add_number("内边距", ALGUI_STYLE_PADDING, 10.0f, 0.0f, 32.0f);
    ctx.inspector.on_after_change = [grid]() { algui_layout_apply(grid); alg_widget_invalidate(grid); };
}

// ---------------------------------------------------------------------------
// 24. 线性列布局与响应式留白（algui.column）
// ---------------------------------------------------------------------------
void demo_column_layout(SubWindowCtx& ctx, alg_engine /*eng*/, const alg_rect& s) {
    make_label(ctx.root, s.x, s.y, s.w, 20, "纵向线性布局（algui.column，支持 flex-grow 等比例分配剩余空间）",
               12.0f, rgba(51, 65, 85), 600);
    const alg_rect cr{s.x, s.y + 30, s.w, s.h - 38};
    alg_widget col = alg_widget_create_ex(ctx.root, ALGUI_CLASS_COLUMN, &cr);
    alg_widget_set_style_color(col, ALG_STYLE_BACKGROUND, rgba(248, 250, 252), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_color(col, ALG_STYLE_BORDER_COLOR, rgba(203, 213, 225), ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(col, ALG_STYLE_BORDER_WIDTH, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(col, ALGUI_STYLE_PADDING, 12.0f, ALG_STYLE_ANY_STATE);
    alg_widget_set_style_number(col, ALGUI_STYLE_GAP, 10.0f, ALG_STYLE_ANY_STATE);

    alg_widget hdr = make_btn(col, 0, 0, 200, 44, "顶部固定栏（height = 44px）", rgba(219, 234, 254), rgba(29, 78, 216));
    alg_widget_set_style_number(hdr, ALGUI_STYLE_HEIGHT, 44.0f, ALG_STYLE_ANY_STATE);
    alg_widget mid = make_btn(col, 0, 0, 200, 80, "弹性主内容区（flex-grow = 1，自动吃满剩余高度）", rgba(220, 252, 231), rgba(22, 101, 52));
    alg_widget_set_style_number(mid, ALGUI_STYLE_FLEX_GROW, 1.0f, ALG_STYLE_ANY_STATE);
    alg_widget ftr = make_btn(col, 0, 0, 200, 38, "底部固定栏（height = 38px）", rgba(241, 245, 249), rgba(51, 65, 85));
    alg_widget_set_style_number(ftr, ALGUI_STYLE_HEIGHT, 38.0f, ALG_STYLE_ANY_STATE);
    algui_layout_apply(col);

    ctx.inspector.targets = {col};
    ctx.inspector.add_category("线性布局参数");
    ctx.inspector.add_number("行间距(gap)", ALGUI_STYLE_GAP, 10.0f, 0.0f, 36.0f);
    ctx.inspector.add_number("容器内边距", ALGUI_STYLE_PADDING, 12.0f, 0.0f, 40.0f);
    ctx.inspector.on_after_change = [col]() { algui_layout_apply(col); alg_widget_invalidate(col); };
}

} // namespace

void register_basic_demos(std::vector<DemoEntry>& out) {
    auto add = [&](int32_t cat, int32_t ico, alg_color acc, const char* tile,
                   const char* title, const char* desc, SubWindowBuilder fn) {
        DemoEntry e{};
        e.id = static_cast<int32_t>(out.size()) + 1;
        e.category = cat;
        e.icon_id = ico;
        e.accent = acc;
        e.tile_title = tile;
        e.sub_title = title;
        e.sub_desc = desc;
        e.builder = std::move(fn);
        out.push_back(std::move(e));
    };
    // Category 0: 基础与输入
    add(0,  0, rgba(37, 99, 235),  "按钮开关",     "按钮与平滑开关", "三态配色按钮、渐变按压、可选中按钮与动画开关", demo_buttons);
    add(0, 23, rgba(14, 165, 233), "图标与九宫格", "图标与九宫格按钮", "左/右/上排图标按钮与九宫格自适应拉伸按钮", demo_icon_image_buttons);
    add(0,  4, rgba(234, 88, 12),  "分体按钮",     "分体按钮（SplitButton）", "主操作+下拉箭头+底部实时色带/线型指示条", demo_split_button);
    add(0,  1, rgba(59, 130, 246), "标签超链接",   "标签与多段超链接", "支持 <a href> 多链接、悬停/已访问状态色与下划线", demo_label_hyperlink);
    add(0,  2, rgba(22, 163, 74),  "单选复选框",   "单选与复选框", "矢量勾选框、左右对齐与互斥单选框组", demo_check_radio);
    add(0,  3, rgba(37, 99, 235),  "编辑框",       "编辑框与选区配色", "调整文字、选区、边框与光标的颜色", demo_edit_box);
    add(0,  1, rgba(124, 58, 237), "富文本框",     "富文本框", "选区格式、段落混排和 RTF 剪贴板", demo_rich_text);
    add(0,  5, rgba(217, 119, 6),  "数字热键框",   "数字微调框与热键框", "Win32 Up-Down 数字微调与全局组合热键录入", demo_number_hotkey);
    add(0, 14, rgba(15, 118, 110), "IP与文件框",   "IP 地址框与文件框", "四段 IPv4 校验跳格与带浏览按钮文件路径框", demo_ip_edit_file);

    // Category 1: 选择与数据容器
    add(1,  4, rgba(37, 99, 235),  "组合框",       "组合框", "增删选项、设置文本、调整弹出列表的配色", demo_combo_box);
    add(1,  6, rgba(79, 70, 229),  "数据表格",     "数据表格（Data-Grid）", "框选/就地编辑/冻结列/自动填充柄/TSV 剪贴板/撤销重做", demo_list_view);
    add(1,  7, rgba(16, 185, 129), "树形列表",     "虚拟树形列表", "多级展收、缩进、键盘导航与外部虚拟数据模型", demo_tree);
    add(1,  5, rgba(147, 51, 234), "属性表格",     "属性网格（PropertyGrid）", "折叠分类/文本/整数/布尔/枚举/32 色调色板", demo_property_grid);
    add(1,  5, rgba(99, 102, 241), "菜单与菜单栏", "菜单与菜单栏", "顶栏菜单、快捷键提示、可勾选与上下文弹出菜单", demo_menu_bar);
    add(1,  8, rgba(14, 116, 144), "工具与状态栏", "工具栏与多栏状态栏", "图标+弹簧+分隔+溢回收工具栏与多面板状态栏", demo_toolbar_statusbar);

    // Category 2: 导航与布局
    add(2,  8, rgba(37, 99, 235),  "选项卡",       "选项卡（VS 2026 风格）", "支持上/下/左/右四方位标签页与平滑切换动画", demo_tab);
    add(2,  9, rgba(124, 58, 237), "分组与分段",   "分组框与分段控件", "容器分组框与胶囊滑块动画分段切换器", demo_group_segmented);
    add(2, 12, rgba(71, 85, 105),  "分隔条",       "分隔板（Splitter）", "多栏拖拽手柄、拖柄样式与手柄锁定", demo_splitter);
    add(2,  5, rgba(217, 119, 6),  "手风琴",       "手风琴侧栏（Accordion）", "承载任意子控件的展开收起手风琴容器", demo_accordion);
    add(2,  7, rgba(29, 78, 216),  "卷帘菜单",     "卷帘导航菜单（RollMenu）", "稳定 ID / 分组选中点击三分离 / 普通与 Outlook 双模式", demo_roll_menu);
    add(2,  9, rgba(8, 145, 178),  "滚动容器",     "滚动视口（ScrollView）", "共享 Viewport 滚动机制与自动淡隐/宽度调参", demo_scroll_view);
    add(2,  9, rgba(16, 185, 129), "流式布局",     "Flexbox 弹性流式布局", "自动换行、主轴对齐与间距实时调节", demo_flex_layout);
    add(2,  6, rgba(139, 92, 246), "网格与锚定",   "多列网格与四边锚定", "自适应多列网格与百分比枢轴定位容器", demo_grid_anchor);
    add(2,  5, rgba(59, 130, 246), "线性布局",     "纵向线性布局（Column）", "固定头尾 + flex-grow 弹性主区布局", demo_column_layout);
}

} // namespace gallery
