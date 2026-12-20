# tests/freertos_pico_smp: OpenRTOSAL's FreeRTOS threads on both cores of a Pico W (FreeRTOS
# SMP, two cores), for the delete that never waits: while the other core still runs a thread,
# delete returns false and the caller calls it again. A project of its own (the Raspberry Pi
# Pico VS Code extension opens it too):
#
#   cmake -S tests/freertos_pico_smp -B build/freertos_pico_smp -G Ninja
#         -DPICO_SDK_PATH=<pico-sdk> -DPICO_TOOLCHAIN_PATH=<arm-none-eabi toolchain>
#         -DFREERTOS_KERNEL_PATH=<FreeRTOS-Kernel with the RP2040 port>
#   cmake --build build/freertos_pico_smp
#
# The kernel is Raspberry Pi's FreeRTOS-Kernel (OpenWiFiLink's lib/FreeRTOS-Kernel works);
# FREERTOS_KERNEL_PATH may also come from the environment. PICO_BOARD is pico_w unless given
# (pico2_w builds too). Copy build/freertos_pico_smp/rtosal_freertos_pico_smp.uf2 to the board
# (hold BOOTSEL while plugging it in) and open its USB serial port: main.c says what it prints.
cmake_minimum_required(VERSION 3.13)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.0)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.0)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================

set(PICO_BOARD pico_w CACHE STRING "Board type")

# Pull in the Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(rtosal_freertos_pico_smp C CXX ASM)

set(CMAKE_C_STANDARD 11)

pico_sdk_init()

# The FreeRTOS kernel: FREERTOS_KERNEL_PATH from the cache (-D) or the environment.
if(NOT FREERTOS_KERNEL_PATH AND DEFINED ENV{FREERTOS_KERNEL_PATH})
  set(FREERTOS_KERNEL_PATH $ENV{FREERTOS_KERNEL_PATH})
endif()
if(NOT FREERTOS_KERNEL_PATH)
  message(FATAL_ERROR "Give the FreeRTOS kernel with the Pico ports in FREERTOS_KERNEL_PATH "
                      "(-D or the environment): Raspberry Pi's "
                      "https://github.com/raspberrypi/FreeRTOS-Kernel")
endif()
if(PICO_PLATFORM STREQUAL "rp2040")
  set(RTOSAL_FREERTOS_PORT RP2040)
elseif(PICO_PLATFORM STREQUAL "rp2350-riscv")
  set(RTOSAL_FREERTOS_PORT RP2350_RISC-V)
else()
  set(RTOSAL_FREERTOS_PORT RP2350_ARM_NTZ)
endif()
set(RTOSAL_FREERTOS_PORTS ${FREERTOS_KERNEL_PATH}/portable/ThirdParty/GCC)
include(${RTOSAL_FREERTOS_PORTS}/${RTOSAL_FREERTOS_PORT}/FreeRTOS_Kernel_import.cmake)

# OpenRTOSAL itself, as a project adds it: the rtosal_freertos library compiles the adapter in
# this executable, with this folder's FreeRTOSConfig.h.
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../.. rtosal)

add_executable(rtosal_freertos_pico_smp main.c)
target_include_directories(rtosal_freertos_pico_smp PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(rtosal_freertos_pico_smp
        pico_stdlib
        rtosal_freertos
        FreeRTOS-Kernel-Heap4
        )

# The test and the adapter with the full warning set as errors (not the SDK's own sources).
set_source_files_properties(main.c ${CMAKE_CURRENT_LIST_DIR}/../../src/rtosal_freertos.c
                            PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wshadow;-Werror")

# The output goes over USB serial and UART0 both.
pico_enable_stdio_usb(rtosal_freertos_pico_smp 1)
pico_enable_stdio_uart(rtosal_freertos_pico_smp 1)

# .uf2, .bin, .hex and .dis next to the .elf
pico_add_extra_outputs(rtosal_freertos_pico_smp)
