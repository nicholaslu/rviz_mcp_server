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
find_package(ZLIB REQUIRED)

# What reads RViz, and the panel that hosts the server, need RViz. They are
# built unless asked not to be, so that the protocol alone can be built and
# tested where RViz is not.
option(RVIZ_MCP_WITH_RVIZ "Build the tools that read RViz, and the panel" ON)

# iOS links everything statically; elsewhere this is a shared library, with one
# exception. RViz Mercury builds rviz_default_plugins as a static library, and
# list_tf_frames casts to its TFWrapper: a shared copy of these libraries would
# carry a second TFWrapper, the cast would fail, and the TF tree would quietly
# lose its parents. So they follow rviz_default_plugins into the application.
set(rviz_mcp_core_library_type SHARED)
if(DEFINED BUILD_SHARED_LIBS AND NOT BUILD_SHARED_LIBS)
  set(rviz_mcp_core_library_type STATIC)
elseif(RVIZ_MCP_WITH_RVIZ)
  find_package(rviz_default_plugins REQUIRED)
  get_target_property(rviz_mcp_default_plugins_type
    rviz_default_plugins::rviz_default_plugins TYPE)
  if(rviz_mcp_default_plugins_type STREQUAL "STATIC_LIBRARY")
    set(rviz_mcp_core_library_type STATIC)
    message(STATUS "rviz_default_plugins is static here: building static libraries")
  endif()
endif()

# The protocol and the transport. Nothing here knows about RViz or Qt: the
# tools that do live in their own library, so this one builds and is tested
# with neither, and can follow RViz if it leaves Qt.
#
# nlohmann/json and cpp-httplib are vendored under third_party/. Both are
# single headers with no dependencies, so an iOS build needs nothing built for
# it, and nothing about either has to be found on the machine.
add_library(rviz_mcp_core ${rviz_mcp_core_library_type}
  src/base64.cpp
  src/endpoint.cpp
  src/http_listener.cpp
  src/network_address.cpp
  src/png_image.cpp
  src/token.cpp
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
# For the capture: reading a PNG back to shrink it, and writing it again.
target_link_libraries(rviz_mcp_core PRIVATE ZLIB::ZLIB)

set(rviz_mcp_targets rviz_mcp_core)

if(RVIZ_MCP_WITH_RVIZ)
  find_package(Qt5 REQUIRED COMPONENTS Core Gui)
  find_package(rclcpp REQUIRED)
  find_package(rviz_common REQUIRED)
  find_package(rviz_default_plugins REQUIRED)
  find_package(rviz_rendering REQUIRED)
  find_package(tf2 REQUIRED)
  find_package(tinyxml2_vendor REQUIRED)
  find_package(TinyXML2 REQUIRED)  # provided by tinyxml2_vendor

  # Qt's meta-object compiler is for the panel alone; nothing else declares a
  # signal or a slot.
  add_library(rviz_mcp_tools ${rviz_mcp_core_library_type}
    src/context_controls.cpp
    src/context_markers.cpp
    src/context_publish.cpp
    src/context_panels.cpp
    src/context_pick.cpp
    src/context_scene.cpp
    src/control_tools.cpp
    src/display_tools.cpp
    src/marker_tools.cpp
    src/operate_tool.cpp
    src/pick_tool.cpp
    src/editing_tools.cpp
    src/manifest_types.cpp
    src/mcp_host.cpp
    src/publish_tools.cpp
    src/rviz_tools.cpp
    src/view_capture.cpp
    src/window_controls.cpp
  )

  target_include_directories(rviz_mcp_tools
    PUBLIC
      $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
      $<INSTALL_INTERFACE:include/${PROJECT_NAME}>
  )
  target_link_libraries(rviz_mcp_tools PUBLIC
    rviz_mcp_core
    Qt5::Core
    Qt5::Gui
    rviz_common::rviz_common
    rviz_default_plugins::rviz_default_plugins
    rviz_rendering::rviz_rendering
    tf2::tf2
  )
  target_link_libraries(rviz_mcp_tools PRIVATE rclcpp::rclcpp tinyxml2::tinyxml2)
  list(APPEND rviz_mcp_targets rviz_mcp_tools)

  # The panel is a widget, so it is built only where rviz_common has widgets;
  # on iOS it does not, and the host there is a native interface instead.
  get_target_property(rviz_mcp_common_definitions
    rviz_common::rviz_common INTERFACE_COMPILE_DEFINITIONS)
  if(rviz_mcp_common_definitions AND
    "RVIZ_NO_QT_WIDGETS" IN_LIST rviz_mcp_common_definitions)
    message(STATUS "rviz_common has no widgets: the panel is not built")
  else()
    find_package(Qt5 REQUIRED COMPONENTS Widgets)
    find_package(pluginlib REQUIRED)

    # The header is named so that moc finds it: it is not beside the source.
    add_library(rviz_mcp_panel SHARED
      include/rviz_mcp_server/mcp_panel.hpp
      src/confirm_box.cpp
      src/frame_file.cpp
      src/mcp_panel.cpp
      src/view_notice.cpp
    )
    set_target_properties(rviz_mcp_panel PROPERTIES AUTOMOC ON)
    target_link_libraries(rviz_mcp_panel PUBLIC
      rviz_mcp_tools
      Qt5::Widgets
      pluginlib::pluginlib
    )
    pluginlib_export_plugin_description_file(rviz_common rviz_mcp_panel_plugin.xml)
    list(APPEND rviz_mcp_targets rviz_mcp_panel)

    install(
      FILES rviz_mcp_panel_plugin.xml
      DESTINATION share/${PROJECT_NAME}
    )

  endif()
endif()

# The libraries find one another beside themselves, so that the panel loads
# without anything on the library path but RViz's own.
if(APPLE)
  set(rviz_mcp_rpath "@loader_path")
else()
  set(rviz_mcp_rpath "$ORIGIN")
endif()
# The build tree uses the same rpath, so that installing does not rewrite it: on macOS
# the rewrite fails, noisily, on a library installed before, and drowns real errors.
# The directories of what is linked are kept too on macOS, where the system drops
# the library path on its way to some programs. On Linux the setup files give
# that path, and a package with such directories in it is not a clean one.
set_target_properties(${rviz_mcp_targets} PROPERTIES
  INSTALL_RPATH "${rviz_mcp_rpath}"
  INSTALL_RPATH_USE_LINK_PATH "${APPLE}"
  BUILD_WITH_INSTALL_RPATH TRUE
)

install(
  TARGETS ${rviz_mcp_targets}
  EXPORT rviz_mcp_server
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

# RViz looks for a class's icon at package://<package>/icons/classes/<name>.svg.
# Installed whether or not the panel is built: RViz Mercury has no Qt panel, but
# draws this icon on its own MCP Server panel from the same file.
install(
  DIRECTORY icons
  DESTINATION share/${PROJECT_NAME}
)

install(
  FILES
    LICENSE
    third_party/nlohmann/LICENSE.MIT
  DESTINATION share/${PROJECT_NAME}
)
# Compiled into the libraries, so its licence goes where they go.
install(
  FILES third_party/httplib/LICENSE
  DESTINATION share/${PROJECT_NAME}
  RENAME LICENSE.cpp-httplib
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

  ament_add_gtest(png_image_test test/png_image_test.cpp)
  if(TARGET png_image_test)
    target_link_libraries(png_image_test rviz_mcp_core)
  endif()

  ament_add_gtest(endpoint_test test/endpoint_test.cpp)
  if(TARGET endpoint_test)
    target_link_libraries(endpoint_test rviz_mcp_core)
    # What the server says its version is, against package.xml.
    ament_package_xml()
    target_compile_definitions(endpoint_test PRIVATE
      PACKAGE_VERSION="${${PROJECT_NAME}_VERSION}")
  endif()

  if(RVIZ_MCP_WITH_RVIZ)
    ament_add_gtest(rviz_tools_test test/rviz_tools_test.cpp)
    if(TARGET rviz_tools_test)
      target_link_libraries(rviz_tools_test rviz_mcp_tools)
      target_compile_definitions(rviz_tools_test PRIVATE
        "RVIZ_MCP_ICON_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/icons/classes/MCP Server.svg\"")
    endif()
  endif()

  if(RVIZ_MCP_WITH_RVIZ)
    ament_add_gtest(editing_tools_test test/editing_tools_test.cpp)
    if(TARGET editing_tools_test)
      target_link_libraries(editing_tools_test rviz_mcp_tools)
    endif()

    ament_add_gtest(manifest_types_test test/manifest_types_test.cpp src/manifest_types.cpp)
    if(TARGET manifest_types_test)
      target_link_libraries(manifest_types_test tinyxml2::tinyxml2)
      target_include_directories(manifest_types_test PRIVATE src)
    endif()

    ament_add_gtest(marker_tools_test test/marker_tools_test.cpp)
    if(TARGET marker_tools_test)
      target_link_libraries(marker_tools_test rviz_mcp_tools)
    endif()

    ament_add_gtest(operate_tool_test test/operate_tool_test.cpp)
    if(TARGET operate_tool_test)
      target_link_libraries(operate_tool_test rviz_mcp_tools)
    endif()

    ament_add_gtest(publish_tools_test test/publish_tools_test.cpp)
    if(TARGET publish_tools_test)
      target_link_libraries(publish_tools_test rviz_mcp_tools)
      target_include_directories(publish_tools_test SYSTEM PRIVATE third_party/httplib)
    endif()

    if(TARGET rviz_mcp_panel)
      ament_add_gtest(frame_file_test test/frame_file_test.cpp)
      if(TARGET frame_file_test)
        target_link_libraries(frame_file_test rviz_mcp_panel)
        target_include_directories(frame_file_test PRIVATE src)
      endif()

      ament_add_gtest(auto_start_test test/auto_start_test.cpp)
      if(TARGET auto_start_test)
        target_link_libraries(auto_start_test rviz_mcp_panel)
        target_include_directories(auto_start_test SYSTEM PRIVATE third_party/httplib)
      endif()

      ament_add_gtest(confirm_box_test test/confirm_box_test.cpp src/confirm_box.cpp)
      if(TARGET confirm_box_test)
        target_link_libraries(confirm_box_test rviz_mcp_core Qt5::Widgets)
        target_include_directories(confirm_box_test PRIVATE src)
      endif()

      ament_add_gtest(window_controls_test
        test/window_controls_test.cpp src/window_controls.cpp)
      if(TARGET window_controls_test)
        target_link_libraries(window_controls_test rviz_mcp_tools rviz_common::rviz_common)
        target_include_directories(window_controls_test PRIVATE src)
      endif()

      ament_add_gtest(view_notice_test test/view_notice_test.cpp src/view_notice.cpp)
      if(TARGET view_notice_test)
        target_link_libraries(view_notice_test Qt5::Widgets)
        target_include_directories(view_notice_test PRIVATE src)
      endif()
    endif()

    ament_add_gtest(mcp_host_test test/mcp_host_test.cpp)
    if(TARGET mcp_host_test)
      target_link_libraries(mcp_host_test rviz_mcp_tools)
      target_include_directories(mcp_host_test SYSTEM PRIVATE third_party/httplib)
    endif()
  endif()

  ament_add_gtest(http_listener_test test/http_listener_test.cpp)
  if(TARGET http_listener_test)
    target_link_libraries(http_listener_test rviz_mcp_core ZLIB::ZLIB)
    target_include_directories(http_listener_test SYSTEM PRIVATE third_party/httplib)
  endif()
endif()

ament_export_include_directories(
  include/${PROJECT_NAME}
  include/${PROJECT_NAME}/third_party
)
# What the exported targets name, so that a package that finds this one finds them too.
ament_export_dependencies(Threads ZLIB)
ament_export_libraries(${rviz_mcp_targets})
ament_export_targets(rviz_mcp_server)
if(RVIZ_MCP_WITH_RVIZ)
  ament_export_dependencies(
    ZLIB Qt5 rclcpp rviz_common rviz_default_plugins rviz_rendering tf2)
endif()

ament_package()
