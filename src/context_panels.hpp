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

#ifndef CONTEXT_PANELS_HPP_
#define CONTEXT_PANELS_HPP_

#include <optional>
#include <string>
#include <vector>

#include "rviz_mcp_server/scene.hpp"

namespace rviz_common
{
class DisplayContext;
}  // namespace rviz_common

namespace rviz_mcp_server
{

/// Scene's panel functions for the docks of RViz's own window. Where there is
/// none, as in a program that only embeds rviz_common, contextPanels() gives
/// nothing.
std::optional<std::vector<PanelEntry>> contextPanels(rviz_common::DisplayContext * context);
std::vector<std::string> contextPanelClasses(rviz_common::DisplayContext * context);
bool addContextPanel(
  rviz_common::DisplayContext * context, const std::string & class_id, const std::string & name,
  std::string * error);
bool setContextPanelVisible(
  rviz_common::DisplayContext * context, const std::string & name, bool visible);
bool removeContextPanel(
  rviz_common::DisplayContext * context, const std::string & name, std::string * error);

/// Scene's openDialog(); always nothing where there are no widgets.
std::string contextOpenDialog();

/// Sets the Time panel's Pause button, where there is one, so that it shows
/// what is so. It does not take the place of pausing.
void pressContextPause(rviz_common::DisplayContext * context, bool paused);

}  // namespace rviz_mcp_server

#endif  // CONTEXT_PANELS_HPP_
