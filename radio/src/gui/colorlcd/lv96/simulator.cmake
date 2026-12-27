# Bootloader sources and compile options stay on the pinned 8.x fork.
set(port_dir "${RADIO_SRC_DIR}/gui/colorlcd/lv96")
set(port_out "${CMAKE_CURRENT_BINARY_DIR}/lv96")
set(port_defs ETX_LV96 LV_CONF_SKIP LV_USE_PRIVATE_API=1
  LV_COLOR_FORMAT_DEFAULT=LV_COLOR_FORMAT_RGB565
  LV_USE_FLEX=1 LV_USE_GRID=1 LV_USE_SNAPSHOT=1 LV_USE_QRCODE=1
  LV_FONT_MONTSERRAT_14=1)
if(NATIVE_BUILD)
  include_directories(BEFORE "${port_dir}" "${ETX_LV96_DIR}")
  add_compile_definitions(${port_defs} LV_MEM_SIZE=8388608 LV_USE_BIDI=1)
else()
  list(APPEND port_defs LV_USE_BIDI=TRANSLATION_IS_RTL LV_USE_THEME_DEFAULT=0
       LV_USE_THEME_BASIC=0 LV_USE_THEME_MONO=0)
endif()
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
if(ETX_HORUS_PORT)
  option(ETX_LV96_SIZE "Use the radio compiler size policy for LVGL instead of -O3" OFF)
  if(NOT ETX_LV96_SIZE)
    set_source_files_properties(${LVGL_SOURCES} PROPERTIES COMPILE_FLAGS -O3)
  endif()
endif()
