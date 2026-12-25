# OpenRTOSAL's CMSIS-RTOS2 adapter on Zephyr's CMSIS layer, native_sim: every adapter function
# is linked, and the app runs the queue-size check, time, event flags, timers, thread flags,
# memory pools, threads nobody joins, calloc and free, sleep and the kernel's state
# (README.md, Tests):
#   west build -b native_sim/native/64 <this folder>
#   build/zephyr/zephyr.exe -stop_at=20    (prints "N checks, 0 failures")
# Variants: -- -DRTOSAL_CMSIS_NO_THREADS=ON (no thread functions but the detached create, for
#           every file), -- -DEXTRA_CONF_FILE=timeout32.conf (32-bit timeouts at 10 kHz: the
#           long-wait cap), and -- -DCONFIG_HEAP_MEM_POOL_SIZE=0 (no system heap: no pools,
#           no calloc)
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
# A build-wide definition: for every file, as the adapter's header requires.
if(RTOSAL_CMSIS_NO_THREADS)
  target_compile_definitions(app PRIVATE RTOSAL_CMSIS_NO_THREADS)
endif()
