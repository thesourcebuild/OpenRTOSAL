# OpenRTOSAL's ThreadX adapter, run on ThreadX's Linux port (Linux, WSL; 64-bit works):
#   cmake -S tests/threadx_linux -B build/threadx_linux -DTHREADX_PATH=<eclipse-threadx/threadx>
#   cmake --build build/threadx_linux
#   ./build/threadx_linux/rtosal_threadx_linux           X01-X07, X09-X13 (features.c)
#   ./build/threadx_linux/rtosal_threadx_linux_nocheck   X08: built with TX_DISABLE_ERROR_CHECKING
# Each prints "N checks, M failures" and exits 0 only with no failure.
# Not part of the default ctest, since it needs ThreadX's sources.
cmake_minimum_required(VERSION 3.20)
project(rtosal_threadx_linux C)

if(NOT THREADX_PATH)
  message(FATAL_ERROR "Give ThreadX's sources: -DTHREADX_PATH=<eclipse-threadx/threadx>")
endif()

find_package(Threads REQUIRED)

# ThreadX and its Linux port, with their own warning set.
file(GLOB RTOSAL_TX_SOURCES ${THREADX_PATH}/common/src/*.c ${THREADX_PATH}/ports/linux/gnu/src/*.c)
add_library(threadx STATIC ${RTOSAL_TX_SOURCES})
target_include_directories(threadx SYSTEM PUBLIC ${THREADX_PATH}/common/inc
                                                 ${THREADX_PATH}/ports/linux/gnu/inc)
target_compile_definitions(threadx PUBLIC _GNU_SOURCE)
target_link_libraries(threadx PUBLIC Threads::Threads rt)

set(RTOSAL_TX_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wundef
                       -Wstrict-prototypes -Wmissing-prototypes -Werror)

# The test and the adapter, with the full warning set as errors.
add_executable(rtosal_threadx_linux main.c features.c
               ${CMAKE_CURRENT_LIST_DIR}/../../src/rtosal_threadx.c)
target_include_directories(rtosal_threadx_linux PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_link_libraries(rtosal_threadx_linux PRIVATE threadx)
target_compile_options(rtosal_threadx_linux PRIVATE ${RTOSAL_TX_WARNINGS})

# X08: the adapter and a small test calling ThreadX without its error checking. The
# definition only changes which of the library's entry points (_tx_ instead of _txe_) these
# two files call; the library above stays as built.
add_executable(rtosal_threadx_linux_nocheck main_nocheck.c
               ${CMAKE_CURRENT_LIST_DIR}/../../src/rtosal_threadx.c)
target_include_directories(rtosal_threadx_linux_nocheck PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src)
target_compile_definitions(rtosal_threadx_linux_nocheck PRIVATE TX_DISABLE_ERROR_CHECKING)
target_link_libraries(rtosal_threadx_linux_nocheck PRIVATE threadx)
target_compile_options(rtosal_threadx_linux_nocheck PRIVATE ${RTOSAL_TX_WARNINGS})
