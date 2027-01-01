cmake_minimum_required(VERSION 3.20)
project(AlGUI VERSION 0.2.0 LANGUAGES CXX C)

option(ALGUI_HOSTED "由宿主提供视图和消息循环，使用 Skia CPU 光栅化" OFF)
if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set(ALGUI_HOSTED ON)
endif()
if(ALGUI_HOSTED)
  set(ALGUI_DESKTOP_SERVICES OFF)
  set(ALGUI_BUILD_DEMO OFF)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()
option(ALGUI_DESKTOP_SERVICES "启用系统托盘、多屏、系统主题与桌面事件" ON)
option(ALGUI_BUILD_SHARED "把 AlGUI 编成动态库（对外只暴露纯 C ABI）" OFF)
# An application embedding AlGUI may provide its own example targets.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(algui_standalone ON)
else()
  set(algui_standalone OFF)
endif()
option(ALGUI_BUILD_DEMO "编译独立控件示例" ${algui_standalone})
if(algui_standalone)
  include(CTest)
  set(ALGUI_TEST_DIR "" CACHE PATH "Optional external test suite")
  option(ALGUI_SANITIZERS "Instrument standalone Linux builds with ASan and UBSan" OFF)
  if(ALGUI_SANITIZERS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
  endif()
endif()
option(ALGUI_BUILD_DECL   "编译声明式层（JSON 文档 + CSS 式样式，依赖 vendored yyjson）" ON)
# 指定跨平台截图所用的字体族。
# 为什么需要它：两端字体不同 → 文字度量不同 → 换行点/行高不同 → **布局跟着位移**，
# 这是跨平台像素差的主因（实测 FLAT：绝对定位的画廊 0.5%、文字驱动的 dashboard 1.9%）。
# 前提：两端都装了这款字。Windows 自带 Noto Sans SC；Linux 侧把同一份 otf 装进
# /usr/share/fonts 再 fc-cache。
option(ALGUI_UNIFIED_FONT "两端使用同一字体族（跨平台像素一致性验证用）" OFF)
set(ALGUI_UNIFIED_FONT_FAMILY "Noto Sans SC" CACHE STRING "统一字体时使用的字体族名")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  # CMake defaults to /EHsc, which assumes calls with C linkage cannot unwind.
  # The private implementations can throw until the outer C entry catches them.
  string(REGEX REPLACE "([/-])EHsc( |$)" "\\1EHs\\2" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------- 平台无关源
set(ALGUI_CORE_SOURCES
  src/core/text.cpp
  src/core/dispatcher.cpp
  src/core/handles.cpp
  src/core/image.cpp
  src/core/svg.cpp
  src/core/style_values.cpp
  src/core/widget.cpp
  src/core/widget_class.cpp
  src/core/native_host.cpp
  src/core/window.cpp
  src/core/window_paint.cpp
  src/core/window_input.cpp
  src/core/window_accel.cpp
  src/core/pointer.cpp
  src/core/engine.cpp
  src/widgets/label.cpp
  src/widgets/button.cpp
  src/abi/algui_abi.cpp
  src/abi/engine_api.cpp
  src/abi/window_api.cpp
  src/abi/widget_api.cpp
  src/abi/widget_class_api.cpp
  src/abi/widget_reflect_api.cpp
  src/abi/control_services.cpp
  src/abi/canvas_api.cpp
  src/abi/image_api.cpp
  src/abi/style_api.cpp
  src/abi/animation_api.cpp
  src/abi/native_host_api.cpp
  src/abi/transfer.cpp
)

# Controls implemented with the public widget and canvas APIs.
set(ALGUI_CONTROL_SOURCES
  extras/algui_extras.cpp
  extras/extras_reflect.cpp
  extras/extras_reflect_adapters_basic.cpp
  extras/extras_reflect_adapters_data.cpp
  extras/extras_reflect_props.cpp

  extras/base/edit_box.cpp
  extras/base/edit_box_layout.cpp
  extras/base/edit_box_edit.cpp
  extras/base/edit_box_paint.cpp
  extras/base/layout_ctl.cpp
  extras/base/scrollbar_ctl.cpp
  extras/base/splitter_ctl.cpp

  extras/workspace/dock_ctl.cpp
  extras/workspace/dock_layout.cpp
  extras/workspace/dock_paint.cpp
  extras/workspace/dock_drag.cpp
  extras/workspace/dock_flyout.cpp
  extras/workspace/dock_persist.cpp
  extras/workspace/mdi_ctl.cpp

  extras/code_editor/code_editor_ctl.cpp
  extras/code_editor/code_editor_input.cpp
  extras/code_editor/code_editor_api.cpp
  extras/code_editor/code_editor_api_actions.cpp
  extras/code_editor/code_editor_theme.cpp
  extras/code_editor/code_editor_layout.cpp
  extras/code_editor/code_editor_selection_hit.cpp
  extras/code_editor/code_editor_paint.cpp
  extras/code_editor/code_editor_param_parse.cpp
  extras/code_editor/code_editor_param_table.cpp
  extras/code_editor/code_editor_param_edit.cpp
  extras/code_editor/code_editor_param_paint.cpp
  extras/code_editor/code_editor_edit.cpp
  extras/code_editor/code_editor_decl_ops.cpp
  extras/code_editor/code_editor_edit_actions.cpp
  extras/code_editor/code_editor_flow_ops.cpp
  extras/code_editor/code_editor_flow_delete.cpp
  extras/code_editor/code_editor_flow_transform.cpp
  extras/code_editor/code_editor_clipboard.cpp
  extras/code_editor/source_document.cpp

  extras/rich_text/rich_text_ctl.cpp
  extras/rich_text/rich_text_ctl_paint.cpp
  extras/rich_text/rich_text_ctl_edit.cpp
  extras/rich_text/rich_text_engine.cpp
  extras/rich_text/rich_text_layout.cpp
  extras/rich_text/rich_rtf.cpp

  extras/accordion_ctl.cpp
  extras/bar_ctl.cpp
  extras/calendar_ctl.cpp
  extras/chart_ctl.cpp
  extras/check_box_ctl.cpp
  extras/color_ctl.cpp
  extras/combo_ctl.cpp
  extras/console_ctl.cpp
  extras/console_ctl_model.cpp
  extras/console_ctl_layout.cpp
  extras/console_ctl_paint.cpp
  extras/file_dialog_ctl.cpp
  extras/file_dialog_fs.cpp
  extras/file_dialog_ui.cpp
  extras/file_dialog_edit_file.cpp
  extras/find_replace_ctl.cpp
  extras/font_dialog_ctl.cpp
  extras/group_box.cpp
  extras/hotkey_box_ctl.cpp
  extras/hyperlink_ctl.cpp
  extras/icon_image_button_ctl.cpp
  extras/image_view_ctl.cpp
  extras/ip_address_ctl.cpp
  extras/list_view/list_view_ctl.cpp
  extras/list_view/list_view_model.cpp
  extras/list_view/list_view_events.cpp
  extras/list_view/list_view_api.cpp
  extras/list_view/list_view_paint.cpp
  extras/list_view/list_view_edit.cpp
  extras/menu_ctl.cpp
  extras/message_dialog_ctl.cpp
  extras/number_box_ctl.cpp
  extras/overlay_ctl.cpp
  extras/popup_ctl.cpp
  extras/progress_bar.cpp
  extras/property_grid_ctl.cpp
  extras/property_grid_edit.cpp
  extras/property_grid_paint.cpp
  extras/property_grid_popup.cpp
  extras/radio_ctl.cpp
  extras/segmented_ctl.cpp
  extras/slider_ctl.cpp
  extras/spinner_ctl.cpp
  extras/switch_ctl.cpp
  extras/tab_ctl.cpp
  extras/tab_ctl_layout.cpp
  extras/tab_ctl_paint.cpp
  extras/base/page_host_ctl.cpp
  extras/toast_ctl.cpp
  extras/tooltip_ctl.cpp
  extras/tree_ctl.cpp
  extras/roll_menu_ctl.cpp
  extras/office_draw_ctl.cpp
  extras/ruler_ctl.cpp
  extras/cell_scroll_overlay_ctl.cpp
  extras/pickers_ctl.cpp
  extras/chart_pro_ctl.cpp
  extras/vector_canvas_ctl.cpp
  extras/sheet_art_ctl.cpp
  extras/paint_box_ctl.cpp
)

# 声明式层（可选）：CSS 式样式表解析 + 层叠求值 + JSON 文档加载。
# 声明式层通过公共 ABI 和核心数据类型操作控件。关闭后不链接 Lexbor 和 yyjson。
set(ALGUI_DECL_SOURCES
  src/decl/diagnostic.cpp
  src/decl/assets.cpp
  src/decl/stylesheet.cpp
  src/decl/apply.cpp
  src/decl/document.cpp
  src/decl/decl_abi.cpp
  src/decl/json_value.cpp      # JSON 适配层：唯一碰后端（yyjson）的地方
)

# Skia m153 头文件和预编译库必须配套，见 docs/getting-started.md。
set(ALGUI_BACKEND "skia" CACHE STRING "AlGUI renderer: skia or Windows d2d")
set_property(CACHE ALGUI_BACKEND PROPERTY STRINGS skia d2d)
set(ALGUI_SKIA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/skia" CACHE PATH "Skia headers and libraries")
set(ALGUI_SKIA_LIB_DIR "${ALGUI_SKIA_ROOT}/lib" CACHE PATH "Directory of target-specific Skia archives")
if(ALGUI_HOSTED)
  set(ALGUI_BACKEND_SOURCES src/backend/host/host_platform.cpp)
  set(algui_skia_port src/backend/skia/skia_mobile.cpp)
  set(ALGUI_SKIA_LIB_PREFIX "lib")
  set(ALGUI_SKIA_LIB_SUFFIX ".a")
  set(ALGUI_LEXBOR_PORT posix)
  if(ANDROID)
    set(ALGUI_DEMO_FONT "sans-serif")
  elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(ALGUI_DEMO_FONT "Helvetica Neue")
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(algui_skia_port src/backend/skia/skia_x11.cpp)
    set(ALGUI_DEMO_FONT "sans-serif")
  else()
    message(FATAL_ERROR "Hosted Skia requires Android, iOS or Linux")
  endif()
elseif(WIN32)
  set(ALGUI_BACKEND_SOURCES
    src/backend/win32/win32_platform.cpp
    src/backend/win32/win32_platform_wndproc.cpp
    src/backend/win32/win32_platform_input.cpp
    src/backend/win32/win32_platform_host.cpp
    src/backend/win32/win32_transfer.cpp)
  set(algui_desktop_port src/backend/win32/win32_desktop.cpp)
  set(algui_skia_port src/backend/skia/skia_win32.cpp)
  set(ALGUI_DEMO_FONT "Microsoft YaHei UI")
  set(ALGUI_SKIA_LIB_PREFIX "")
  set(ALGUI_SKIA_LIB_SUFFIX ".lib")
  set(ALGUI_LEXBOR_PORT windows_nt)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(ALGUI_BACKEND_SOURCES src/backend/x11/x11_platform.cpp src/backend/x11/x11_clipboard.cpp)
  set(algui_desktop_port src/backend/x11/x11_desktop.cpp)
  set(algui_skia_port src/backend/skia/skia_x11.cpp)
  set(ALGUI_DEMO_FONT "Noto Sans CJK SC")
  set(ALGUI_SKIA_LIB_PREFIX "lib")
  set(ALGUI_SKIA_LIB_SUFFIX ".a")
  set(ALGUI_LEXBOR_PORT posix)
else()
  message(FATAL_ERROR "AlGUI supports Windows, Linux, Android and iOS")
endif()
if(ALGUI_BACKEND STREQUAL "skia")
  set(algui_skia_sources
    src/backend/skia/skia_backend.cpp
    src/backend/skia/skia_backend_canvas.cpp
    src/backend/skia/skia_backend_text.cpp
    src/backend/skia/skia_gl.cpp
    ${algui_skia_port})
  list(APPEND ALGUI_BACKEND_SOURCES ${algui_skia_sources})
  if(ALGUI_SANITIZERS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The prebuilt Skia SDK has no RTTI.
    set_property(SOURCE ${algui_skia_sources} APPEND PROPERTY COMPILE_OPTIONS -fno-sanitize=vptr)
  endif()
  foreach(component skia skparagraph skshaper skunicode_core skunicode_icu)
    set(archive "${ALGUI_SKIA_LIB_DIR}/${ALGUI_SKIA_LIB_PREFIX}${component}${ALGUI_SKIA_LIB_SUFFIX}")
    if(NOT EXISTS "${archive}")
      message(FATAL_ERROR "AlGUI could not find ${archive}. See docs/getting-started.md")
    endif()
    list(APPEND ALGUI_SKIA_ARCHIVES "${archive}")
    list(APPEND ALGUI_SKIA_LIBS "$<BUILD_INTERFACE:${archive}>" "$<INSTALL_INTERFACE:AlGUI::${component}>")
  endforeach()
elseif(WIN32 AND ALGUI_BACKEND STREQUAL "d2d")
  list(APPEND ALGUI_BACKEND_SOURCES
    src/backend/d2d/d2d_backend.cpp
    src/backend/d2d/d2d_backend_canvas.cpp
    src/backend/d2d/d2d_backend_text.cpp
    src/backend/d2d/d2d_backend_image.cpp)
else()
  message(FATAL_ERROR "Choose skia, or d2d on Windows")
endif()

# 统一字体实验：覆盖上面的按平台默认字体（两端都用同一族名）
if(ALGUI_UNIFIED_FONT)
  set(ALGUI_DEMO_FONT "${ALGUI_UNIFIED_FONT_FAMILY}")
  message(STATUS "AlGUI: 统一字体已开启 → ${ALGUI_UNIFIED_FONT_FAMILY}")
endif()

set(ALGUI_SOURCES ${ALGUI_CORE_SOURCES} ${ALGUI_BACKEND_SOURCES})
if(ALGUI_DESKTOP_SERVICES)
  list(APPEND ALGUI_SOURCES src/abi/desktop.cpp ${algui_desktop_port})
else()
  list(APPEND ALGUI_SOURCES src/abi/desktop_disabled.cpp)
endif()
if(ALGUI_BUILD_DECL)
  list(APPEND ALGUI_SOURCES ${ALGUI_DECL_SOURCES})
endif()

if(MSVC)
  # 统一按 UTF-8 解释源文件和字符串。
  add_compile_options(/utf-8 /W4 /permissive- /Zc:__cplusplus /MP)
  # WINVER/_WIN32_WINNT 显式抬到 Win10，才能拿到 DPI_AWARENESS_CONTEXT、
  # D2D1.1 / DXGI1.2 等现代声明（AlGUI 目标平台就是 Win10+）
  add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
                          WINVER=0x0A00 _WIN32_WINNT=0x0A00)
else()
  add_compile_options(-Wall -Wextra)
endif()

if(ALGUI_BUILD_DECL)
  add_library(algui_yyjson STATIC third_party/yyjson/src/yyjson.c)
  target_include_directories(algui_yyjson SYSTEM PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party/yyjson/src>")
  add_library(algui_lexbor STATIC
  third_party/lexbor/source/lexbor/core/array.c
  third_party/lexbor/source/lexbor/core/array_obj.c
  third_party/lexbor/source/lexbor/core/avl.c
  third_party/lexbor/source/lexbor/core/bst.c
  third_party/lexbor/source/lexbor/core/bst_map.c
  third_party/lexbor/source/lexbor/core/conv.c
  third_party/lexbor/source/lexbor/core/diyfp.c
  third_party/lexbor/source/lexbor/core/dobject.c
  third_party/lexbor/source/lexbor/core/dtoa.c
  third_party/lexbor/source/lexbor/core/hash.c
  third_party/lexbor/source/lexbor/core/in.c
  third_party/lexbor/source/lexbor/core/mem.c
  third_party/lexbor/source/lexbor/core/mraw.c
  third_party/lexbor/source/lexbor/core/plog.c
  third_party/lexbor/source/lexbor/core/print.c
  third_party/lexbor/source/lexbor/core/serialize.c
  third_party/lexbor/source/lexbor/core/shs.c
  third_party/lexbor/source/lexbor/core/str.c
  third_party/lexbor/source/lexbor/core/strtod.c
  third_party/lexbor/source/lexbor/core/utils.c
  third_party/lexbor/source/lexbor/css/at_rule.c
  third_party/lexbor/source/lexbor/css/at_rule/state.c
  third_party/lexbor/source/lexbor/css/blank.c
  third_party/lexbor/source/lexbor/css/css.c
  third_party/lexbor/source/lexbor/css/declaration.c
  third_party/lexbor/source/lexbor/css/log.c
  third_party/lexbor/source/lexbor/css/parser.c
  third_party/lexbor/source/lexbor/css/property.c
  third_party/lexbor/source/lexbor/css/property/state.c
  third_party/lexbor/source/lexbor/css/rule.c
  third_party/lexbor/source/lexbor/css/selectors/pseudo.c
  third_party/lexbor/source/lexbor/css/selectors/pseudo_state.c
  third_party/lexbor/source/lexbor/css/selectors/selector.c
  third_party/lexbor/source/lexbor/css/selectors/selectors.c
  third_party/lexbor/source/lexbor/css/selectors/state.c
  third_party/lexbor/source/lexbor/css/state.c
  third_party/lexbor/source/lexbor/css/stylesheet.c
  third_party/lexbor/source/lexbor/css/syntax/anb.c
  third_party/lexbor/source/lexbor/css/syntax/parser.c
  third_party/lexbor/source/lexbor/css/syntax/state.c
  third_party/lexbor/source/lexbor/css/syntax/syntax.c
  third_party/lexbor/source/lexbor/css/syntax/token.c
  third_party/lexbor/source/lexbor/css/syntax/tokenizer.c
  third_party/lexbor/source/lexbor/css/syntax/tokenizer/error.c
  third_party/lexbor/source/lexbor/css/unit.c
  third_party/lexbor/source/lexbor/css/value.c
  third_party/lexbor/source/lexbor/ports/${ALGUI_LEXBOR_PORT}/lexbor/core/memory.c
  )
  target_compile_definitions(algui_lexbor PUBLIC LEXBOR_STATIC)
  target_include_directories(algui_lexbor SYSTEM PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party/lexbor/source>")
  set_target_properties(algui_yyjson algui_lexbor PROPERTIES
    POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
  if(MSVC)
    target_compile_options(algui_yyjson PRIVATE /W0)
    target_compile_options(algui_lexbor PRIVATE /W0)
  else()
    target_compile_options(algui_yyjson PRIVATE -w)
    target_compile_options(algui_lexbor PRIVATE -w)
  endif()
endif()

# ---------------------------------------------------------------- 目标
# 控件只继承公开头搜索路径。私有服务声明在 extras/shared 内由相对路径包含。
# 对象直接并入原有库，静态调用方无需额外链接或指定链接顺序。
add_library(algui_controls_obj OBJECT ${ALGUI_CONTROL_SOURCES})
target_include_directories(algui_controls_obj PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(ALGUI_BUILD_DECL)
  target_include_directories(algui_controls_obj PRIVATE "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party/yyjson/src>")
  target_compile_definitions(algui_controls_obj PRIVATE ALGUI_DOCK_HAVE_YYJSON=1)
endif()
set_target_properties(algui_controls_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
include(cmake/abi_exports.cmake)
set(algui_generated "${CMAKE_CURRENT_BINARY_DIR}/generated")
algui_generate_exports("${algui_generated}")
set(algui_entries_gen_cpp "${algui_generated}/algui_entries_gen.cpp")
set_source_files_properties("${algui_entries_gen_cpp}" PROPERTIES GENERATED TRUE)
add_library(algui_exports_obj OBJECT
  src/abi/exports.cpp
  "${algui_entries_gen_cpp}")
# Keep generated inputs visible even to Ninja builds where localized MSVC
# /showIncludes output does not match the prefix detected during configure.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
  set_property(SOURCE
    extras/base/edit_box.cpp
    extras/base/edit_box_layout.cpp
    extras/base/edit_box_edit.cpp
    extras/base/edit_box_paint.cpp
    extras/base/layout_ctl.cpp
    extras/list_view/list_view_ctl.cpp
    extras/list_view/list_view_model.cpp
    extras/list_view/list_view_events.cpp
    extras/list_view/list_view_api.cpp
    extras/list_view/list_view_paint.cpp
    extras/list_view/list_view_edit.cpp
    APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/extras/shared/scroll_motion.h")
endif()
set_property(SOURCE src/abi/exports.cpp APPEND PROPERTY OBJECT_DEPENDS
  "${algui_generated}/algui_host_api_init_gen.h")
set_property(SOURCE "${algui_entries_gen_cpp}" APPEND PROPERTY OBJECT_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/abi/exports_common.h")
set_property(SOURCE ${ALGUI_SOURCES} ${ALGUI_CONTROL_SOURCES} APPEND PROPERTY OBJECT_DEPENDS
  "${algui_generated}/algui_private_names.h")
target_include_directories(algui_exports_obj PRIVATE include src "${algui_generated}")
set_target_properties(algui_exports_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
list(APPEND ALGUI_SOURCES $<TARGET_OBJECTS:algui_controls_obj> $<TARGET_OBJECTS:algui_exports_obj>)
if(ALGUI_BUILD_SHARED)
  add_library(algui SHARED ${ALGUI_SOURCES})
  target_compile_definitions(algui_exports_obj PRIVATE ALGUI_BUILD_SHARED)
  set_target_properties(algui algui_controls_obj PROPERTIES CXX_VISIBILITY_PRESET hidden)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(algui PRIVATE "LINKER:--version-script=${algui_generated}/algui.map")
    set_property(TARGET algui APPEND PROPERTY LINK_DEPENDS "${algui_generated}/algui.map")
  endif()
  target_compile_definitions(algui INTERFACE ALGUI_USE_SHARED)
else()
  add_library(algui STATIC ${ALGUI_SOURCES})
endif()

add_library(AlGUI::algui ALIAS algui)
target_compile_definitions(algui PRIVATE ALGUI_DESKTOP_SERVICES=$<BOOL:${ALGUI_DESKTOP_SERVICES}>)
target_compile_features(algui PRIVATE cxx_std_23)
if(ALGUI_HOSTED)
  target_compile_definitions(algui PRIVATE ALGUI_HOSTED=1 "ALGUI_DEFAULT_FONT_FAMILY=\"${ALGUI_DEMO_FONT}\"")
endif()
foreach(target IN ITEMS algui algui_controls_obj)
  if(MSVC)
    target_compile_options(${target} PRIVATE "/FI${algui_generated}/algui_private_names.h")
  else()
    target_compile_options(${target} PRIVATE -include "${algui_generated}/algui_private_names.h")
  endif()
endforeach()

# PlutoSVG v0.0.8 and its pinned PlutoVG dependency, vendored for offline builds.
add_library(algui_svg STATIC
  third_party/plutosvg/source/plutosvg.c
  third_party/plutovg/source/plutovg-blend.c
  third_party/plutovg/source/plutovg-canvas.c
  third_party/plutovg/source/plutovg-font.c
  third_party/plutovg/source/plutovg-ft-math.c
  third_party/plutovg/source/plutovg-ft-raster.c
  third_party/plutovg/source/plutovg-ft-stroker.c
  third_party/plutovg/source/plutovg-matrix.c
  third_party/plutovg/source/plutovg-paint.c
  third_party/plutovg/source/plutovg-path.c
  third_party/plutovg/source/plutovg-rasterize.c
  third_party/plutovg/source/plutovg-surface.c)
target_include_directories(algui_svg SYSTEM PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party/plutosvg/source>" "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party/plutovg/include>")
target_compile_definitions(algui_svg PUBLIC PLUTOVG_BUILD_STATIC PLUTOSVG_BUILD_STATIC)
set_target_properties(algui_svg PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
if(MSVC)
  target_compile_options(algui_svg PRIVATE /W0)
endif()
target_link_libraries(algui PRIVATE algui_svg)

target_include_directories(algui
  PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(ALGUI_BUILD_DECL)
  target_link_libraries(algui PRIVATE algui_yyjson algui_lexbor)
endif()

if(ALGUI_BACKEND STREQUAL "skia")
  target_include_directories(algui SYSTEM PRIVATE
    "${ALGUI_SKIA_ROOT}"
    "${ALGUI_SKIA_ROOT}/include"
    "${ALGUI_SKIA_ROOT}/modules/skparagraph/include"
    "${ALGUI_SKIA_ROOT}/modules/skshaper/include"
    "${ALGUI_SKIA_ROOT}/modules/skunicode/include"
    "${ALGUI_SKIA_ROOT}/modules/skcms"
    "${ALGUI_SKIA_ROOT}/src/core")
endif()

if(WIN32)
  target_link_libraries(algui PRIVATE dwrite user32 gdi32 ole32 advapi32 comctl32 shell32 windowscodecs)
  if(ALGUI_BACKEND STREQUAL "skia")
    target_link_libraries(algui PRIVATE ${ALGUI_SKIA_LIBS} opengl32)
    set(icu_data "${ALGUI_SKIA_LIB_DIR}/icudtl.dat")
    if(NOT EXISTS "${icu_data}")
      message(FATAL_ERROR "AlGUI could not find ${icu_data}")
    endif()
    add_custom_command(TARGET algui POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${icu_data}" "$<TARGET_FILE_DIR:algui>/icudtl.dat" VERBATIM)
  else()
    target_link_libraries(algui PRIVATE d2d1 windowscodecs dxgi d3d11)
  endif()
elseif(ANDROID)
  target_link_libraries(algui PRIVATE
    "-Wl,--start-group" ${ALGUI_SKIA_LIBS} "-Wl,--end-group" android log m ${CMAKE_DL_LIBS})
elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_link_libraries(algui PRIVATE ${ALGUI_SKIA_LIBS}
    "-framework CoreFoundation" "-framework CoreGraphics" "-framework CoreText"
    "-framework ImageIO")
else()
  find_package(PkgConfig REQUIRED)
  find_package(Threads REQUIRED)
  if(NOT ALGUI_HOSTED)
    pkg_check_modules(ALGUI_X11 REQUIRED IMPORTED_TARGET x11 xcb)
    target_link_libraries(algui PRIVATE PkgConfig::ALGUI_X11)
  endif()
  pkg_check_modules(ALGUI_SKIA_FONTS REQUIRED IMPORTED_TARGET fontconfig freetype2)
  target_link_libraries(algui PRIVATE
    "-Wl,--start-group" ${ALGUI_SKIA_LIBS} "-Wl,--end-group"
    PkgConfig::ALGUI_SKIA_FONTS Threads::Threads ${CMAKE_DL_LIBS})
endif()

if(algui_standalone AND BUILD_TESTING)
  add_library(algui_abi_c_check OBJECT)
  target_include_directories(algui_abi_c_check PRIVATE "${AlGUI_SOURCE_DIR}/include")
  # Include each public header first, twice, then check the aggregate in that order.
  file(GLOB algui_headers CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "include/algui/*.h" "include/algui/*.hpp")
  foreach(header IN LISTS algui_headers)
    get_filename_component(filename "${header}" NAME)
    if(filename STREQUAL "algui_plugin_dispatch.h")
      continue()
    endif()
    set(probe "#include <${header}>\n#include <${header}>\n#include <algui/algui_extras.h>\n")
    foreach(lang IN ITEMS c cpp)
      if(lang STREQUAL "c" AND filename MATCHES "[.]hpp$")
        continue()
      endif()
      set(unit "${CMAKE_CURRENT_BINARY_DIR}/header-tests/${filename}.${lang}")
      file(GENERATE OUTPUT "${unit}" CONTENT "${probe}")
      target_sources(algui_abi_c_check PRIVATE "${unit}")
    endforeach()
  endforeach()
  target_compile_features(algui_abi_c_check PRIVATE cxx_std_20)
endif()

if(ALGUI_HOSTED AND algui_standalone AND BUILD_TESTING AND ALGUI_TEST_DIR AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(algui_host_test "${ALGUI_TEST_DIR}/core/hosted_test.cpp" examples/mobile/scene.cpp examples/mobile/palette.cpp)
  target_include_directories(algui_host_test PRIVATE examples/mobile)
  target_link_libraries(algui_host_test PRIVATE AlGUI::algui)
  add_test(NAME algui_host_test COMMAND algui_host_test)
endif()

if(NOT ALGUI_HOSTED AND (ALGUI_BUILD_DEMO OR (algui_standalone AND BUILD_TESTING)))
  function(algui_demo target)
    add_executable(${target} ${ARGN})
    target_link_libraries(${target} PRIVATE AlGUI::algui)
    if(ALGUI_BACKEND STREQUAL "skia" AND WIN32)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${icu_data}" "$<TARGET_FILE_DIR:${target}>/icudtl.dat" VERBATIM)
    endif()
  endfunction()

  algui_demo(algui_basic examples/basic_window.c)
  if(ALGUI_BUILD_DEMO)
    if(ALGUI_BUILD_DECL)
      algui_demo(algui_gallery
        examples/gallery/gallery_main.cpp
        examples/gallery/gallery_demos_basic.cpp
        examples/gallery/gallery_demos_advanced.cpp)
    endif()
    algui_demo(algui_data_grid examples/data_grid.cpp)
    algui_demo(algui_edit_demo examples/edit_demo.cpp)
    algui_demo(algui_office_demo examples/office.cpp)
    algui_demo(algui_micro_demo
      examples/micro_interactions_demo.cpp
      examples/micro_demo/set_1.cpp
      examples/micro_demo/set_2.cpp
      examples/micro_demo/set_3.cpp
      examples/micro_demo/set_4.cpp
      examples/micro_demo/set_5.cpp
      examples/micro_demo/set_6.cpp
    )
  endif()
  if(algui_standalone AND BUILD_TESTING)
    add_test(NAME algui_basic COMMAND algui_basic --self-test)
    if(ALGUI_TEST_DIR)
      add_subdirectory("${ALGUI_TEST_DIR}" tests)
    endif()
  endif()
endif()

if(algui_standalone AND NOT ALGUI_HOSTED)
  include(cmake/install.cmake)
endif()
