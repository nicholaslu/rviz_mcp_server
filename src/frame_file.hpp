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

#ifndef FRAME_FILE_HPP_
#define FRAME_FILE_HPP_

#include <string>

#include <QString>  // NOLINT: cpplint cannot handle the include order here

#include "rviz_common/config.hpp"

namespace rviz_common
{
class Panel;
class VisualizationFrame;
class VisualizationManager;
}  // namespace rviz_common

namespace rviz_mcp_server
{

/// A .rviz file's panel list, without the panels of one class.
struct SplitPanels
{
  rviz_common::Config others;  // a list, possibly empty
  bool found = false;          // whether the file had one of that class
  QString name;                // the first one's name
  int index = 0;               // and its place among the panels
};

SplitPanels splitPanels(const rviz_common::Config & panels, const QString & class_id);

/// The file RViz's window has open.
std::string currentFile(const rviz_common::VisualizationFrame & frame);

/// Open `path` as the window's File > Open does - displays, tools and views,
/// panels, window and dock layout, the window's file name and recent files -
/// except that `keep`, a panel of class `keep_class`, is not destroyed and made
/// again: it is serving the request that asks for this. Where the file has a
/// panel of that class, `keep` takes its name and place; where it has none,
/// `keep` stays, in view. If the file cannot be read nothing changes.
bool openKeepingPanel(
  rviz_common::VisualizationFrame & frame, rviz_common::VisualizationManager & manager,
  rviz_common::Panel & keep, const QString & keep_class, const std::string & path,
  std::string * error);

}  // namespace rviz_mcp_server

#endif  // FRAME_FILE_HPP_
