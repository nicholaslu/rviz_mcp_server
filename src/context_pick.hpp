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

#ifndef CONTEXT_PICK_HPP_
#define CONTEXT_PICK_HPP_

#include <optional>
#include <utility>

#include "rviz_mcp_server/scene.hpp"

namespace rviz_common
{
class DisplayContext;
}  // namespace rviz_common

namespace rviz_mcp_server
{

/// Scene::viewSize() of a running RViz.
std::optional<std::pair<int, int>> contextViewSize(rviz_common::DisplayContext * context);

/// Scene::pick() of a running RViz.
ScenePick pickInContext(
  rviz_common::DisplayContext * context, int x1, int y1, int x2, int y2, bool point);

}  // namespace rviz_mcp_server

#endif  // CONTEXT_PICK_HPP_
