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

#ifndef RVIZ_MCP_SERVER__OPERATE_HPP_
#define RVIZ_MCP_SERVER__OPERATE_HPP_

#include "rviz_mcp_server/controls.hpp"
#include "rviz_mcp_server/markers.hpp"
#include "rviz_mcp_server/tool.hpp"

namespace rviz_mcp_server
{

/// Register operate, which works panels' controls and interactive markers as a
/// person's hand would. `controls` is nullptr where there are no widgets. Both
/// must outlive the registry's use of them, and whoever shuts the server down
/// has to call markers.reset(), in case a marker is being dragged.
void registerOperateTool(ToolRegistry & tools, Controls * controls, Markers & markers);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__OPERATE_HPP_
