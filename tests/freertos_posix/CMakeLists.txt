# OpenRTOSAL's FreeRTOS adapter, run on FreeRTOS's POSIX port (Linux, WSL):
#   cmake -S tests/freertos_posix -B build/freertos_posix -DFREERTOS_KERNEL_PATH=<kernel>
#   cmake --build build/freertos_posix && build/freertos_posix/rtosal_freertos_posix
# The kernel is FreeRTOS-Kernel V11 or later (Raspberry Pi's fork works too: OpenWiFiLink's
# lib/FreeRTOS-Kernel). Not part of the default ctest, since it needs the kernel.
# A second build adds -DCMAKE_C_FLAGS=-DINCLUDE_xSemaphoreGetMutexHolder=1 (in another build
# folder): then the unlock checks the mutex's holder, and the test checks that too. A third
# adds -DCMAKE_C_FLAGS=-DconfigSTACK_DEPTH_TYPE=uint16_t (FreeRTOS's default before V11): then
# a detached thread's stack too big for that type is refused, and the test checks that too.
cmake_minimum_required(VERSION 3.20)
project(rtosal_freertos_posix C)

if(NOT FREERTOS_KERNEL_PATH)
  message(FATAL_ERROR "Give the FreeRTOS kernel: -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel>")
endif()
set(K ${FREERTOS_KERNEL_PATH})
set(P ${K}/portable/ThirdParty/GCC/Posix)

find_package(Threads REQUIRED)

# The kernel and its POSIX port, with their own warning set. The port's wait_for_event.c is
# replaced by this folder's copy, which fixes a hang when a task is deleted (see its comment).
add_library(freertos_kernel STATIC
  ${K}/tasks.c ${K}/queue.c ${K}/list.c ${K}/timers.c ${K}/event_groups.c
  ${K}/stream_buffer.c ${K}/portable/MemMang/heap_3.c ${P}/port.c
  ${CMAKE_CURRENT_LIST_DIR}/wait_for_event.c)
target_include_directories(freertos_kernel SYSTEM PUBLIC ${K}/include ${P} ${P}/utils
                                                         ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(freertos_kernel PUBLIC Threads::Threads)

# The test and the adapter, with the full warning set as errors.
add_executable(rtosal_freertos_posix main.c ${CMAKE_CURRENT_LIST_DIR}/../../src/rtosal_freertos.c)
# src/ for the adapter, tests/ for the time-math cases shared with the host test.
target_include_directories(rtosal_freertos_posix PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../src
                                                         ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(rtosal_freertos_posix PRIVATE freertos_kernel)
target_compile_options(rtosal_freertos_posix PRIVATE -Wall -Wextra -Wpedantic -Wshadow
                       -Wconversion -Wundef -Wstrict-prototypes -Wmissing-prototypes -Werror)
