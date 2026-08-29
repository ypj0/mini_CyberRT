cmake_minimum_required(VERSION 3.20)

project(mini_CyberRT LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)
find_package(Threads REQUIRED)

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

if(BUILD_TESTING AND EXISTS
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/atomic_hash_map_test.cpp")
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

  add_executable(atomic_hash_map_test
    tests/atomic_hash_map_test.cpp
  )
  target_include_directories(atomic_hash_map_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
  )
  target_compile_features(atomic_hash_map_test PRIVATE cxx_std_20)
  target_compile_options(atomic_hash_map_test PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Werror
  )
  target_link_libraries(atomic_hash_map_test PRIVATE
    GTest::gtest_main
    Threads::Threads
  )

  include(GoogleTest)
  gtest_discover_tests(atomic_hash_map_test)
elseif(BUILD_TESTING)
  message(STATUS
    "Test source tests/atomic_hash_map_test.cpp is absent; "
    "skipping GTest target."
  )
endif()
