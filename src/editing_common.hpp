// Copyright 2026 Lu Zhiyuan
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

#ifndef EDITING_COMMON_HPP_
#define EDITING_COMMON_HPP_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "rviz_mcp_server/editing_tools.hpp"
#include "rviz_mcp_server/scene.hpp"
#include "rviz_mcp_server/tool.hpp"

namespace rviz_mcp_server
{

/// Registers the tools for the displays, the Displays panel's part of
/// registerEditingTools().
void registerDisplayTools(
  ToolRegistry & registry, Scene & scene, const std::shared_ptr<EditHistory> & history);

/// Registers pick, which reads what is in the 3D view.
void registerPickTool(ToolRegistry & registry, Scene & scene);

/// What the editing tools' files share.
namespace detail
{

std::string joined(const std::vector<std::string> & items);

std::optional<std::string> stringArgument(const Json & arguments, const char * key);

ToolResult needs(const char * key);

/// A class by its full id, or by the part after the last '/' if only one has it.
std::optional<std::string> resolveClass(
  const std::string & wanted, const std::vector<std::string> & classes);

/// The toolbar tool a call names, by name or class, or by its place in
/// list_tools counted from 1.
std::optional<size_t> toolIndex(Scene & scene, const Json & wanted, ToolResult * failure);

/// The names of a property's children, the ones set_property can name.
std::vector<std::string> childNames(rviz_common::properties::Property * property);

/// Set the property at `path` below `root`; the result says what it holds now,
/// which is not what was asked where the property keeps it within bounds.
ToolResult setBelow(
  rviz_common::properties::Property * root, const std::string & where, const std::string & path,
  const Json & value);

/// Set each property `wanted` names below `root`, and return what could not be;
/// the names of the ones set go to `done`, if it is wanted.
std::vector<std::string> setSeveral(
  rviz_common::properties::Property * root, const std::string & where, const Json & wanted,
  std::vector<std::string> * done);

/// A property as propertyJson() gives it, without the descriptions, which cost
/// more than everything else together; get_display has them. With
/// `with_options`, what each choice offers.
Json briefPropertyJson(
  rviz_common::properties::Property * property, int max_depth, bool with_options = false);

Json objectSchema(Json properties, std::vector<std::string> required = {});

void add(
  ToolRegistry & registry, const char * name, const char * title, const std::string & description,
  Json schema, bool read_only, ToolHandler handler,
  decltype(Tool::confirmation) confirmation = nullptr);

/// Refuses while a dialog is open: a display, a tool or a panel may be waiting
/// for it, and to destroy that then would crash RViz.
std::optional<ToolResult> dialogOpen(Scene & scene);

/// Every change a tool makes goes through here.
void changed(Scene & scene, EditHistory & history);

}  // namespace detail
}  // namespace rviz_mcp_server

#endif  // EDITING_COMMON_HPP_
