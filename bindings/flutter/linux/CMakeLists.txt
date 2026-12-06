# openhongguo 插件的 Linux 端构建。
#
# 产物两个：
#   libopenhongguo_plugin.so — 本目录 C++ 编出的 MethodChannel 桥；
#   libopenhongguo.so        — CMake 自定义命令从 pin 住的 SDK 源码
#                              （bindings/windowspoc）自动生成，输出到
#                              CMake binary dir，再经 bundled_libraries
#                              拷到应用 bundle 的 lib/ 目录。
#
# 源码目录（可能是只读的 Pub cache）不会被写入：build_linux_sdk.sh 先把
# 需要的 Go 包复制到 binary dir，再以只读模块模式离线编译。
cmake_minimum_required(VERSION 3.14)
set(PROJECT_NAME "openhongguo")
project(${PROJECT_NAME} LANGUAGES CXX)

find_package(Threads REQUIRED)

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
  message(FATAL_ERROR
    "openhongguo Linux plugin only supports x86_64 (found "
    "'${CMAKE_SYSTEM_PROCESSOR}'). Build on Linux x64 or cross-compile "
    "outside this plugin.")
endif()

if(DEFINED ENV{GO} AND NOT "$ENV{GO}" STREQUAL "")
  set(OPENHONGGUO_GO_EXECUTABLE "$ENV{GO}")
else()
  find_program(OPENHONGGUO_GO_EXECUTABLE NAMES go NO_CMAKE_FIND_ROOT_PATH)
endif()
if(NOT OPENHONGGUO_GO_EXECUTABLE)
  message(FATAL_ERROR
    "Go toolchain not found. Install Go >= 1.22 and put it on PATH, or set "
    "GO=/path/to/go before running the Flutter Linux build.")
endif()

get_filename_component(OPENHONGGUO_PLUGIN_REAL_DIR
  "${CMAKE_CURRENT_SOURCE_DIR}" REALPATH)
get_filename_component(OPENHONGGUO_SDK_ROOT
  "${OPENHONGGUO_PLUGIN_REAL_DIR}/../../.." REALPATH)
if(NOT EXISTS "${OPENHONGGUO_SDK_ROOT}/bindings/windowspoc/main.go")
  message(FATAL_ERROR
    "Cannot locate the openhongguo SDK root from "
    "'${CMAKE_CURRENT_SOURCE_DIR}' (resolved '${OPENHONGGUO_SDK_ROOT}'). "
    "The plugin must be used from its bindings/flutter/linux directory.")
endif()
set(OPENHONGGUO_GO_LIB
  "${CMAKE_CURRENT_BINARY_DIR}/libopenhongguo.so")

file(GLOB_RECURSE OPENHONGGUO_GO_SOURCES CONFIGURE_DEPENDS
  "${OPENHONGGUO_SDK_ROOT}/sdk/*.go"
  "${OPENHONGGUO_SDK_ROOT}/adapters/*.go"
  "${OPENHONGGUO_SDK_ROOT}/internal/*.go"
  "${OPENHONGGUO_SDK_ROOT}/bindings/internal/*.go"
  "${OPENHONGGUO_SDK_ROOT}/bindings/windowspoc/*.go")
list(APPEND OPENHONGGUO_GO_SOURCES
  "${OPENHONGGUO_SDK_ROOT}/go.mod"
  "${OPENHONGGUO_SDK_ROOT}/bindings/windowspoc/go.mod")

add_custom_command(
  OUTPUT "${OPENHONGGUO_GO_LIB}"
  COMMAND ${CMAKE_COMMAND} -E env
    "GO=${OPENHONGGUO_GO_EXECUTABLE}"
    sh "${CMAKE_CURRENT_SOURCE_DIR}/build_linux_sdk.sh"
       "${OPENHONGGUO_SDK_ROOT}"
       "${CMAKE_CURRENT_BINARY_DIR}/go-sdk"
       "${OPENHONGGUO_GO_LIB}"
  DEPENDS ${OPENHONGGUO_GO_SOURCES}
    "${CMAKE_CURRENT_SOURCE_DIR}/build_linux_sdk.sh"
  COMMENT "Building libopenhongguo.so from pinned SDK sources"
  VERBATIM)
add_custom_target(openhongguo_go_sdk DEPENDS "${OPENHONGGUO_GO_LIB}")

set(PLUGIN_NAME "openhongguo_plugin")

add_library(${PLUGIN_NAME} SHARED
  "openhongguo_plugin.cc"
  "openhongguo_bridge.cc"
  "openhongguo_bridge_json.cc"
  "openhongguo_worker_pool.cc"
  "openhongguo_control_worker.cc"
  "openhongguo_pending_call.cc"
  "openhongguo_go_library.cc"
)
add_dependencies(${PLUGIN_NAME} openhongguo_go_sdk)

apply_standard_settings(${PLUGIN_NAME})
set_target_properties(${PLUGIN_NAME} PROPERTIES
  CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(${PLUGIN_NAME} PRIVATE FLUTTER_PLUGIN_IMPL)
target_include_directories(${PLUGIN_NAME} PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(${PLUGIN_NAME} INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(${PLUGIN_NAME} PRIVATE
  flutter
  Threads::Threads
  ${CMAKE_DL_LIBS})

# 自动生成的 Linux 共享库随插件一起分发。
set(openhongguo_bundled_libraries
  "${OPENHONGGUO_GO_LIB}"
  PARENT_SCOPE
)

# 不进入正常 App 构建；手动打开时用于 Linux 上的并发 / 关闭冒烟测试。
option(OPENHONGGUO_LINUX_BUILD_TESTS
  "Build the openhongguo Linux bridge smoke test" OFF)
if(OPENHONGGUO_LINUX_BUILD_TESTS)
  add_executable(openhongguo_bridge_smoke
    "test/bridge_smoke.cc"
    "test/overload_tests.cc"
    "openhongguo_bridge.cc"
    "openhongguo_bridge_json.cc"
    "openhongguo_worker_pool.cc"
    "openhongguo_control_worker.cc")
  target_compile_features(openhongguo_bridge_smoke PRIVATE cxx_std_17)
  target_compile_options(openhongguo_bridge_smoke PRIVATE -Wall -Werror)
  target_include_directories(openhongguo_bridge_smoke PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(openhongguo_bridge_smoke PRIVATE Threads::Threads)
  enable_testing()
  add_test(NAME openhongguo_bridge_smoke COMMAND openhongguo_bridge_smoke)
endif()
