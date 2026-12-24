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

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <QString>  // NOLINT: cpplint cannot handle the include order here

#include "rviz_common/display.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/properties/property.hpp"
#include "rviz_mcp_server/rviz_tools.hpp"
#include "editing_common.hpp"

namespace rviz_mcp_server
{

using detail::add;
using detail::changed;
using detail::joined;
using detail::needs;
using detail::objectSchema;
using detail::resolveClass;
using detail::setBelow;
using detail::stringArgument;
using rviz_common::Display;
using rviz_common::DisplayGroup;
using rviz_common::properties::Property;

namespace
{

const char kGlobalOptions[] = "Global Options";

struct FoundDisplay
{
  Display * display = nullptr;
  std::string path;
  ToolResult failure;
};

FoundDisplay findOne(DisplayGroup * root, const std::string & wanted)
{
  const auto entries = collectDisplays(root);
  std::vector<const DisplayEntry *> matches;
  for (const auto & entry : entries) {
    if (entry.path == wanted) {
      matches = {&entry};
      break;
    }
    if (entry.display->getNameStd() == wanted) {
      matches.push_back(&entry);
    }
  }
  FoundDisplay found;
  std::vector<std::string> paths;
  if (matches.size() == 1) {
    found.display = matches[0]->display;
    found.path = matches[0]->path;
    return found;
  }
  if (matches.empty()) {
    for (const auto & entry : entries) {
      paths.push_back(entry.path);
    }
    found.failure = ToolResult::error(
      "No display named '" + wanted + "'. The displays are:" + joined(paths));
  } else {
    for (const auto * match : matches) {
      paths.push_back(match->path);
    }
    found.failure = ToolResult::error(
      "More than one display is named '" + wanted + "'; give its path:" + joined(paths));
  }
  return found;
}

Json displaySchema()
{
  return Json{{"type", "string"}, {"description", "Name, or path 'Group/Name'."}};
}

}  // namespace

void registerDisplayTools(
  ToolRegistry & registry, Scene & scene, const std::shared_ptr<EditHistory> & history)
{
  Scene * s = &scene;

  add(
    registry, "list_display_classes", "List display classes",
    "The kinds of display add_display can add, what each shows and the message types it takes.",
      objectSchema(Json::object()), true,
    [s](const Json &) {
      Json classes = Json::array();
      for (const auto & item : s->displayClasses()) {
        Json entry{{"class_id", item.class_id}, {"description", item.description}};
        if (!item.message_types.empty()) {
          entry["message_types"] = item.message_types;
        }
        classes.push_back(std::move(entry));
      }
      return ToolResult::json(Json{{"classes", std::move(classes)}});
    });

  add(
    registry, "add_display", "Add a display",
    "Add a display, enabled by default. Set its topic with set_property 'Topic'.",
    objectSchema(
      Json{{"class_id", Json{{"type", "string"},
          {"description", "From list_display_classes; 'Grid' will do if unambiguous."}}},
        {"name", Json{{"type", "string"}}}, {"enabled", Json{{"type", "boolean"}}}},
      {"class_id"}),
    false,
    [s, history](const Json & arguments) {
      const auto wanted = stringArgument(arguments, "class_id");
      if (!wanted) {
        return needs("class_id");
      }
      std::vector<std::string> ids;
      for (const auto & item : s->displayClasses()) {
        ids.push_back(item.class_id);
      }
      const auto class_id = resolveClass(*wanted, ids);
      if (!class_id) {
        return ToolResult::error(
          "No display class '" + *wanted + "'; see list_display_classes.");
      }
      const Json enabled = arguments.value("enabled", Json(true));
      if (!enabled.is_boolean()) {
        return ToolResult::error("'enabled' must be true or false.");
      }
      std::string name = stringArgument(arguments, "name").value_or(
        class_id->substr(class_id->rfind('/') + 1));
      // Names are how displays are told apart here, so a second Grid is "Grid2".
      std::vector<std::string> taken;
      for (const auto & entry : collectDisplays(s->root())) {
        taken.push_back(entry.display->getNameStd());
      }
      const std::string base = name;
      for (int i = 2; std::find(taken.begin(), taken.end(), name) != taken.end(); ++i) {
        name = base + std::to_string(i);
      }
      std::string error;
      Display * display = s->makeDisplay(*class_id, &error);
      if (!display) {
        return ToolResult::error("Could not load " + *class_id + ": " + error);
      }
      s->root()->addDisplay(display);
      s->initializeDisplay(display);
      display->setName(QString::fromStdString(name));
      display->setEnabled(enabled.get<bool>());
      changed(*s, *history);
      return ToolResult::json(
        Json{{"added", name}, {"class_id", *class_id}, {"display", propertyJson(display, 2)}});
    });

  add(
    registry, "remove_display", "Remove a display",
    "Remove a display (a group with its contents). Its settings are lost.",
    objectSchema(Json{{"display", displaySchema()}}, {"display"}), false,
    [s, history](const Json & arguments) {
      const auto wanted = stringArgument(arguments, "display");
      if (!wanted) {
        return needs("display");
      }
      const FoundDisplay found = findOne(s->root(), *wanted);
      if (!found.display) {
        return found.failure;
      }
      auto * parent = qobject_cast<DisplayGroup *>(found.display->getParent());
      if (!parent) {
        return ToolResult::error("'" + found.path + "' cannot be removed.");
      }
      // Off first, which stops it subscribing and hides what it draws, then gone
      // at once, as loading a configuration does. Not deleteLater(), which the
      // Displays panel uses: an application that runs no Qt event loop of its
      // own, as RViz Mercury, never gets to it, and the display stays drawn.
      found.display->setEnabled(false);
      parent->takeDisplay(found.display);
      delete found.display;
      changed(*s, *history);
      return ToolResult::json(Json{{"removed", found.path}});
    });

  add(
    registry, "set_display_enabled", "Enable or disable a display",
    "Turn a display on or off.",
    objectSchema(
      Json{{"display", displaySchema()}, {"enabled", Json{{"type", "boolean"}}}},
      {"display", "enabled"}),
    false,
    [s, history](const Json & arguments) {
      const auto wanted = stringArgument(arguments, "display");
      if (!wanted) {
        return needs("display");
      }
      const auto enabled = arguments.find("enabled");
      if (enabled == arguments.end() || !enabled->is_boolean()) {
        return ToolResult::error("'enabled' must be true or false.");
      }
      const FoundDisplay found = findOne(s->root(), *wanted);
      if (!found.display) {
        return found.failure;
      }
      found.display->setEnabled(enabled->get<bool>());
      changed(*s, *history);
      return ToolResult::json(
        Json{{"display", found.path}, {"enabled", found.display->isEnabled()}});
    });

  add(
    registry, "set_property", "Set a property",
    "Change one setting of a display or of 'Global Options'; get_display shows each property's "
    "type and value. Nested ones are 'Parent/Child', such as 'Topic/Reliability Policy'. A "
    "color is 'r; g; b', a vector {x, y, z}. A new topic makes RViz subscribe.",
    objectSchema(
      Json{{"display", displaySchema()}, {"property", Json{{"type", "string"}}},
        {"value", Json{{"description", "Of the property's type."}}}},
      {"display", "property", "value"}),
    false,
    [s, history](const Json & arguments) {
      const auto wanted = stringArgument(arguments, "display");
      const auto property = stringArgument(arguments, "property");
      if (!wanted) {
        return needs("display");
      }
      if (!property) {
        return needs("property");
      }
      if (!arguments.contains("value")) {
        return ToolResult::error("'value' is missing.");
      }
      Property * target = nullptr;
      std::string where = *wanted;
      if (*wanted == kGlobalOptions) {
        target = s->root()->subProp(kGlobalOptions);
      } else {
        const FoundDisplay found = findOne(s->root(), *wanted);
        if (!found.display) {
          return found.failure;
        }
        target = found.display;
        where = found.path;
      }
      ToolResult result = setBelow(target, where, *property, arguments["value"]);
      if (!result.is_error) {
        changed(*s, *history);
      }
      return result;
    });
}

}  // namespace rviz_mcp_server
