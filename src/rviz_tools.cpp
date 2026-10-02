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

#include "rviz_mcp_server/rviz_tools.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <QBuffer>  // NOLINT: cpplint cannot handle the include order here
#include <QByteArray>  // NOLINT: cpplint cannot handle the include order here
#include <QColor>  // NOLINT: cpplint cannot handle the include order here
#include <QDir>  // NOLINT: cpplint cannot handle the include order here
#include <QFile>  // NOLINT: cpplint cannot handle the include order here
#include <QImage>  // NOLINT: cpplint cannot handle the include order here
#include <QString>  // NOLINT: cpplint cannot handle the include order here
#include <QTemporaryDir>  // NOLINT: cpplint cannot handle the include order here

#include "rviz_common/display.hpp"
#include "rviz_common/display_context.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/frame_manager_iface.hpp"
#include "rviz_common/properties/bool_property.hpp"
#include "rviz_common/properties/color_property.hpp"
#include "rviz_common/properties/enum_property.hpp"
#include "rviz_common/properties/float_property.hpp"
#include "rviz_common/properties/int_property.hpp"
#include "rviz_common/properties/property.hpp"
#include "rviz_common/properties/quaternion_property.hpp"
#include "rviz_common/properties/status_list.hpp"
#include "rviz_common/properties/status_property.hpp"
#include "rviz_common/properties/string_property.hpp"
#include "rviz_common/properties/vector_property.hpp"
#include "rviz_common/render_panel.hpp"
#include "rviz_common/view_manager.hpp"
#include "rviz_default_plugins/transformation/tf_wrapper.hpp"
#include "rviz_rendering/render_window.hpp"
#include "tf2/buffer_core.h"
#include "tf2/time.h"

namespace rviz_mcp_server
{

namespace properties = rviz_common::properties;
using rviz_common::Display;
using rviz_common::DisplayContext;
using rviz_common::DisplayGroup;
using properties::Property;
using properties::StatusList;
using properties::StatusProperty;

namespace
{

const char * levelName(StatusProperty::Level level)
{
  switch (level) {
    case StatusProperty::Ok:
      return "ok";
    case StatusProperty::Warn:
      return "warning";
    case StatusProperty::Error:
      return "error";
  }
  return "unknown";
}

std::string str(const QString & text)
{
  return text.toStdString();
}

/// The way RViz itself writes a colour, which is also how it reads one.
std::string colorText(const QColor & color)
{
  return std::to_string(color.red()) + "; " + std::to_string(color.green()) + "; " +
         std::to_string(color.blue());
}

/// The kind of editor RViz gives a property, as a word for the model.
const char * typeName(Property * property)
{
  if (dynamic_cast<StatusProperty *>(property)) {return "status";}
  if (dynamic_cast<properties::EnumProperty *>(property)) {return "enum";}
  // EditableEnumProperty and TfFrameProperty are not matched above: they are
  // free text with suggestions, so the value is a string whichever they are.
  if (dynamic_cast<properties::StringProperty *>(property)) {return "string";}
  if (dynamic_cast<properties::BoolProperty *>(property)) {return "bool";}
  if (dynamic_cast<properties::FloatProperty *>(property)) {return "float";}
  if (dynamic_cast<properties::IntProperty *>(property)) {return "int";}
  if (dynamic_cast<properties::ColorProperty *>(property)) {return "color";}
  if (dynamic_cast<properties::QuaternionProperty *>(property)) {return "quaternion";}
  if (dynamic_cast<properties::VectorProperty *>(property)) {return "vector";}
  const QVariant value = property->getValue();
  if (!value.isValid()) {
    return "group";  // a heading over its children
  }
  switch (static_cast<int>(value.type())) {
    case QVariant::Bool:
      return "bool";
    case QVariant::Int:
    case QVariant::UInt:
    case QVariant::LongLong:
    case QVariant::ULongLong:
      return "int";
    case QMetaType::Float:
    case QVariant::Double:
      return "float";
    default:
      return "string";
  }
}

Json valueJson(Property * property)
{
  if (auto * color = dynamic_cast<properties::ColorProperty *>(property)) {
    return colorText(color->getColor());
  }
  if (auto * quaternion = dynamic_cast<properties::QuaternionProperty *>(property)) {
    const auto q = quaternion->getQuaternion();
    return Json{{"x", q.x}, {"y", q.y}, {"z", q.z}, {"w", q.w}};
  }
  if (auto * vector = dynamic_cast<properties::VectorProperty *>(property)) {
    const auto v = vector->getVector();
    return Json{{"x", v.x}, {"y", v.y}, {"z", v.z}};
  }
  const QVariant value = property->getValue();
  switch (static_cast<int>(value.type())) {
    case QVariant::Bool:
      return value.toBool();
    case QVariant::Int:
    case QVariant::LongLong:
      return value.toLongLong();
    case QVariant::UInt:
    case QVariant::ULongLong:
      return value.toULongLong();
    case QMetaType::Float:
    case QVariant::Double:
      return value.toDouble();
    default:
      return str(value.toString());
  }
}

StatusList * statusListOf(Property * parent)
{
  for (int i = 0; parent && i < parent->numChildren(); ++i) {
    if (auto * list = dynamic_cast<StatusList *>(parent->childAt(i))) {
      return list;
    }
  }
  return nullptr;
}

void collectInto(
  DisplayGroup * group, const std::string & prefix, std::vector<DisplayEntry> & entries)
{
  for (int i = 0; group && i < group->numDisplays(); ++i) {
    Display * display = group->getDisplayAt(i);
    if (!display) {
      continue;
    }
    const std::string path = prefix + display->getNameStd();
    entries.push_back({path, display});
    collectInto(qobject_cast<DisplayGroup *>(display), path + "/", entries);
  }
}

/// A group is a display too, but it has no status of its own and its children
/// are listed in their own right; what it adds is only where they sit.
bool isGroup(Display * display)
{
  return qobject_cast<DisplayGroup *>(display) != nullptr;
}

Json displaySummary(const DisplayEntry & entry)
{
  Display * display = entry.display;
  Json summary{
    {"path", entry.path},
    {"name", display->getNameStd()},
    {"class_id", str(display->getClassId())},
    {"enabled", display->isEnabled()},
  };
  if (isGroup(display)) {
    summary["is_group"] = true;
  } else {
    summary["status"] = statusJson(display);
  }
  return summary;
}

ToolResult noSuchDisplay(const std::string & wanted, const std::vector<DisplayEntry> & entries)
{
  std::string message = "No display named '" + wanted + "'. The displays are:";
  for (const auto & entry : entries) {
    message += "\n  " + entry.path;
  }
  return ToolResult::error(message);
}

/// The display a call names, by path or by name. A name two displays share is
/// an error that lists them, not a guess.
struct Found
{
  Display * display = nullptr;
  std::string path;
  ToolResult failure;
};

Found findDisplay(DisplayGroup * root, const std::string & wanted)
{
  const auto entries = collectDisplays(root);
  std::vector<const DisplayEntry *> matches;
  for (const auto & entry : entries) {
    if (entry.path == wanted) {
      matches = {&entry};  // a path is exact
      break;
    }
    if (entry.display->getNameStd() == wanted) {
      matches.push_back(&entry);
    }
  }
  Found found;
  if (matches.empty()) {
    found.failure = noSuchDisplay(wanted, entries);
  } else if (matches.size() > 1) {
    std::string message = "More than one display is named '" + wanted + "'; give its path:";
    for (const auto * match : matches) {
      message += "\n  " + match->path;
    }
    found.failure = ToolResult::error(message);
  } else {
    found.display = matches[0]->display;
    found.path = matches[0]->path;
  }
  return found;
}

Property * globalOptions(DisplayContext * context)
{
  return context->getRootDisplayGroup()->subProp("Global Options");
}

Json globalOptionsJson(DisplayContext * context)
{
  Json result{{"fixed_frame", context->getFixedFrame().toStdString()}};
  if (Property * options = globalOptions(context)) {
    Json properties = Json::array();
    for (int i = 0; i < options->numChildren(); ++i) {
      properties.push_back(propertyJson(options->childAt(i)));
    }
    result["options"] = std::move(properties);
  }
  result["status"] = statusJson(context->getRootDisplayGroup());
  return result;
}

Json tfFramesJson(DisplayContext * context)
{
  auto * frames = context->getFrameManager();
  const auto connector = frames->getConnector().lock();
  const auto wrapper =
    std::dynamic_pointer_cast<rviz_default_plugins::transformation::TFWrapper>(connector);

  std::vector<std::string> names = frames->getAllFrameNames();
  std::sort(names.begin(), names.end());

  Json list = Json::array();
  for (const auto & name : names) {
    Json frame{{"name", name}};
    if (wrapper) {
      std::string parent;
      if (wrapper->getBuffer()->_getParent(name, tf2::TimePointZero, parent)) {
        frame["parent"] = parent;
      } else {
        frame["parent"] = nullptr;  // a root of its tree
      }
    }
    std::string error;
    if (frames->transformHasProblems(name, error)) {
      frame["transform_to_fixed_frame"] = Json{{"ok", false}, {"error", error}};
    } else {
      frame["transform_to_fixed_frame"] = Json{{"ok", true}};
    }
    list.push_back(std::move(frame));
  }

  Json result{
    {"fixed_frame", context->getFixedFrame().toStdString()},
    {"frames", std::move(list)},
    // Without the TF plug-in as the transformer there are names and no tree.
    {"parents_available", wrapper != nullptr},
  };
  if (!wrapper) {
    result["note"] =
      "The transformation plug-in in use is not TF, so the parent of each frame is not known.";
  }
  return result;
}

QByteArray pngOf(const QImage & image)
{
  QByteArray bytes;
  QBuffer buffer(&bytes);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "PNG");
  return bytes;
}

ToolResult captureView(DisplayContext * context, int max_width)
{
  auto * panel = context->getViewManager()->getRenderPanel();
  if (!panel) {
    return ToolResult::error("RViz has no 3D view to capture.");
  }
  // The window can only be read into a file; a directory of its own keeps the
  // file from being anyone else's and takes it away afterwards.
  QTemporaryDir directory;
  if (!directory.isValid()) {
    return ToolResult::error("Could not make a temporary directory for the capture.");
  }
  const QString path = directory.filePath("view.png");
  try {
    panel->getRenderWindow()->captureScreenShot(path.toStdString());
  } catch (const std::exception & error) {
    return ToolResult::error(std::string("Capturing the view failed: ") + error.what());
  }
  QImage image(path);
  if (image.isNull()) {
    return ToolResult::error("RViz did not produce an image of the view.");
  }
  const int full_width = image.width();
  const int full_height = image.height();
  if (image.width() > max_width) {
    image = image.scaledToWidth(max_width, Qt::SmoothTransformation);
  }
  ToolResult result = ToolResult::image(pngOf(image).toBase64().toStdString(), "image/png");
  result.content.push_back(
    Json{{"type", "text"},
      {"text", "The 3D view, " + std::to_string(image.width()) + "x" +
        std::to_string(image.height()) + " (" + std::to_string(full_width) + "x" +
        std::to_string(full_height) + " in RViz)."}});
  return result;
}

Tool makeTool(
  const std::string & name, const std::string & title, const std::string & description,
  Json input_schema, bool read_only, ToolHandler handler)
{
  Tool tool;
  tool.name = name;
  tool.title = title;
  tool.description = description;
  tool.input_schema = std::move(input_schema);
  tool.read_only = read_only;
  tool.handler = std::move(handler);
  return tool;
}

Json noArguments()
{
  return Json{{"type", "object"}, {"additionalProperties", false}};
}

}  // namespace

std::vector<DisplayEntry> collectDisplays(DisplayGroup * root)
{
  std::vector<DisplayEntry> entries;
  collectInto(root, "", entries);
  return entries;
}

Json statusJson(Property * parent)
{
  StatusList * list = statusListOf(parent);
  if (!list) {
    return Json{{"level", "ok"}, {"messages", Json::array()}};
  }
  Json messages = Json::array();
  for (int i = 0; i < list->numChildren(); ++i) {
    if (auto * message = dynamic_cast<StatusProperty *>(list->childAt(i))) {
      messages.push_back(
        Json{{"name", str(message->getName())},
          {"level", levelName(message->getLevel())},
          {"text", str(message->getValue().toString())}});
    }
  }
  return Json{{"level", levelName(list->getLevel())}, {"messages", std::move(messages)}};
}

Json propertyJson(Property * property, int max_depth)
{
  Json json{{"name", str(property->getName())}, {"type", typeName(property)}};
  if (property->getValue().isValid()) {
    json["value"] = valueJson(property);
  }
  const QString description = property->getDescription();
  if (!description.isEmpty()) {
    json["description"] = str(description);
  }
  if (property->getReadOnly()) {
    json["read_only"] = true;
  }
  const bool leaf = dynamic_cast<properties::QuaternionProperty *>(property) ||
    dynamic_cast<properties::VectorProperty *>(property);
  if (!leaf && max_depth > 0) {
    Json children = Json::array();
    for (int i = 0; i < property->numChildren(); ++i) {
      Property * child = property->childAt(i);
      if (dynamic_cast<StatusList *>(child)) {
        continue;  // reported by statusJson()
      }
      children.push_back(propertyJson(child, max_depth - 1));
    }
    if (!children.empty()) {
      json["children"] = std::move(children);
    }
  }
  return json;
}

void registerRvizTools(ToolRegistry & registry, DisplayContext * context)
{
  registry.add(
    makeTool(
      "list_displays", "List displays",
      "List every display in RViz with whether it is enabled and its status: the worst level "
      "(ok, warning, error) and each message, such as 'No transform from [laser] to [map]'. "
      "Start here to find out why something is not showing. A display that is enabled with "
      "status ok but shows 0 messages is not proof that all is well, and not proof that nothing "
      "is publishing: RViz drops messages whose frame has no transform to the fixed frame "
      "without saying so. See the server instructions.",
      noArguments(), true,
      [context](const Json &) {
        Json displays = Json::array();
        int errors = 0;
        int warnings = 0;
        for (const auto & entry : collectDisplays(context->getRootDisplayGroup())) {
          Json summary = displaySummary(entry);
          if (summary.contains("status") && entry.display->isEnabled()) {
            const std::string level = summary["status"]["level"];
            errors += level == "error";
            warnings += level == "warning";
          }
          displays.push_back(std::move(summary));
        }
        return ToolResult::json(
          Json{{"fixed_frame", context->getFixedFrame().toStdString()},
            {"enabled_displays_with_errors", errors},
            {"enabled_displays_with_warnings", warnings},
            {"displays", std::move(displays)}});
      }));

  registry.add(
    makeTool(
      "get_display", "Get a display",
      "Everything one display holds: its status messages and its whole property tree, each "
      "property with its name, type, value and description. Name the display by its name, or by "
      "its path ('Group/Name') if two displays share a name.",
      Json{{"type", "object"},
        {"properties", Json{{"display",
            Json{{"type", "string"}, {"description", "The display's name or path."}}}}},
        {"required", Json::array({"display"})},
        {"additionalProperties", false}},
      true,
      [context](const Json & arguments) {
        if (!arguments.contains("display") || !arguments["display"].is_string()) {
          return ToolResult::error("'display' must be the name or path of a display.");
        }
        const Found found = findDisplay(
          context->getRootDisplayGroup(), arguments["display"].get<std::string>());
        if (!found.display) {
          return found.failure;
        }
        Json result = propertyJson(found.display);
        result["path"] = found.path;
        result["class_id"] = str(found.display->getClassId());
        result["enabled"] = found.display->isEnabled();
        result["status"] = statusJson(found.display);
        return ToolResult::json(result);
      }));

  registry.add(
    makeTool(
      "get_global_options", "Get the global options",
      "RViz's global options: the fixed frame, the background colour, the frame rate and the "
      "default light, with the global status, which says whether the fixed frame exists.",
      noArguments(), true,
      [context](const Json &) {return ToolResult::json(globalOptionsJson(context));}));

  registry.add(
    makeTool(
      "set_fixed_frame", "Set the fixed frame",
      "Change the frame RViz draws everything relative to. This changes only the picture: "
      "nothing is published and no robot moves. The global status follows on RViz's next "
      "frame, so read it again with get_global_options to see whether the frame exists.",
      Json{{"type", "object"},
        {"properties", Json{{"frame",
            Json{{"type", "string"}, {"description", "The frame's name, such as 'map'."}}}}},
        {"required", Json::array({"frame"})},
        {"additionalProperties", false}},
      false,
      [context](const Json & arguments) {
        if (!arguments.contains("frame") || !arguments["frame"].is_string()) {
          return ToolResult::error("'frame' must be a frame name.");
        }
        QString frame = QString::fromStdString(arguments["frame"].get<std::string>()).trimmed();
        if (frame.startsWith('/')) {
          frame.remove(0, 1);  // tf2 does not use a leading slash
        }
        if (frame.isEmpty()) {
          return ToolResult::error("'frame' must not be empty.");
        }
        Property * options = globalOptions(context);
        Property * fixed_frame = options ? options->subProp("Fixed Frame") : nullptr;
        if (!fixed_frame) {
          return ToolResult::error("This RViz has no Fixed Frame property to set.");
        }
        fixed_frame->setValue(frame);
        return ToolResult::json(globalOptionsJson(context));
      }));

  registry.add(
    makeTool(
      "list_tf_frames", "List the TF frames",
      "The transform frames RViz knows, each with its parent (null for the root of a tree) and "
      "whether a transform from it to the fixed frame exists, with the reason when it does not. "
      "Two trees that are not joined, or a frame missing from the list, is why a display "
      "reports 'No transform from [a] to [b]'.",
      noArguments(), true,
      [context](const Json &) {return ToolResult::json(tfFramesJson(context));}));

  registry.add(
    makeTool(
      "capture_view", "Capture the 3D view",
      "A picture of RViz's 3D view as it is now, as a PNG.",
      Json{{"type", "object"},
        {"properties", Json{{"max_width", Json{{"type", "integer"}, {"minimum", 64},
              {"maximum", 4096}, {"default", 1280},
              {"description", "Scale the picture down to at most this many pixels wide."}}}}},
        {"additionalProperties", false}},
      true,
      [context](const Json & arguments) {
        int max_width = 1280;
        if (arguments.contains("max_width")) {
          if (!arguments["max_width"].is_number_integer()) {
            return ToolResult::error("'max_width' must be an integer.");
          }
          max_width = std::clamp(arguments["max_width"].get<int>(), 64, 4096);
        }
        return captureView(context, max_width);
      }));
}

}  // namespace rviz_mcp_server
