# The radio and bootloader still use the pinned 8.x fork.
set(port_dir "${RADIO_SRC_DIR}/gui/colorlcd/lv96")
set(port_out "${CMAKE_CURRENT_BINARY_DIR}/lv96")
include_directories(BEFORE "${port_dir}" "${ETX_LV96_DIR}")
add_compile_definitions(ETX_LV96 LV_CONF_SKIP LV_USE_PRIVATE_API=1
  LV_COLOR_FORMAT_DEFAULT=LV_COLOR_FORMAT_RGB565 LV_MEM_SIZE=8388608
  LV_USE_FLEX=1 LV_USE_GRID=1 LV_USE_SNAPSHOT=1 LV_USE_QRCODE=1
  LV_FONT_MONTSERRAT_14=1 LV_USE_BIDI=1)
file(GLOB_RECURSE LVGL_SOURCES "${ETX_LV96_DIR}/src/*.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${port_dir}/port.py")
foreach(path core/lv_obj_scroll.c core/lv_obj.c core/lv_obj_style.c widgets/table/lv_table.c)
  set(original "${ETX_LV96_DIR}/src/${path}")
  get_filename_component(filename "${original}" NAME)
  get_filename_component(folder "${original}" DIRECTORY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
  list(REMOVE_ITEM LVGL_SOURCES "${original}")
  list(APPEND LVGL_SOURCES "${port_out}/${filename}")
  set_source_files_properties("${port_out}/${filename}" PROPERTIES INCLUDE_DIRECTORIES "${folder}")
endforeach()
execute_process(COMMAND "${Python3_EXECUTABLE}" "${port_dir}/port.py"
  "${ETX_LV96_DIR}/src" "${port_out}" COMMAND_ERROR_IS_FATAL ANY)
