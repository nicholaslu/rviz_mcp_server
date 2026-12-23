// Copyright 2026 Open Source Robotics Foundation, Inc.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef RVIZ_MCP_SERVER__EDITING_TOOLS_HPP_
#define RVIZ_MCP_SERVER__EDITING_TOOLS_HPP_

#include <optional>
#include <map>
#include <memory>
#include <string>

#include "rviz_mcp_server/scene.hpp"
#include "rviz_mcp_server/tool.hpp"

namespace rviz_mcp_server
{

/// Registers the tools that change what RViz shows, and read and write its
/// configuration files. None publishes anything: a tool that is made current
/// acts only when the person clicks in the 3D view. Saving and loading a file
/// ask the person first. `scene` must outlive every call.
/// What the editing tools remember, to know when nothing can be lost by saving
/// or loading. Used on RViz's thread only.
struct EditHistory
{
  /// A tool has changed the configuration since a tool last saved or loaded it.
  /// Kept here because RViz does not notice what changes just after a load.
  bool unwritten = false;
  /// The files these tools made, each with what was last written there.
  std::map<std::string, std::string> made;
};

std::shared_ptr<EditHistory> registerEditingTools(ToolRegistry & registry, Scene & scene);

/// The property at `path` below `root`, its names joined by '/', or nullptr.
rviz_common::properties::Property * findProperty(
  rviz_common::properties::Property * root, const std::string & path);

/// Set a property from a JSON value of the kind its editor takes. Returns why
/// not, having changed nothing.
std::optional<std::string> setPropertyValue(
  rviz_common::properties::Property * property, const Json & value);

/// `path` as a .rviz file to read or write: '~' expanded, absolute, ending in
/// ".rviz". Returns why not. Nothing else on disk is reachable through these tools.
std::optional<std::string> checkConfigPath(const std::string & path, std::string * expanded);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__EDITING_TOOLS_HPP_
