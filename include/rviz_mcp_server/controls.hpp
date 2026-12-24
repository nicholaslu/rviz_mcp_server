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

#ifndef RVIZ_MCP_SERVER__CONTROLS_HPP_
#define RVIZ_MCP_SERVER__CONTROLS_HPP_

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "rviz_mcp_server/tool.hpp"

namespace rviz_common
{
class DisplayContext;
}

namespace rviz_mcp_server
{

/// The name the open dialog goes by among the windows.
constexpr char kDialogWindow[] = "dialog";

/// A window whose controls can be read: a panel that a package adds to RViz,
/// one that a display opened for itself, or the dialog that is open.
struct ControlWindow
{
  std::string name;
  std::string kind;   // "panel", "display window" or "dialog"
  bool visible = true;
  std::string title;  // a dialog's
  /// Why its controls are not given, or what else to know; often empty.
  std::string note;
};

/// One thing in a window that a person can work, or that shows how far it is.
struct Control
{
  /// Never given to another control, even once this one is gone.
  int id = 0;
  std::string window;
  /// "button", "checkbox", "radio", "toggle", "choice", "number", "text",
  /// "slider", "list", "password", "progress" or "other".
  std::string kind;
  std::string name;
  /// The name is not the control's own but that of what is beside it.
  bool guessed = false;
  /// Which of several alike in kind and name this is, as "2 of 3"; else empty.
  std::string which;
  bool enabled = true;
  Json value;  // null for what holds none
  std::vector<std::string> options;  // the first of them
  size_t option_count = 0;
  std::optional<double> min;
  std::optional<double> max;
};

struct WindowTabs
{
  std::vector<std::string> names;
  std::string current;
};

struct WindowContents
{
  ControlWindow window;
  std::vector<std::string> text;  // what its labels say, but for names of controls
  std::vector<WindowTabs> tabs;
  std::vector<Control> controls;  // the first of them
  size_t control_count = 0;
};

/// The windows whose controls the tools read and work. RViz's own panels, this
/// server's and its questions are never among them. An interface so that the
/// tools are tested without widgets; called on RViz's thread.
class Controls
{
public:
  virtual ~Controls() = default;

  virtual std::vector<ControlWindow> windows() = 0;

  /// What a window shows now, after bringing it and `tab`, if one is named, to
  /// the front; nothing, and why, if that cannot be.
  virtual std::optional<WindowContents> read(
    const std::string & window, const std::string & tab, std::string * why) = 0;

  /// The control as it is now, or nothing once it is gone or not shown.
  virtual std::optional<Control> find(int id) = 0;

  /// Why a control cannot be pressed, or be given a value; empty if it can.
  virtual std::string whyNotPress(int id) = 0;
  virtual std::string whyNotSet(int id, const Json & value) = 0;

  /// What a person does, so that the panel hears of it as it would from them.
  /// Both return at once, and the control is worked just after: what it sets
  /// off may open a dialog and stay in it.
  virtual void press(int id) = 0;
  virtual void set(int id, const Json & value) = 0;

  /// A line on the dialog that is open in RViz, unless it is this server's
  /// own; empty if none is.
  virtual std::string openDialog() = 0;

  /// The open dialog came of a control that was worked here, so it may be
  /// answered here, whatever window it says it belongs to.
  virtual void allowDialog() = 0;

  /// Outline controls until the function returned is called.
  virtual std::function<void()> outline(const std::vector<int> & ids) = 0;
};

/// The Controls of a running RViz, or nullptr where rviz_common has no widgets
/// and so no such windows. `context` must outlive it.
std::unique_ptr<Controls> makeContextControls(rviz_common::DisplayContext * context);

/// Register read_controls. `controls` must outlive the registry's use of it.
void registerControlTools(ToolRegistry & tools, Controls & controls);

/// A window's contents, as read_controls gives them.
Json contentsJson(const WindowContents & contents);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__CONTROLS_HPP_
