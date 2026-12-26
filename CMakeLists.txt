# OpenRTOSAL: RTOS adapters for a library's lock and wake hooks (README.md).
#
# This one file serves three ways:
#   - ESP-IDF component: a project adds this folder to EXTRA_COMPONENT_DIRS and the
#     component that uses it REQUIRES OpenRTOSAL. ESP-IDF names a component after its folder,
#     so the folder must be named OpenRTOSAL.
#   - CMake subdirectory (add_subdirectory()): one INTERFACE library per RTOS,
#     rtosal_<name> (alias OpenRTOSAL::<name>).
#   - Its own project: the same, plus the tests (CMakePresets.json: desktop, sanitize).

# ESP-IDF's early expansion runs a component's CMakeLists.txt in script mode with
# ESP_PLATFORM set (tools/cmake/component.cmake), for its idf_component_register(). Any
# other script-mode run returns at once.
if(CMAKE_SCRIPT_MODE_FILE AND NOT ESP_PLATFORM)
  return()
endif()

# ESP-IDF: the component OpenRTOSAL, with the FreeRTOS adapter (ESP-IDF is FreeRTOS). Its
# time functions read esp_timer, which isn't a common requirement.
if(ESP_PLATFORM)
  idf_component_register(SRCS "src/rtosal_freertos.c"
                         INCLUDE_DIRS "src"
                         PRIV_REQUIRES esp_timer)
  return()
endif()

# The range sets CMP0092 (no default /W3 in MSVC's flags) and CMP0126 to NEW.
cmake_minimum_required(VERSION 3.14...3.30)

# Two libraries that both add OpenRTOSAL get one set of targets.
if(TARGET rtosal_freertos)
  return()
endif()

file(READ "${CMAKE_CURRENT_LIST_DIR}/version" RTOSAL_VERSION)
string(STRIP "${RTOSAL_VERSION}" RTOSAL_VERSION)
project(OpenRTOSAL VERSION ${RTOSAL_VERSION} LANGUAGES C)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(RTOSAL_TOP_LEVEL ON)
else()
  set(RTOSAL_TOP_LEVEL OFF)
endif()
option(RTOSAL_BUILD_TESTS "Build OpenRTOSAL's tests" ${RTOSAL_TOP_LEVEL})
option(RTOSAL_SANITIZE
       "Build everything with AddressSanitizer and UndefinedBehaviorSanitizer (GCC, Clang)" OFF)

if(RTOSAL_SANITIZE)
  if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR "RTOSAL_SANITIZE needs GCC or Clang: the sanitize preset, on Linux, "
                        "macOS or WSL")
  endif()
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all
                      -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# ---------------------------------------------------------------------------------------
#  One INTERFACE library per RTOS: the adapter's source compiles in the consuming target,
#  with its RTOS's include paths and configuration. Link it from one compiled target: the
#  executable, or a library with PRIVATE; INTERFACE libraries may pass it on. A compiled
#  library that links it PUBLIC or INTERFACE compiles it twice (once in the library, once in
#  each consumer), silently, as two copies that may be configured differently.
# ---------------------------------------------------------------------------------------
foreach(rtosal_name freertos cmsis threadx zephyr)
  add_library(rtosal_${rtosal_name} INTERFACE)
  target_sources(rtosal_${rtosal_name} INTERFACE
                 ${CMAKE_CURRENT_LIST_DIR}/src/rtosal_${rtosal_name}.c)
  target_include_directories(rtosal_${rtosal_name} INTERFACE ${CMAKE_CURRENT_LIST_DIR}/src)
  add_library(OpenRTOSAL::${rtosal_name} ALIAS rtosal_${rtosal_name})
endforeach()

# The host's threads: in a build for the host itself, and in a cross build for an operating
# system that has them (Linux, macOS, Windows: CMake sets UNIX or WIN32 there). A bare-metal
# cross build has neither; the Pico SDK's, though, sets UNIX on a Linux host (its
# Platform/PICO.cmake includes UnixPaths), so it is named here.
if(NOT CMAKE_CROSSCOMPILING OR WIN32 OR (UNIX AND NOT CMAKE_SYSTEM_NAME STREQUAL "PICO"))
  # pthreads where FindThreads found them (CMAKE_USE_PTHREADS_INIT: on MSVC Threads_FOUND is
  # true with Win32 threads, which aren't pthreads). Its variables live in this directory's
  # scope: a parent picks by the targets (if(TARGET rtosal_pthread)).
  set(THREADS_PREFER_PTHREAD_FLAG ON)
  find_package(Threads)
  if(CMAKE_USE_PTHREADS_INIT)
    add_library(rtosal_pthread INTERFACE)
    target_sources(rtosal_pthread INTERFACE ${CMAKE_CURRENT_LIST_DIR}/src/rtosal_pthread.c)
    target_include_directories(rtosal_pthread INTERFACE ${CMAKE_CURRENT_LIST_DIR}/src)
    target_link_libraries(rtosal_pthread INTERFACE Threads::Threads)
    add_library(OpenRTOSAL::pthread ALIAS rtosal_pthread)
  endif()

  if(WIN32)
    add_library(rtosal_win32 INTERFACE)
    target_sources(rtosal_win32 INTERFACE ${CMAKE_CURRENT_LIST_DIR}/src/rtosal_win32.c)
    target_include_directories(rtosal_win32 INTERFACE ${CMAKE_CURRENT_LIST_DIR}/src)
    add_library(OpenRTOSAL::win32 ALIAS rtosal_win32)
  endif()
endif()

# ---------------------------------------------------------------------------------------
#  Tests: the host's adapter (Win32 on Windows, MinGW included; else pthread) under real
#  threads, with the full warning set as errors.
# ---------------------------------------------------------------------------------------
if(RTOSAL_BUILD_TESTS)
  if(TARGET rtosal_win32)
    set(RTOSAL_HOST_ADAPTER rtosal_win32)
  elseif(TARGET rtosal_pthread)
    set(RTOSAL_HOST_ADAPTER rtosal_pthread)
  else()
    set(RTOSAL_HOST_ADAPTER "")
    message(STATUS "OpenRTOSAL: no host threads (Win32 or pthreads), so no tests")
  endif()

  if(RTOSAL_HOST_ADAPTER)
    enable_testing()
    add_executable(test_rtosal_threads tests/test_rtosal_threads.c)
    target_link_libraries(test_rtosal_threads PRIVATE ${RTOSAL_HOST_ADAPTER})
    if(WIN32)
      # R32 reads the process's committed memory (GetProcessMemoryInfo()).
      target_link_libraries(test_rtosal_threads PRIVATE psapi)
    endif()
    set_target_properties(test_rtosal_threads PROPERTIES
      C_STANDARD 99
      C_STANDARD_REQUIRED ON
      C_EXTENSIONS OFF)
    if(MSVC)
      target_compile_options(test_rtosal_threads PRIVATE /W4 /WX)
    else()
      target_compile_options(test_rtosal_threads PRIVATE -Wall -Wextra -Wpedantic -Wshadow
                                                         -Wconversion -Wundef
                                                         -Wstrict-prototypes
                                                         -Wmissing-prototypes -Werror)
    endif()
    add_test(NAME test_rtosal_threads COMMAND test_rtosal_threads)
    set_tests_properties(test_rtosal_threads PROPERTIES TIMEOUT 120)

    # On Linux the POSIX mutex's timed lock is pthread_mutex_clocklock(); this second build
    # forces the condition variable that macOS and other C libraries use, so it runs here too.
    if((RTOSAL_HOST_ADAPTER STREQUAL "rtosal_pthread") AND (CMAKE_SYSTEM_NAME STREQUAL "Linux"))
      add_executable(test_rtosal_threads_condvar tests/test_rtosal_threads.c)
      target_link_libraries(test_rtosal_threads_condvar PRIVATE rtosal_pthread)
      target_compile_definitions(test_rtosal_threads_condvar PRIVATE
                                 RTOSAL_PTHREAD_MUTEX_CLOCKLOCK=0)
      set_target_properties(test_rtosal_threads_condvar PROPERTIES
        C_STANDARD 99
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF)
      target_compile_options(test_rtosal_threads_condvar PRIVATE -Wall -Wextra -Wpedantic
                                                                 -Wshadow -Wconversion -Wundef
                                                                 -Wstrict-prototypes
                                                                 -Wmissing-prototypes -Werror)
      add_test(NAME test_rtosal_threads_condvar COMMAND test_rtosal_threads_condvar)
      set_tests_properties(test_rtosal_threads_condvar PROPERTIES TIMEOUT 120)
    endif()

    # The POSIX mutex at the C library's cap of recursive locks, with the pthread mutex calls
    # wrapped by GNU ld's --wrap: so on Linux only.
    if((RTOSAL_HOST_ADAPTER STREQUAL "rtosal_pthread") AND (CMAKE_SYSTEM_NAME STREQUAL "Linux"))
      add_executable(test_rtosal_mutex_cap tests/test_rtosal_mutex_cap.c)
      target_link_libraries(test_rtosal_mutex_cap PRIVATE rtosal_pthread)
      target_link_options(test_rtosal_mutex_cap PRIVATE -Wl,--wrap=pthread_mutex_trylock
                          -Wl,--wrap=pthread_mutex_lock -Wl,--wrap=pthread_mutex_unlock)
      set_target_properties(test_rtosal_mutex_cap PROPERTIES
        C_STANDARD 99
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF)
      target_compile_options(test_rtosal_mutex_cap PRIVATE -Wall -Wextra -Wpedantic -Wshadow
                                                           -Wconversion -Wundef
                                                           -Wstrict-prototypes
                                                           -Wmissing-prototypes -Werror)
      add_test(NAME test_rtosal_mutex_cap COMMAND test_rtosal_mutex_cap)
      set_tests_properties(test_rtosal_mutex_cap PROPERTIES TIMEOUT 30)
    endif()

    # The headers in C++: the helpers' objects pass to the waits and the hook types without a
    # cast. Compiled, never linked. Only here is C++ needed (a project that adds OpenRTOSAL
    # isn't asked for a C++ compiler).
    enable_language(CXX)
    add_library(rtosal_cxx_headers OBJECT tests/cxx_headers.cpp)
    target_include_directories(rtosal_cxx_headers PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src)
    if(MSVC)
      target_compile_options(rtosal_cxx_headers PRIVATE /W4 /WX)
    else()
      target_compile_options(rtosal_cxx_headers PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
  endif()
endif()
