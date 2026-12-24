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

#ifndef RVIZ_MCP_SERVER__RVIZ_TOOLS_HPP_
#define RVIZ_MCP_SERVER__RVIZ_TOOLS_HPP_

#include <functional>
#include <string>
#include <vector>

#include "rviz_mcp_server/tool.hpp"

namespace rviz_common
{
class Display;
class DisplayContext;
class DisplayGroup;
namespace properties
{
class Property;
}  // namespace properties
}  // namespace rviz_common

namespace rviz_mcp_server
{

/// Registers the tools that read RViz, and the ones that only change what RViz
/// draws. Every handler touches RViz's objects, so the registry's tools must be
/// called on the thread that owns them: the endpoint's executor does that.
///
/// `context` must outlive every call of these tools.
void registerRvizTools(ToolRegistry & registry, rviz_common::DisplayContext * context);

/// A display and where it is: the names of its groups and its own, joined by
/// '/', which tells apart displays that share a name in different groups.
struct DisplayEntry
{
  std::string path;
  rviz_common::Display * display;
};

/// Every display under `root`, groups included, depth first in the tree's order.
std::vector<DisplayEntry> collectDisplays(rviz_common::DisplayGroup * root);

/// Changes one property's entry, as to leave out of it what is not wanted.
using EachProperty = std::function<void (rviz_common::properties::Property *, Json &)>;

/// A property and, below it, its children, as JSON. A display's own status
/// list is left out: statusJson() reports it. `each` sees every entry.
Json propertyJson(
  rviz_common::properties::Property * property, int max_depth = 8, const EachProperty & each = {});

/// A property's value, or where it only holds others, their values by name.
Json propertyValues(rviz_common::properties::Property * property);

/// The status a display, or the global one, is carrying: its worst level and
/// each message with its own.
Json statusJson(rviz_common::properties::Property * parent);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__RVIZ_TOOLS_HPP_
