cmake_minimum_required(VERSION 3.10)

project(rviz_mcp_server)

if(NOT CMAKE_CXX_STANDARD)
  set(CMAKE_CXX_STANDARD 17)
endif()

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

find_package(ament_cmake REQUIRED)
find_package(Threads REQUIRED)

# iOS links everything statically; elsewhere this stays a shared library.
if(DEFINED BUILD_SHARED_LIBS AND NOT BUILD_SHARED_LIBS)
  set(rviz_mcp_core_library_type STATIC)
else()
  set(rviz_mcp_core_library_type SHARED)
endif()

# The protocol and the transport. Nothing here knows about RViz or Qt: the
# tools that do live in their own library, so this one builds and is tested
# with neither, and can follow RViz if it leaves Qt.
#
# nlohmann/json and cpp-httplib are vendored under third_party/. Both are
# single headers with no dependencies, so an iOS build needs nothing built for
# it, and nothing about either has to be found on the machine.
add_library(rviz_mcp_core ${rviz_mcp_core_library_type}
  src/endpoint.cpp
  src/http_listener.cpp
  src/tool.cpp
)

target_include_directories(rviz_mcp_core
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party>
    $<INSTALL_INTERFACE:include/${PROJECT_NAME}>
    $<INSTALL_INTERFACE:include/${PROJECT_NAME}/third_party>
)

# The server's own source only: cpp-httplib is a private detail, and SYSTEM
# keeps its warnings out of this package's build.
target_include_directories(rviz_mcp_core SYSTEM PRIVATE third_party/httplib)

target_link_libraries(rviz_mcp_core PUBLIC Threads::Threads)

install(
  TARGETS rviz_mcp_core
  EXPORT rviz_mcp_core
  ARCHIVE DESTINATION lib
  LIBRARY DESTINATION lib
  RUNTIME DESTINATION bin
)

install(
  DIRECTORY include/
  DESTINATION include/${PROJECT_NAME}
)

# Only the JSON header is part of the public interface.
install(
  FILES third_party/nlohmann/json.hpp
  DESTINATION include/${PROJECT_NAME}/third_party/nlohmann
)

install(
  FILES
    LICENSE
    third_party/nlohmann/LICENSE.MIT
  DESTINATION share/${PROJECT_NAME}
)

if(BUILD_TESTING)
  find_package(ament_cmake_copyright REQUIRED)
  find_package(ament_cmake_cppcheck REQUIRED)
  find_package(ament_cmake_cpplint REQUIRED)
  find_package(ament_cmake_lint_cmake REQUIRED)
  find_package(ament_cmake_uncrustify REQUIRED)
  find_package(ament_cmake_xmllint REQUIRED)
  find_package(ament_cmake_gtest REQUIRED)

  # The linters are named one by one, not run through ament_lint_auto, and given
  # the directories to check, so that the vendored headers are left out of them.
  ament_copyright(include src test)
  ament_cppcheck(include src test)
  ament_cpplint(include src test)
  ament_lint_cmake()
  ament_uncrustify(include src test)
  ament_xmllint()

  ament_add_gtest(endpoint_test test/endpoint_test.cpp)
  if(TARGET endpoint_test)
    target_link_libraries(endpoint_test rviz_mcp_core)
  endif()

  ament_add_gtest(http_listener_test test/http_listener_test.cpp)
  if(TARGET http_listener_test)
    target_link_libraries(http_listener_test rviz_mcp_core)
    target_include_directories(http_listener_test SYSTEM PRIVATE third_party/httplib)
  endif()
endif()

ament_export_include_directories(
  include/${PROJECT_NAME}
  include/${PROJECT_NAME}/third_party
)
ament_export_libraries(rviz_mcp_core)
ament_export_targets(rviz_mcp_core)

ament_package()
