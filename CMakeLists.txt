cmake_minimum_required(VERSION 3.20)

project(mini_CyberRT LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)
find_package(Threads REQUIRED)
find_package(Protobuf REQUIRED)
find_package(fastrtps REQUIRED)

# 让生成头文件保留 proto 相对目录，例如 proto/proto_desc.proto 生成
# proto/proto_desc.pb.h。这样源码中的 include 与安装后的目录结构一致。
set(PROTOBUF_GENERATE_CPP_APPEND_PATH FALSE)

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

# CMW JSON 配置解析。nlohmann/json 作为第三方头文件以 SYSTEM include 引入，
# 不让第三方代码的编译告警影响项目自身的 -Werror 约束。
add_library(mini_cybert_config STATIC
  config/conf_parse.cpp
)
target_include_directories(mini_cybert_config PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_include_directories(mini_cybert_config SYSTEM PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty"
)
target_compile_features(mini_cybert_config PUBLIC cxx_std_20)
target_compile_options(mini_cybert_config PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# CMW 基础运行信息、状态和角色元数据，不依赖 Transport 与 Node。
add_library(mini_cybert_common_runtime STATIC
  binary.cpp
  common/global_data.cpp
  common/file.cpp
)
target_include_directories(mini_cybert_common_runtime PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_common_runtime PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_common_runtime PRIVATE
  mini_cybert_log
)
target_link_libraries(mini_cybert_common_runtime PUBLIC
  mini_cybert_config
)
target_compile_options(mini_cybert_common_runtime PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# 动态插件注册表和已加载库状态必须由主程序和插件共享同一份实例，因此单独
# 构建为共享库。返回对象通过 deleter 持有 LoadedLibrary，保证对象存活期间
# 对应插件不会被 dlclose。
add_library(mini_cybert_class_loader SHARED
  class_loader/shared_library/shared_library.cpp
  class_loader/utility/class_loader_utility.cpp
  class_loader/class_loader.cpp
  class_loader/class_loader_manager.cpp
)
target_include_directories(mini_cybert_class_loader PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_class_loader PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_class_loader PUBLIC
  ${CMAKE_DL_LIBS}
  Threads::Threads
)
target_compile_options(mini_cybert_class_loader PRIVATE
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

# C++20 栈无关协程基础设施。线程库用于 ThreadPoolExecutor 和定时服务；
# Task 本身仍然是 header-only 模板，不依赖 ucontext 或第三方协程库。
add_library(mini_cybert_coroutine INTERFACE)
target_include_directories(mini_cybert_coroutine INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_coroutine INTERFACE cxx_std_20)
target_link_libraries(mini_cybert_coroutine INTERFACE
  Threads::Threads
)

# 原版 CyberRT 的 Protobuf 方案以 message_traits + ProtobufFactory 为核心，
# 不是自定义 DataStream。proto_desc.proto 由 protoc 生成，生成目录是构建目录，
# 不会把机器生成的 .pb.h/.pb.cc 写进源码树。
protobuf_generate_cpp(
  MINI_CYBERT_PROTO_DESC_SOURCES
  MINI_CYBERT_PROTO_DESC_HEADERS
  proto/proto_desc.proto
)
protobuf_generate_cpp(
  MINI_CYBERT_TOPOLOGY_PROTO_SOURCES
  MINI_CYBERT_TOPOLOGY_PROTO_HEADERS
  proto/topology_change.proto
)

add_library(mini_cybert_message STATIC
  message/protobuf_factory.cpp
  ${MINI_CYBERT_PROTO_DESC_SOURCES}
  ${MINI_CYBERT_PROTO_DESC_HEADERS}
)
target_include_directories(mini_cybert_message PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_BINARY_DIR}"
)
target_compile_features(mini_cybert_message PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_message PUBLIC
  protobuf::libprotobuf
)
target_link_libraries(mini_cybert_message PRIVATE
  mini_cybert_log
)
target_compile_options(mini_cybert_message PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# Data 缓冲核心完全由模板组成。mini_cybert_data 只声明头文件位置和已有日志
# 依赖，不引入 DataDispatcher、DataVisitor、event 或 transport。
add_library(mini_cybert_data INTERFACE)
target_include_directories(mini_cybert_data INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_data INTERFACE cxx_std_20)
target_link_libraries(mini_cybert_data INTERFACE
  mini_cybert_log
)

# Scheduler 只负责协程任务的生命周期和停止控制，Executor 决定实际运行线程。
add_library(mini_cybert_scheduler STATIC
  scheduler/runtime.cpp
  scheduler/work_scheduler.cpp
  task/task_manager.cpp
)
target_include_directories(mini_cybert_scheduler PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_scheduler PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_scheduler PUBLIC
  mini_cybert_coroutine
  mini_cybert_data
  Threads::Threads
)
target_link_libraries(mini_cybert_scheduler PRIVATE
  mini_cybert_common_runtime
)

# 周期只读监控。默认由环境变量选择是否启动线程。
add_library(mini_cybert_sysmo STATIC
  sysmo/sysmo.cpp
)
target_include_directories(mini_cybert_sysmo PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_sysmo PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_sysmo PUBLIC
  mini_cybert_scheduler
  mini_cybert_common_runtime
  Threads::Threads
)
target_compile_options(mini_cybert_sysmo PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# CMW 风格的最近消息容器，供后续 Subscriber 的观察模式使用。
add_library(mini_cybert_blocker INTERFACE)
target_include_directories(mini_cybert_blocker INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_blocker INTERFACE cxx_std_20)

# 传输和调度的可选性能事件缓存。业务线程只进行非阻塞 Enqueue，队列满时
# 丢弃采样事件；默认关闭时不会创建后台线程和输出文件。
add_library(mini_cybert_event STATIC
  event/perf_event_cache.cpp
)
target_include_directories(mini_cybert_event PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_event PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_event PUBLIC
  mini_cybert_common_runtime
  Threads::Threads
)
target_compile_options(mini_cybert_event PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# Fast DDS RTPS 后端：Participant、ReaderListener 和 Dispatcher。
add_library(mini_cybert_rtps STATIC
  transport/rtps/participant.cpp
  transport/rtps/reader_listener.cpp
  transport/dispatcher/rtps_dispatcher.cpp
)
target_include_directories(mini_cybert_rtps PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_rtps PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_rtps PUBLIC
  fastrtps
  mini_cybert_message
)
target_compile_options(mini_cybert_rtps PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# CMW 风格传输接口和进程内/共享内存/RTPS 发布订阅后端。
add_library(mini_cybert_transport INTERFACE)
target_include_directories(mini_cybert_transport INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_transport INTERFACE cxx_std_20)
target_link_libraries(mini_cybert_transport INTERFACE
  mini_cybert_rtps
  mini_cybert_event
  mini_cybert_common_runtime
  mini_cybert_message
  Threads::Threads
)

# CMW 风格拓扑注册、RTPS ChangeMsg 广播和变更监听。
add_library(mini_cybert_discovery STATIC
  discovery/topology_bridge.cpp
  ${MINI_CYBERT_TOPOLOGY_PROTO_SOURCES}
  ${MINI_CYBERT_TOPOLOGY_PROTO_HEADERS}
)
target_include_directories(mini_cybert_discovery PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_BINARY_DIR}"
)
target_compile_features(mini_cybert_discovery PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_discovery PUBLIC
  mini_cybert_common_runtime
  mini_cybert_transport
  protobuf::libprotobuf
)
target_compile_options(mini_cybert_discovery PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# CMW 风格 Node、Publisher、Subscriber 和初始化入口。
add_library(mini_cybert_node STATIC
  node/node.cpp
  init.cpp
)
target_include_directories(mini_cybert_node PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_node PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_node PUBLIC
  mini_cybert_transport
  mini_cybert_discovery
  mini_cybert_scheduler
  mini_cybert_blocker
  mini_cybert_message
)
target_link_libraries(mini_cybert_node PRIVATE
  mini_cybert_log
)
target_compile_options(mini_cybert_node PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -Werror
)

# 组件框架建立在 Node、DataVisitor、协程 Scheduler 和 Protobuf 之上。
# 0-4 路消息订阅模板在头文件中，TimerComponent 的实现位于静态库。
add_library(mini_cybert_component STATIC
  component/timer_component.cpp
)
target_include_directories(mini_cybert_component PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_features(mini_cybert_component PUBLIC cxx_std_20)
target_link_libraries(mini_cybert_component PUBLIC
  mini_cybert_node
  mini_cybert_scheduler
  mini_cybert_message
  Threads::Threads
)
target_compile_options(mini_cybert_component PRIVATE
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
  tests/blocker_test.cpp
  tests/cache_buffer_test.cpp
  tests/channel_buffer_test.cpp
  tests/class_loader_test.cpp
  tests/common_infrastructure_test.cpp
  tests/component_test.cpp
  tests/config_test.cpp
  tests/coroutine_test.cpp
  tests/data_dispatcher_test.cpp
  tests/data_notifier_test.cpp
  tests/data_visitor_test.cpp
  tests/data_wait_test.cpp
  tests/for_each_test.cpp
  tests/hybrid_transport_test.cpp
  tests/in_process_transport_test.cpp
  tests/log_test.cpp
  tests/macros_test.cpp
  tests/message_header_test.cpp
  tests/message_traits_test.cpp
  tests/node_test.cpp
  tests/object_pool_test.cpp
  tests/perf_event_test.cpp
  tests/protobuf_factory_test.cpp
  tests/raw_message_test.cpp
  tests/rtps_transport_test.cpp
  tests/scheduler_test.cpp
  tests/signal_test.cpp
  tests/shm_transport_test.cpp
  tests/sysmo_test.cpp
  tests/task_context_test.cpp
  tests/task_manager_test.cpp
  tests/thread_pool_test.cpp
  tests/time_test.cpp
  tests/topology_test.cpp
  tests/topology_remote_test.cpp
  tests/unbounded_queue_test.cpp
  tests/wait_strategy_test.cpp
  tests/work_scheduler_test.cpp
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
  protobuf_generate_cpp(
    MINI_CYBERT_TEST_PROTO_SOURCES
    MINI_CYBERT_TEST_PROTO_HEADERS
    tests/protos/unit_test.proto
  )
  add_library(mini_cybert_test_protos STATIC
    ${MINI_CYBERT_TEST_PROTO_SOURCES}
    ${MINI_CYBERT_TEST_PROTO_HEADERS}
  )
  target_include_directories(mini_cybert_test_protos PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
  )
  target_compile_features(mini_cybert_test_protos PUBLIC cxx_std_20)
  target_link_libraries(mini_cybert_test_protos PUBLIC
    protobuf::libprotobuf
  )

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

  if(EXISTS
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/class_loader/plugin.cpp")
    add_library(class_loader_test_plugin MODULE
      tests/class_loader/plugin.cpp
    )
    target_include_directories(class_loader_test_plugin PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_compile_features(class_loader_test_plugin PRIVATE cxx_std_20)
    target_compile_options(class_loader_test_plugin PRIVATE
      -Wall
      -Wextra
      -Wpedantic
      -Werror
    )
    target_link_libraries(class_loader_test_plugin PRIVATE
      mini_cybert_class_loader
    )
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
    if(test_target MATCHES
        "^(cache_buffer|channel_buffer|data_dispatcher|data_notifier|data_visitor|data_wait)_test$")
      target_link_libraries(${test_target} PRIVATE mini_cybert_data)
    endif()
    if(test_target MATCHES "^(coroutine|data_wait)_test$")
      target_link_libraries(${test_target} PRIVATE mini_cybert_coroutine)
    endif()
    if(test_target MATCHES
        "^(scheduler|task_context|task_manager|work_scheduler)_test$")
      target_link_libraries(${test_target} PRIVATE mini_cybert_scheduler)
    endif()
    if(test_target STREQUAL "sysmo_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_sysmo)
    endif()
    if(test_target STREQUAL "blocker_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_blocker)
    endif()
    if(test_target STREQUAL "class_loader_test")
      target_link_libraries(${test_target} PRIVATE
        mini_cybert_class_loader
      )
      target_compile_definitions(${test_target} PRIVATE
        CYBER_CLASS_LOADER_TEST_PLUGIN_PATH="$<TARGET_FILE:class_loader_test_plugin>"
      )
      add_dependencies(
        ${test_target} class_loader_test_plugin
      )
    endif()
    if(test_target STREQUAL "component_test")
      target_link_libraries(${test_target} PRIVATE
        mini_cybert_component
        mini_cybert_test_protos
      )
    endif()
    if(test_target STREQUAL "in_process_transport_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_transport)
    endif()
    if(test_target STREQUAL "hybrid_transport_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_transport)
    endif()
    if(test_target STREQUAL "shm_transport_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_transport)
    endif()
    if(test_target STREQUAL "rtps_transport_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_transport)
    endif()
    if(test_target STREQUAL "common_infrastructure_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_common_runtime)
    endif()
    if(test_target STREQUAL "config_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_common_runtime)
    endif()
    if(test_target STREQUAL "perf_event_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_event)
    endif()
    if(test_target STREQUAL "node_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_node)
    endif()
    if(test_target STREQUAL "topology_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_node)
    endif()
    if(test_target STREQUAL "topology_remote_test")
      target_link_libraries(${test_target} PRIVATE mini_cybert_node)
    endif()
    if(test_target MATCHES
        "^(message_header|message_traits|protobuf_factory|raw_message)_test$")
      target_link_libraries(${test_target} PRIVATE mini_cybert_message)
    endif()
    if(test_target MATCHES
        "^(message_traits|protobuf_factory)_test$")
      target_link_libraries(${test_target} PRIVATE mini_cybert_test_protos)
    endif()

    gtest_discover_tests(${test_target})
  endforeach()
elseif(BUILD_TESTING)
  message(STATUS
    "No configured test sources are present; skipping GTest targets."
  )
endif()
