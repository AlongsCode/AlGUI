# Generate the forwarding boundary and host plugin vtable from the public C prototypes at configure time.
# Private calls stay direct. Only the forwarding translation unit exports symbols.
function(algui_write_if_changed path content)
  set(need_write TRUE)
  if(EXISTS "${path}")
    file(READ "${path}" existing)
    if(existing STREQUAL content)
      set(need_write FALSE)
    endif()
  endif()
  if(need_write)
    file(WRITE "${path}" "${content}")
  endif()
endfunction()

function(algui_generate_exports directory)
  file(GLOB headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/algui/*.h")
  list(SORT headers)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${headers})
  set(aliases "// Generated from the C headers.\n")
  set(includes "")
  set(host_includes "")
  set(entries "")
  set(symbols "    alg_host_api_get;\n")
  set(host_fields "")
  set(host_init "")
  set(plugin_dispatch "")
  # The checked-in table is the slot ledger. Source headers may move or gain
  # declarations anywhere, but existing plugin calls must keep their offsets.
  set(host_header "${CMAKE_CURRENT_SOURCE_DIR}/include/algui/algui_host_api.h")
  file(STRINGS "${host_header}" published_slots REGEX "[*]pfn_[A-Za-z0-9_]+")
  set(host_order "")
  foreach(slot IN LISTS published_slots)
    string(REGEX MATCH "[*]pfn_([A-Za-z0-9_]+)" _ "${slot}")
    set(symbol "${CMAKE_MATCH_1}")
    if(DEFINED published_${symbol})
      message(FATAL_ERROR "Duplicate AlGUI host slot: ${symbol}")
    endif()
    list(APPEND host_order "${symbol}")
    set(published_${symbol} TRUE)
  endforeach()
  # Queries and append operations for which zero is a valid result.
  # Keep their exception fallback consistent with the documented failure value.
  set(negative_failure
    alg_decl_reapply_css alg_run alg_engine_pump alg_engine_wait_sources alg_widget_anim_frame_index alg_widget_kind_of
    alg_widget_get_prop
    algui_accordion_add_group algui_accordion_hit algui_accordion_selected algui_bar_chart_add_series
    algui_code_editor_active_caret_byte algui_code_editor_add_cell algui_code_editor_add_cell_group
    algui_code_editor_add_flow algui_code_editor_add_if_else algui_code_editor_add_row
    algui_color_palette_hit algui_color_palette_hit_at algui_color_palette_index
    algui_color_palette_set_color algui_combo_box_add_item algui_combo_box_find
    algui_combo_box_selected algui_console_add algui_console_add_ex algui_console_add_separator
    algui_console_line_at algui_console_line_side algui_console_line_text algui_console_line_time algui_console_link_at
    algui_console_selected algui_console_text algui_hyperlink_focus_link algui_hyperlink_hit
    algui_hyperlink_hover_link algui_image_view_hit algui_image_view_index algui_ip_address_field
    algui_ip_address_focus_field algui_list_view_add_group algui_list_view_add_row
    algui_list_view_model_row algui_list_view_selected algui_list_view_selected_at
    algui_list_view_selection_anchor algui_list_view_sort_column algui_menu_add_item algui_menu_bar_add
    algui_menu_bar_open algui_message_dialog_hit_button algui_message_dialog_hover_button
    algui_message_dialog_radio_index algui_pie_chart_add_slice algui_prop_grid_add_row
    algui_prop_grid_editing_row algui_prop_grid_selected algui_roll_menu_group_index_of algui_roll_menu_item_index_of
    algui_segmented_add algui_segmented_selected algui_sheet_tabs_active algui_sheet_tabs_add
    algui_splitter_add algui_splitter_handle_locked algui_splitter_orientation
    algui_status_bar_add_panel algui_status_bar_add_spring algui_tab_close_hit algui_tab_hit_test
    algui_tab_selected algui_toolbar_hot algui_toolbar_item_kind algui_tree_child_at algui_tree_first
    algui_tree_hit_test algui_tree_insert algui_tree_node_depth algui_tree_parent algui_tree_selected
    algui_vector_canvas_add_shape)

  foreach(header IN LISTS headers)
    get_filename_component(filename "${header}" NAME)
    if(filename STREQUAL "algui_host_api.h" OR filename STREQUAL "algui_plugin.h" OR filename STREQUAL "algui_plugin_dispatch.h")
      continue()
    endif()
    set(is_decl_header FALSE)
    if(filename STREQUAL "algui_decl.h")
      set(is_decl_header TRUE)
    endif()
    string(APPEND host_includes "#include <algui/${filename}>\n")
    set(emit_entry TRUE)
    if(is_decl_header AND NOT ALGUI_BUILD_DECL)
      set(emit_entry FALSE)
    else()
      string(APPEND includes "#include <algui/${filename}>\n")
    endif()
    file(READ "${header}" text)
    string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " text "${text}")
    string(REGEX REPLACE "//[^\n]*" "" text "${text}")
    string(REGEX MATCHALL "\n[ \t]*ALG_API[ \t]+[^;]+" prototypes "${text}")
    foreach(proto IN LISTS prototypes)
      string(REGEX REPLACE "[ \t\r\n]+" " " proto "${proto}")
      if(NOT proto MATCHES "^ ALG_API ([a-zA-Z0-9_ *]+) ALG_CALL ([a-zA-Z0-9_]+) *\\(([^()]*)\\)$")
        message(FATAL_ERROR "Unsupported AlGUI prototype: ${proto}")
      endif()
      set(ret "${CMAKE_MATCH_1}")
      set(name "${CMAKE_MATCH_2}")
      set(params "${CMAKE_MATCH_3}")
      set(args "")
      set(param_types "")
      if(NOT params STREQUAL "void")
        string(REPLACE "," ";" fields "${params}")
        foreach(field IN LISTS fields)
          string(STRIP "${field}" field)
          if(NOT field MATCHES "[ *]([A-Za-z_][A-Za-z_0-9]*) *(\\[[0-9]*\\])?$")
            message(FATAL_ERROR "Use a named C parameter in ${name}: ${field}")
          endif()
          list(APPEND args "${CMAKE_MATCH_1}")
          string(REGEX REPLACE "[A-Za-z_][A-Za-z_0-9]*( *\\[[0-9]*\\])?$" "" param_type "${field}")
          string(STRIP "${param_type}" param_type)
          list(APPEND param_types "${param_type}")
        endforeach()
        list(JOIN args ", " args)
      endif()
      if(NOT DEFINED published_${name})
        list(APPEND host_order "${name}")
      endif()
      set(host_field_${name} "    ${ret} (ALG_CALL *pfn_${name})(${params});\n")
      set(host_signature_${name} "${ret} ${name}(${param_types})\n")
      if(emit_entry)
        string(APPEND symbols "    ${name};\n")
        string(APPEND aliases "#define ${name} alg_private_${name}\n")
        set(fallback "alg::abi_detail::failure<${ret}>()")
        if(name IN_LIST negative_failure)
          set(fallback "-1")
        endif()
        string(APPEND entries "ALGUI_ENTRY(${ret}, ${name}, (${params}), (${args}), ${fallback})\n")
        set(host_address_${name} "&${name}")
      else()
        set(host_address_${name} "NULL")
      endif()
    endforeach()
  endforeach()
  if(NOT entries)
    message(FATAL_ERROR "No AlGUI public C prototypes found")
  endif()
  set(host_contract "")
  foreach(name IN LISTS host_order)
    if(NOT DEFINED host_field_${name})
      message(FATAL_ERROR "AlGUI plugin ABI: restore removed slot ${name} or bump the ABI version")
    endif()
    string(APPEND host_fields "${host_field_${name}}")
    string(APPEND host_contract "${host_signature_${name}}")
    if(name STREQUAL "alg_widget_reflect_fire_event_ex")
      string(SHA256 host_v2_digest "${host_contract}")
    endif()
    string(APPEND host_init "    ${host_address_${name}},\n")
    string(APPEND plugin_dispatch "#define ${name} (alg_plugin_host_api_()->pfn_${name})\n")
  endforeach()
  # The v2 prefix covers all 1286 initial slots. Appending a new tail does not
  # change the digest. Reordering slots or changing a signature breaks callers.
  if(NOT host_v2_digest STREQUAL "e39d67636a85b3f45aad807b6e9e0bad10952438897be17038fa5aa48ffe4a20")
    message(FATAL_ERROR "AlGUI host API v2 prefix changed (${host_v2_digest}). Restore the released signatures and slot order.")
  endif()

  set(host_api_h
"/* Generated by cmake/abi_exports.cmake. Keep this append-only slot ledger in source control.
   Host function-pointer vtable shared by dynamic AlGUI plugins and static hosts. */
#ifndef ALGUI_ALGUI_HOST_API_H
#define ALGUI_ALGUI_HOST_API_H

${host_includes}
#ifdef __cplusplus
extern \"C\" {
#endif

#define ALG_HOST_API_VERSION 2u

typedef struct alg_host_api {
    uint32_t struct_size;
    uint32_t abi_version;
${host_fields}} alg_host_api;

/* Passed by an AlGUI host when initializing external widget plugins. */
typedef struct alg_plugin_host_ctx {
    uint32_t            struct_size;
    uint32_t            abi_version;
    alg_engine          engine;
    const alg_host_api* host_api;
} alg_plugin_host_ctx;

/* Layout v2: check the fixed header before reading a pointer from a newer tail. */
#define ALG_HOST_API_SIZE_THROUGH(name) \\
    ((uint32_t)(offsetof(alg_host_api, pfn_##name) + sizeof(((alg_host_api*)0)->pfn_##name)))
#define ALG_HOST_API_HAS(api, name) \\
    ((api) && (api)->struct_size >= offsetof(alg_host_api, pfn_##name) + sizeof((api)->pfn_##name) && \\
     (api)->abi_version == ALG_HOST_API_VERSION && (api)->pfn_##name)

static inline int32_t alg_plugin_host_compatible(const alg_plugin_host_ctx* ctx, uint32_t min_size) {
    if (!ctx || ctx->struct_size < sizeof(alg_plugin_host_ctx) ||
        ctx->abi_version != ALG_HOST_API_VERSION || !ctx->engine) return 0;
    const alg_host_api* api = ctx->host_api;
    return ALG_HOST_API_HAS(api, alg_engine_on_release) && api->struct_size >= min_size;
}

ALG_API const alg_host_api* ALG_CALL alg_host_api_get(void);

#ifdef __cplusplus
}
#endif
#endif /* ALGUI_ALGUI_HOST_API_H */
")

  set(plugin_dispatch_h
"/* Generated by cmake/abi_exports.cmake — do not edit manually.
   Included automatically by <algui/algui_plugin.h> for dynamic plugin builds. */
#ifndef ALGUI_ALGUI_PLUGIN_DISPATCH_H
#define ALGUI_ALGUI_PLUGIN_DISPATCH_H

${plugin_dispatch}
#endif /* ALGUI_ALGUI_PLUGIN_DISPATCH_H */
")

  algui_write_if_changed("${host_header}" "${host_api_h}")
  algui_write_if_changed("${CMAKE_CURRENT_SOURCE_DIR}/include/algui/algui_plugin_dispatch.h" "${plugin_dispatch_h}")

  set(entries_gen_cpp
"// Generated by cmake/abi_exports.cmake. Do not edit manually.
#include \"abi/exports_common.h\"

${includes}
${entries}")

  set(host_api_init_gen_h
"// Generated by cmake/abi_exports.cmake. Do not edit manually.
#pragma once

#include <algui/algui_host_api.h>

namespace alg::abi_detail {

inline const alg_host_api& host_api_table() noexcept {
    static const alg_host_api kHostApi = {
        static_cast<uint32_t>(sizeof(alg_host_api)),
        ALG_HOST_API_VERSION,
${host_init}    };
    return kHostApi;
}

} // namespace alg::abi_detail
")

  file(GENERATE OUTPUT "${directory}/algui_private_names.h" CONTENT "${aliases}")
  file(GENERATE OUTPUT "${directory}/algui_entries_gen.cpp" CONTENT "${entries_gen_cpp}")
  file(GENERATE OUTPUT "${directory}/algui_host_api_init_gen.h" CONTENT "${host_api_init_gen_h}")
  if(ALGUI_BUILD_SHARED AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Hidden visibility alone cannot suppress weak symbols from C++ templates.
    file(GENERATE OUTPUT "${directory}/algui.map" CONTENT "{\n  global:\n${symbols}  local: *;\n};\n")
  endif()
endfunction()
