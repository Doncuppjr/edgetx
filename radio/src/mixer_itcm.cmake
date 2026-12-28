# Use the existing H750 .iram startup copy. Keep the firmware header,
# main code load address, bootloader link and vector layout unchanged.
set(hot_objects "*freertos.dir/*/tasks.c.obj *freertos.dir/*/port.c.obj *freertos.dir/*/list.c.obj */mixer_scheduler_driver.cpp.obj */mixer_scheduler.cpp.obj */mixer_task.cpp.obj")
set(extra "${LINKER_DIR}/${TARGET_LINKER_DIR}/extra_sections.ld")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${fw_script}" "${LINKER_DIR}/common_text.ld" "${LINKER_DIR}/common_sections.ld" "${extra}")
file(READ "${fw_script}" script)
file(READ "${LINKER_DIR}/common_text.ld" text_sections)
file(READ "${LINKER_DIR}/common_sections.ld" sections)
file(READ "${extra}" ram)
string(REPLACE "*(.text .text* .gnu.linkonce.t.*)"
  "EXCLUDE_FILE (${hot_objects}) *(.text .text* .gnu.linkonce.t.*)" text_sections "${text_sections}")
string(REPLACE "*(.iram)" "*(.iram)\n  *(.text .text* .gnu.linkonce.t.*)" ram "${ram}")
string(REPLACE "INCLUDE extra_sections.ld" "${ram}" sections "${sections}")
string(REPLACE "INCLUDE common_text.ld" "${text_sections}" script "${script}")
string(REPLACE "INCLUDE common_sections.ld" "${sections}" script "${script}")
set(fw_script "${CMAKE_CURRENT_BINARY_DIR}/scheduler.ld")
file(CONFIGURE OUTPUT "${fw_script}" CONTENT "${script}" @ONLY)
set_property(TARGET firmware APPEND PROPERTY LINK_DEPENDS "${fw_script}")
