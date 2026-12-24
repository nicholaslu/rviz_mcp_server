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

#ifndef RVIZ_MCP_SERVER__SCENE_HPP_
#define RVIZ_MCP_SERVER__SCENE_HPP_

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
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

struct DisplayClass
{
  std::string class_id;
  std::string description;
  /// What Add Display's "By topic" tab would offer it for; often none.
  std::vector<std::string> message_types;
};

struct ToolEntry
{
  std::string name;
  std::string class_id;
  bool current = false;
};

/// What an application does its own way with its .rviz files: it knows which
/// file is open, and what else one holds. Anything left empty is done with the
/// visualization manager alone.
struct ConfigFiles
{
  /// The file being worked on, or empty if there is none to name.
  std::function<std::string()> current;
  std::function<bool(const std::string & path, std::string * error)> load;
  std::function<bool(const std::string & path, std::string * error)> save;
  /// Whether RViz holds changes that are in no file. Without it that cannot be
  /// known, and the answer is taken to be yes.
  std::function<bool()> unsaved;
  /// What loading means beyond the displays, told to the agent with the result.
  std::string load_note;
};

/// One of RViz's panels.
struct PanelInfo
{
  std::string name;
  bool visible = false;
};

/// A panel as the panel tools see it.
struct PanelEntry
{
  std::string name;
  /// Empty where the application's panels are not classes.
  std::string class_id;
  bool visible = false;
};

/// An application's own say over its panels, as McpHost::Application has it.
struct PanelControl
{
  std::function<std::vector<PanelInfo>()> panels;
  std::function<bool(const std::string & name, bool visible)> set_panel_visible;
};

/// One thing picked in the 3D view.
struct PickedObject
{
  /// As the Selection panel names it; empty if it shows nothing for it.
  std::string name;
  /// What the panel shows of it, by name; null if nothing.
  Json properties;
  /// The path of the display it belongs to, or empty if that cannot be told.
  std::string display;
};

/// What is at a place in the 3D view.
struct ScenePick
{
  /// In the Fixed Frame; nothing where RViz can read no depth there.
  std::optional<std::array<double, 3>> point;
  std::vector<PickedObject> objects;
};

/// The parts of RViz the editing tools change. An interface so that the tools
/// are tested without a renderer; every call is made on RViz's thread.
class Scene
{
public:
  virtual ~Scene() = default;

  virtual rviz_common::DisplayGroup * root() = 0;

  virtual std::vector<DisplayClass> displayClasses() = 0;
  /// The dialog that is open, as "the dialog 'Name it'", or nothing. Whatever
  /// opened it is waiting for it, and must not be destroyed meanwhile.
  virtual std::string openDialog() {return "";}

  /// The ROS topics there are now, each with its message types.
  virtual std::map<std::string, std::vector<std::string>> topics() = 0;
  /// A display of this class, in no group yet, or nullptr with the reason.
  virtual rviz_common::Display * makeDisplay(const std::string & class_id, std::string * error) = 0;
  /// Called once the display is in its group.
  virtual void initializeDisplay(rviz_common::Display * display) = 0;
  /// Say the configuration has changed, where a change does not say so itself.
  virtual void configChanged() = 0;
  /// Clear what a display has received and drawn. Without one, do what RViz's
  /// Reset button does: every display, and TF and the time with them.
  virtual bool reset(rviz_common::Display * display) = 0;

  virtual rviz_common::properties::Property * currentView() = 0;
  virtual std::string currentViewClass() = 0;
  virtual std::vector<std::string> viewClasses() = 0;
  virtual void setViewClass(const std::string & class_id) = 0;
  virtual std::vector<std::string> savedViews() = 0;
  /// As the Views panel's Save: the current view, kept under a name.
  virtual void saveView(const std::string & name) = 0;
  /// The saved views are told apart by where they are in savedViews().
  virtual void useSavedView(size_t index) = 0;
  virtual void renameSavedView(size_t index, const std::string & name) = 0;
  virtual void removeSavedView(size_t index) = 0;

  virtual std::string fixedFrame() = 0;
  /// The 3D view's size in the pixels it is drawn in; nothing if it has none.
  virtual std::optional<std::pair<int, int>> viewSize() = 0;
  /// Select what is in the rectangle, in those pixels, as the Select tool does,
  /// and say what that is; with `point`, also where (x1, y1) is in 3D.
  virtual ScenePick pick(int x1, int y1, int x2, int y2, bool point) = 0;

  virtual std::vector<ToolEntry> tools() = 0;
  virtual void setCurrentTool(size_t index) = 0;
  /// Every class of tool there is, whether it is on the toolbar or not.
  virtual std::vector<std::string> toolClasses() = 0;
  /// The settings the Tool Properties panel shows for one.
  virtual rviz_common::properties::Property * toolProperties(size_t index) = 0;
  /// As the toolbar's + and -. False, with the reason, if it will not load.
  virtual bool addTool(const std::string & class_id, std::string * error) = 0;
  virtual void removeTool(size_t index) = 0;

  virtual bool paused() = 0;
  /// As the Time panel's Pause: ROS time and TF stand still.
  virtual void setPaused(bool paused) = 0;

  /// Nothing where this program's panels cannot be managed.
  virtual std::optional<std::vector<PanelEntry>> panels() = 0;
  /// The classes a panel can be made of; none where the panels are a fixed set
  /// that is only shown and closed.
  virtual std::vector<std::string> panelClasses() = 0;
  virtual bool addPanel(
    const std::string & class_id, const std::string & name, std::string * error) = 0;
  virtual bool setPanelVisible(const std::string & name, bool visible) = 0;
  virtual bool removePanel(const std::string & name, std::string * error) = 0;

  /// The configuration as RViz has it now, in the .rviz file format.
  virtual std::string configText() = 0;
  virtual std::string currentFile() = 0;
  /// Whether RViz holds changes that are in no file; nothing if it cannot say.
  virtual std::optional<bool> unsaved() = 0;
  virtual std::string loadNote() = 0;
  virtual bool loadConfig(const std::string & path, std::string * error) = 0;
  virtual bool saveConfig(const std::string & path, std::string * error) = 0;
};

/// The Scene of a running RViz. `context` must outlive it.
std::unique_ptr<Scene> makeContextScene(
  rviz_common::DisplayContext * context, ConfigFiles files = {}, PanelControl panels = {});

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__SCENE_HPP_
