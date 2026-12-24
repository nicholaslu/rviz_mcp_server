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

#include <string>
#include <utility>

#include "rviz_mcp_server/controls.hpp"

#include "editing_common.hpp"  // NOLINT(build/include_subdir): private, beside this file

namespace rviz_mcp_server
{

namespace
{

Json windowJson(const ControlWindow & window)
{
  Json entry{{"window", window.name}, {"kind", window.kind}};
  if (!window.visible) {
    entry["closed"] = true;
  }
  if (!window.title.empty()) {
    entry["title"] = window.title;
  }
  if (!window.note.empty()) {
    entry["note"] = window.note;
  }
  return entry;
}

Json controlJson(const Control & control)
{
  Json entry{{"id", control.id}, {"kind", control.kind}, {"name", control.name}};
  if (control.guessed) {
    entry["name_is_guess"] = true;
  }
  if (!control.which.empty()) {
    entry["which"] = control.which;
  }
  if (!control.value.is_null()) {
    entry["value"] = control.value;
  }
  if (!control.enabled) {
    entry["enabled"] = false;
  }
  if (control.min && control.max && control.kind != "progress") {
    entry["range"] = Json::array({*control.min, *control.max});
  }
  if (!control.options.empty()) {
    entry[control.kind == "list" ? "rows" : "options"] = control.options;
    if (control.option_count > control.options.size()) {
      entry["total"] = control.option_count;
    }
  }
  return entry;
}

}  // namespace

Json contentsJson(const WindowContents & contents)
{
  Json result = windowJson(contents.window);
  if (!contents.text.empty()) {
    result["text"] = contents.text;
  }
  for (const auto & tabs : contents.tabs) {
    result["tabs"].push_back(Json{{"names", tabs.names}, {"open", tabs.current}});
  }
  Json controls = Json::array();
  for (const auto & control : contents.controls) {
    controls.push_back(controlJson(control));
  }
  if (contents.control_count > contents.controls.size()) {
    result["total_controls"] = contents.control_count;
  }
  result["controls"] = std::move(controls);
  return result;
}

void registerControlTools(ToolRegistry & tools, Controls & controls)
{
  Controls * c = &controls;
  detail::add(
    tools, "read_controls", "Read a panel's controls",
    "The buttons, fields and texts of a panel that a package adds to RViz, such as Nav2's, of a "
    "window a display opens, such as MoveIt's MotionPlanning, or of a dialog that is open. "
    "Without 'window', lists them. Only what is shown is read; 'tab' opens a tab first. operate "
    "works the controls. RViz's own panels have their own tools.",
    detail::objectSchema(
      Json{{"window", Json{{"type", "string"}, {"description", "Its name in the list."}}},
        {"tab", Json{{"type", "string"}}}}),
    true,
    [c](const Json & arguments) {
      const auto window = detail::stringArgument(arguments, "window");
      if (!window) {
        Json all = Json::array();
        for (const auto & each : c->windows()) {
          all.push_back(windowJson(each));
        }
        return ToolResult::json(Json{{"windows", std::move(all)}});
      }
      std::string why;
      const auto contents =
      c->read(*window, detail::stringArgument(arguments, "tab").value_or(""), &why);
      return contents ? ToolResult::json(contentsJson(*contents)) : ToolResult::error(why);
    });
}

}  // namespace rviz_mcp_server
