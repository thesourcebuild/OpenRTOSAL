# OpenRTOSAL's FreeRTOS adapter compiled (not linked, not run) on FreeRTOS's Windows port,
# MSVC-MingW, with warnings as errors. That port defines portYIELD_FROM_ISR(x) as "return x",
# for its simulated interrupt handlers: the adapter must not expand it in its own functions.
# Windows only, with MSVC and with MinGW:
#   cmake -S tests/freertos_win32 -B build/freertos_win32 -DFREERTOS_KERNEL_PATH=<kernel>
#   cmake --build build/freertos_win32
#   cmake -S tests/freertos_win32 -B build/freertos_win32_mingw -G Ninja
#         -DCMAKE_C_COMPILER=gcc -DFREERTOS_KERNEL_PATH=<kernel>
#   cmake --build build/freertos_win32_mingw
# Tested with FreeRTOS V11.3.3 (the kernel in the CMSIS-FreeRTOS pack, Source/).
cmake_minimum_required(VERSION 3.22) # MSVC's system includes (/external:I)
project(rtosal_freertos_win32 C)

if(NOT WIN32)
  message(FATAL_ERROR "FreeRTOS's Windows port builds on Windows only")
endif()
if(NOT FREERTOS_KERNEL_PATH)
  message(FATAL_ERROR "Give the FreeRTOS kernel: -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>")
endif()

set(RTOSAL_DIR ${CMAKE_CURRENT_LIST_DIR}/../..)
add_library(rtosal_freertos_win32 OBJECT ${RTOSAL_DIR}/src/rtosal_freertos.c)
target_include_directories(rtosal_freertos_win32 PRIVATE ${RTOSAL_DIR}/src
                                                         ${CMAKE_CURRENT_LIST_DIR})
# The kernel's headers as system headers: their own warnings aren't the adapter's (macros
# they define still warn where the adapter expands them).
target_include_directories(rtosal_freertos_win32 SYSTEM PRIVATE
                           ${FREERTOS_KERNEL_PATH}/include
                           ${FREERTOS_KERNEL_PATH}/portable/MSVC-MingW)
set_target_properties(rtosal_freertos_win32 PROPERTIES
  C_STANDARD 99
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF)
if(MSVC)
  target_compile_options(rtosal_freertos_win32 PRIVATE /W4 /WX)
else()
  target_compile_options(rtosal_freertos_win32 PRIVATE -Wall -Wextra -Wpedantic -Wshadow
                         -Wconversion -Wundef -Wstrict-prototypes -Wmissing-prototypes -Werror)
endif()
