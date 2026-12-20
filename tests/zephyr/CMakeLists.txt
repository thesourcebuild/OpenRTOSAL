# OpenRTOSAL's Zephyr adapter on native_sim: west build -b native_sim/native/64 <this folder>
# (README.md, Tests); the variants add -- -DEXTRA_CONF_FILE=heap_off.conf, no_mem_pool.conf,
# no_custom_data.conf, no_events.conf or timeout32.conf.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(rtosal_zephyr_test C)

set(RTOSAL_DIR ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE src/main.c ${RTOSAL_DIR}/src/rtosal_zephyr.c)
target_include_directories(app PRIVATE ${RTOSAL_DIR}/src)
# Zephyr's own headers fail -pedantic, -Wconversion and -Wundef: system includes.
target_include_directories(app SYSTEM PRIVATE ${ZEPHYR_BASE}/include
                                              ${CMAKE_BINARY_DIR}/zephyr/include/generated)
# The full warning set, as errors, on OpenRTOSAL's adapter.
set_source_files_properties(${RTOSAL_DIR}/src/rtosal_zephyr.c PROPERTIES COMPILE_OPTIONS
  "-Wall;-Wextra;-Wpedantic;-Wshadow;-Wconversion;-Wundef;-Wstrict-prototypes;\
-Wmissing-prototypes;-Werror")
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
