# OpenRTOSAL's CMSIS-RTOS2 adapter on Zephyr's CMSIS layer, native_sim: every adapter function
# is linked, and the app runs the queue-size check (README.md, Tests):
#   west build -b native_sim/native/64 <this folder>
#   build/zephyr/zephyr.exe -stop_at=5    (prints "N checks, 0 failures")
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(rtosal_zephyr_cmsis_test C)

set(RTOSAL_DIR ${CMAKE_CURRENT_LIST_DIR}/../..)
target_sources(app PRIVATE src/main.c ${RTOSAL_DIR}/src/rtosal_cmsis.c)
target_include_directories(app PRIVATE ${RTOSAL_DIR}/src)
# Zephyr gives cmsis_os2.h only to its own library; an application adds this, as Zephyr's own
# CMSIS tests do.
target_include_directories(app PRIVATE ${ZEPHYR_BASE}/include/zephyr/portability)
# Zephyr's own headers fail -pedantic, -Wconversion and -Wundef: system includes.
target_include_directories(app SYSTEM PRIVATE ${ZEPHYR_BASE}/include
                                              ${CMAKE_BINARY_DIR}/zephyr/include/generated)
# The full warning set, as errors, on OpenRTOSAL's adapter.
set(RTOSAL_STRICT -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wundef -Wstrict-prototypes
                  -Wmissing-prototypes -Werror)
set_source_files_properties(${RTOSAL_DIR}/src/rtosal_cmsis.c PROPERTIES COMPILE_OPTIONS
                            "${RTOSAL_STRICT}")
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
