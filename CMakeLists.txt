cmake_minimum_required(VERSION 3.20)

project(mini_CyberRT LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)
find_package(Threads REQUIRED)

add_library(mini_cybert_log STATIC
  log/logger.cpp
)
target_include_directories(mini_cybert_log PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_log PUBLIC cxx_std_20)
target_compile_definitions(mini_cybert_log PUBLIC
  CMW_PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_options(mini_cybert_log PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

add_library(mini_cybert_time STATIC
  time/duration.cpp
  time/rate.cpp
  time/time.cpp
)
target_include_directories(mini_cybert_time PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_time PUBLIC cxx_std_20)
target_compile_options(mini_cybert_time PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# Keep Debug symbols enabled for the default single-config build.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Add .cpp/.cc/.cxx files below this directory without editing CMakeLists.txt.
set(MINI_CYBERT_CODE_DIR
  "${CMAKE_CURRENT_SOURCE_DIR}/base"
  CACHE PATH "Directory recursively scanned for C++ sources"
)

file(GLOB_RECURSE MINI_CYBERT_SOURCES CONFIGURE_DEPENDS
  "${MINI_CYBERT_CODE_DIR}/*.cpp"
  "${MINI_CYBERT_CODE_DIR}/*.cc"
  "${MINI_CYBERT_CODE_DIR}/*.cxx"
)

file(GLOB_RECURSE MINI_CYBERT_HEADERS CONFIGURE_DEPENDS
  "${MINI_CYBERT_CODE_DIR}/*.h"
  "${MINI_CYBERT_CODE_DIR}/*.hh"
  "${MINI_CYBERT_CODE_DIR}/*.hpp"
  "${MINI_CYBERT_CODE_DIR}/*.hxx"
)

if(MINI_CYBERT_SOURCES)
  add_executable(mini_CyberRT
    ${MINI_CYBERT_SOURCES}
    ${MINI_CYBERT_HEADERS}
  )

  target_include_directories(mini_CyberRT PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
  )

  target_compile_options(mini_CyberRT PRIVATE
    -Wall
    -Wextra
    -Wpedantic
  )
else()
  message(STATUS
    "No C++ sources found below ${MINI_CYBERT_CODE_DIR}; "
    "add a .cpp/.cc/.cxx file to create the mini_CyberRT target."
  )
endif()

# CMake omits this file when the project has no translation units. Replacing it
# on each no-source configure also prevents stale entries after sources move.
if(NOT MINI_CYBERT_SOURCES)
  file(WRITE "${CMAKE_BINARY_DIR}/compile_commands.json" "[]\n")
endif()

set(MINI_CYBERT_TEST_SOURCES
  tests/atomic_hash_map_test.cpp
  tests/atomic_rw_lock_test.cpp
  tests/bounded_queue_test.cpp
  tests/for_each_test.cpp
  tests/log_test.cpp
  tests/macros_test.cpp
  tests/object_pool_test.cpp
  tests/signal_test.cpp
  tests/thread_pool_test.cpp
  tests/time_test.cpp
  tests/unbounded_queue_test.cpp
  tests/wait_strategy_test.cpp
)

if(BUILD_TESTING)
  set(MINI_CYBERT_AVAILABLE_TESTS FALSE)
  foreach(test_source IN LISTS MINI_CYBERT_TEST_SOURCES)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${test_source}")
      set(MINI_CYBERT_AVAILABLE_TESTS TRUE)
    endif()
  endforeach()
endif()

if(MINI_CYBERT_AVAILABLE_TESTS)
  find_package(GTest CONFIG QUIET)
  if(NOT GTest_FOUND)
    include(FetchContent)
    FetchContent_Declare(
      googletest
      URL
        https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
      URL_HASH
        SHA256=8ad598c73ad796e0d8280b082cebd82a630d73e73cd3c70057938a6501bba5d7
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
  endif()

  include(GoogleTest)

  foreach(test_source IN LISTS MINI_CYBERT_TEST_SOURCES)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${test_source}")
      continue()
    endif()

    get_filename_component(test_target "${test_source}" NAME_WE)

    add_executable(${test_target}
      ${test_source}
    )
    target_include_directories(${test_target} PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_compile_features(${test_target} PRIVATE cxx_std_20)
    target_compile_options(${test_target} PRIVATE
      -Wall
      -Wextra
      -Wpedantic
      -Werror
    )
    target_link_libraries(${test_target} PRIVATE
      GTest::gtest_main
      Threads::Threads
      atomic
    )
    if(test_target STREQUAL "log_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_log)
    endif()
    if(test_target STREQUAL "time_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_time)
    endif()

    gtest_discover_tests(${test_target})
  endforeach()
elseif(BUILD_TESTING)
  message(STATUS
    "No configured test sources are present; skipping GTest targets."
  )
endif()
