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

#include "rviz_mcp_server/editing_tools.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <OgreQuaternion.h>  // NOLINT: cpplint cannot handle the include order here
#include <OgreVector.h>  // NOLINT

#include <QString>  // NOLINT: cpplint cannot handle the include order here
#include <QStringList>  // NOLINT
#ifndef RVIZ_NO_QT_WIDGETS
#include <QComboBox>  // NOLINT: cpplint cannot handle the include order here
#include <QStyleOptionViewItem>  // NOLINT
#endif

#include "rviz_common/display.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/properties/bool_property.hpp"
#include "rviz_common/properties/color_property.hpp"
#include "rviz_common/properties/enum_property.hpp"
#include "rviz_common/properties/float_property.hpp"
#include "rviz_common/properties/int_property.hpp"
#include "rviz_common/properties/parse_color.hpp"
#include "rviz_common/properties/property.hpp"
#include "rviz_common/properties/quaternion_property.hpp"
#include "rviz_common/properties/status_property.hpp"
#include "rviz_common/properties/string_property.hpp"
#include "rviz_common/properties/vector_property.hpp"
#include "rviz_mcp_server/rviz_tools.hpp"

namespace rviz_mcp_server
{

namespace properties = rviz_common::properties;
using properties::Property;
using rviz_common::Display;
using rviz_common::DisplayGroup;

namespace
{

constexpr size_t kMaxConfigBytes = 1024 * 1024;
const char kGlobalOptions[] = "Global Options";

template<typename T, typename = void>
struct ListsOptions : std::false_type {};

template<typename T>
struct ListsOptions<T, std::void_t<
    decltype(std::declval<T &>().refreshOptions()),
    decltype(std::declval<T &>().getOptions())>>: std::true_type {};

/// What an enum property offers, filled first where it fills only when asked.
/// A newer rviz_common says so outright; with the released one the list is
/// only in the drop-down it builds for editing, so one is built and read.
template<typename Enum>
QStringList optionsOf(Enum * enumeration)
{
  if constexpr (ListsOptions<Enum>::value) {
    enumeration->refreshOptions();
    return enumeration->getOptions();
  } else {
    QStringList options;
#ifndef RVIZ_NO_QT_WIDGETS
    const QStyleOptionViewItem style;
    std::unique_ptr<QWidget> editor(enumeration->createEditor(nullptr, style));
    if (auto * combo = qobject_cast<QComboBox *>(editor.get())) {
      for (int i = 0; i < combo->count(); ++i) {
        options.append(combo->itemText(i));
      }
    }
#endif
    return options;
  }
}

std::string lower(std::string text)
{
  std::transform(
    text.begin(), text.end(), text.begin(),
    [](unsigned char c) {return static_cast<char>(std::tolower(c));});
  return text;
}

std::string joined(const std::vector<std::string> & items)
{
  std::string out;
  for (const auto & item : items) {
    out += "\n  " + item;
  }
  return out;
}

std::optional<std::string> stringArgument(const Json & arguments, const char * key)
{
  const auto found = arguments.find(key);
  if (found == arguments.end() || !found->is_string() || found->get<std::string>().empty()) {
    return std::nullopt;
  }
  return found->get<std::string>();
}

ToolResult needs(const char * key)
{
  return ToolResult::error(std::string("'") + key + "' must be a non-empty string.");
}

/// The number members of an object, in the order asked for.
bool numbers(const Json & value, const std::vector<const char *> & keys, std::vector<float> * out)
{
  if (!value.is_object() || value.size() != keys.size()) {
    return false;
  }
  for (const char * key : keys) {
    const auto found = value.find(key);
    if (found == value.end() || !found->is_number()) {
      return false;
    }
    out->push_back(found->get<float>());
  }
  return true;
}

/// A class by its full id, or by the part after the last '/' if only one has it.
std::optional<std::string> resolveClass(
  const std::string & wanted, const std::vector<std::string> & classes)
{
  std::vector<std::string> matches;
  for (const auto & class_id : classes) {
    if (class_id == wanted) {
      return class_id;
    }
    const size_t slash = class_id.rfind('/');
    if (slash != std::string::npos && class_id.substr(slash + 1) == wanted) {
      matches.push_back(class_id);
    }
  }
  if (matches.size() == 1) {
    return matches.front();
  }
  return std::nullopt;
}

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

std::vector<std::string> childNames(Property * property)
{
  std::vector<std::string> names;
  for (int i = 0; property && i < property->numChildren(); ++i) {
    Property * child = property->childAt(i);
    if (!dynamic_cast<properties::StatusProperty *>(child)) {
      names.push_back(child->getName().toStdString());
    }
  }
  return names;
}

/// Set the property at `path` below `root`; the result says what it holds now,
/// which is not what was asked where the property keeps it within bounds.
ToolResult setBelow(
  Property * root, const std::string & where, const std::string & path, const Json & value)
{
  Property * property = findProperty(root, path);
  if (!property) {
    return ToolResult::error(
      where + " has no property '" + path + "'. It has:" + joined(childNames(root)) +
      "\nName a property under another as 'Parent/Child'.");
  }
  if (const auto problem = setPropertyValue(property, value)) {
    return ToolResult::error(where + ", '" + path + "': " + *problem);
  }
  return ToolResult::json(Json{{"target", where}, {"property", propertyJson(property, 1)}});
}

Json displaySchema()
{
  return Json{{"type", "string"}, {"description", "The display's name or path."}};
}

Json objectSchema(Json properties, std::vector<std::string> required = {})
{
  Json schema{{"type", "object"}, {"properties", std::move(properties)},
    {"additionalProperties", false}};
  if (!required.empty()) {
    schema["required"] = std::move(required);
  }
  return schema;
}

void add(
  ToolRegistry & registry, const char * name, const char * title, const std::string & description,
  Json schema, bool read_only, ToolHandler handler,
  decltype(Tool::confirmation) confirmation = nullptr)
{
  Tool tool;
  tool.name = name;
  tool.title = title;
  tool.description = description;
  tool.input_schema = std::move(schema);
  tool.read_only = read_only;
  tool.handler = std::move(handler);
  tool.confirmation = std::move(confirmation);
  registry.add(std::move(tool));
}

Json viewJson(Scene & scene)
{
  Json result{{"class_id", scene.currentViewClass()},
    {"available_classes", scene.viewClasses()}, {"saved_views", scene.savedViews()}};
  if (Property * view = scene.currentView()) {
    result["view"] = propertyJson(view, 3);
  }
  return result;
}

/// Every change a tool makes goes through here.
void changed(Scene & scene, EditHistory & history)
{
  history.unwritten = true;
  scene.configChanged();
}

ToolResult setView(Scene & scene, EditHistory & history, const Json & arguments)
{
  const Json wanted = arguments.value("properties", Json::object());
  if (!wanted.is_object()) {
    return ToolResult::error("'properties' must be an object of property names and values.");
  }
  if (!arguments.contains("class_id") && wanted.empty()) {
    return ToolResult::error("Give 'class_id', 'properties', or both.");
  }
  if (arguments.contains("class_id")) {
    const auto name = stringArgument(arguments, "class_id");
    if (!name) {
      return needs("class_id");
    }
    const auto class_id = resolveClass(*name, scene.viewClasses());
    if (!class_id) {
      return ToolResult::error(
        "No view type '" + *name + "'. The types are:" + joined(scene.viewClasses()));
    }
    if (*class_id != scene.currentViewClass()) {
      scene.setViewClass(*class_id);
      changed(scene, history);
    }
  }
  std::vector<std::string> failures;
  Property * view = scene.currentView();
  for (const auto & item : wanted.items()) {
    const ToolResult set = setBelow(view, "The view", item.key(), item.value());
    if (set.is_error) {
      failures.push_back(set.content[0]["text"].get<std::string>());
    }
  }
  if (!wanted.empty()) {
    changed(scene, history);
  }
  ToolResult result = ToolResult::json(viewJson(scene));
  if (!failures.empty()) {
    result.content.push_back(
      Json{{"type", "text"}, {"text", "Not everything was set:" + joined(failures)}});
    result.is_error = true;
  }
  return result;
}

std::optional<std::string> readFile(const std::string & path, std::string * text)
{
  std::error_code ignored;
  if (!std::filesystem::is_regular_file(path, ignored)) {
    return "There is no file " + path + ".";
  }
  if (std::filesystem::file_size(path, ignored) > kMaxConfigBytes) {
    return path + " is too large to be an RViz configuration.";
  }
  std::ifstream stream(path, std::ios::binary);
  std::stringstream contents;
  contents << stream.rdbuf();
  if (!stream) {
    return "Could not read " + path + ".";
  }
  *text = contents.str();
  if (text->find("Visualization Manager:") == std::string::npos) {
    return path + " is not an RViz configuration.";
  }
  return std::nullopt;
}

/// A file's bytes, if it is a file of a size a configuration can be.
std::optional<std::string> bytesOf(const std::string & path)
{
  std::error_code ignored;
  if (!std::filesystem::is_regular_file(path, ignored) ||
    std::filesystem::file_size(path, ignored) > kMaxConfigBytes)
  {
    return std::nullopt;
  }
  std::ifstream stream(path, std::ios::binary);
  std::stringstream contents;
  contents << stream.rdbuf();
  if (!stream) {
    return std::nullopt;
  }
  return contents.str();
}

std::string keyOf(const std::string & path)
{
  return std::filesystem::path(path).lexically_normal().string();
}

bool nothingAt(const std::string & path)
{
  std::error_code ignored;
  return std::filesystem::symlink_status(path, ignored).type() ==
         std::filesystem::file_type::not_found;
}

/// Whether these tools made the file at `path` and it still holds what they put
/// there.
bool stillAsMade(const EditHistory & history, const std::string & path)
{
  const auto made = history.made.find(keyOf(path));
  if (made == history.made.end()) {
    return false;
  }
  std::error_code ignored;
  if (std::filesystem::is_symlink(path, ignored)) {
    return false;
  }
  const auto now = bytesOf(path);
  return now && *now == made->second;
}

/// Whether loading could throw changes away. What cannot be told counts as so.
bool couldLose(Scene & scene, const EditHistory & history)
{
  return history.unwritten || scene.unsaved().value_or(true);
}

/// The path argument of a tool that loads or saves, checked.
std::optional<ToolResult> configPathArgument(const Json & arguments, std::string * path)
{
  const auto given = stringArgument(arguments, "path");
  if (!given) {
    return needs("path");
  }
  if (const auto problem = checkConfigPath(*given, path)) {
    return ToolResult::error(*problem);
  }
  return std::nullopt;
}

}  // namespace

Property * findProperty(Property * root, const std::string & path)
{
  if (!root || path.empty()) {
    return nullptr;
  }
  for (int i = 0; i < root->numChildren(); ++i) {
    Property * child = root->childAt(i);
    const std::string name = child->getName().toStdString();
    if (path == name) {
      return child;
    }
    // A name may itself hold a '/', so the child's whole name is matched first.
    if (path.size() > name.size() && path.compare(0, name.size(), name) == 0 &&
      path[name.size()] == '/')
    {
      if (Property * found = findProperty(child, path.substr(name.size() + 1))) {
        return found;
      }
    }
  }
  return nullptr;
}

std::optional<std::string> setPropertyValue(Property * property, const Json & value)
{
  if (dynamic_cast<properties::StatusProperty *>(property)) {
    return "it is a status message, not a setting.";
  }
  if (property->getReadOnly()) {
    return "it is read-only.";
  }
  if (auto * color = dynamic_cast<properties::ColorProperty *>(property)) {
    QColor parsed;
    if (value.is_string()) {
      parsed = properties::parseColor(QString::fromStdString(value.get<std::string>()));
    }
    if (!parsed.isValid()) {
      return "a colour is a string 'r; g; b' with each from 0 to 255.";
    }
    color->setColor(parsed);
    return std::nullopt;
  }
  if (auto * quaternion = dynamic_cast<properties::QuaternionProperty *>(property)) {
    std::vector<float> q;
    if (!numbers(value, {"x", "y", "z", "w"}, &q)) {
      return "a quaternion is {\"x\", \"y\", \"z\", \"w\"}, all numbers.";
    }
    quaternion->setQuaternion(Ogre::Quaternion(q[3], q[0], q[1], q[2]));
    return std::nullopt;
  }
  if (auto * vector = dynamic_cast<properties::VectorProperty *>(property)) {
    std::vector<float> v;
    if (!numbers(value, {"x", "y", "z"}, &v)) {
      return "a vector is {\"x\", \"y\", \"z\"}, all numbers.";
    }
    vector->setVector(Ogre::Vector3(v[0], v[1], v[2]));
    return std::nullopt;
  }
  if (auto * enumeration = dynamic_cast<properties::EnumProperty *>(property)) {
    if (!value.is_string()) {
      return "it takes a string, one of its options.";
    }
    const QString option = QString::fromStdString(value.get<std::string>());
    const QStringList options = optionsOf(enumeration);
    if (!options.isEmpty() && !options.contains(option)) {
      return "'" + value.get<std::string>() + "' is not one of: " +
             options.join(", ").toStdString() + ".";
    }
    enumeration->setValue(option);
    return std::nullopt;
  }
  const bool is_string = dynamic_cast<properties::StringProperty *>(property) != nullptr;
  const int kind = static_cast<int>(property->getValue().type());
  if (is_string || kind == QVariant::String) {
    if (!value.is_string()) {
      return "it takes a string.";
    }
    property->setValue(QString::fromStdString(value.get<std::string>()));
    return std::nullopt;
  }
  if (dynamic_cast<properties::BoolProperty *>(property) || kind == QVariant::Bool) {
    if (!value.is_boolean()) {
      return "it takes true or false.";
    }
    property->setValue(value.get<bool>());
    return std::nullopt;
  }
  if (dynamic_cast<properties::IntProperty *>(property) || kind == QVariant::Int) {
    if (!value.is_number_integer() ||
      value.get<double>() < std::numeric_limits<int>::min() ||
      value.get<double>() > std::numeric_limits<int>::max())
    {
      return "it takes a whole number.";
    }
    property->setValue(value.get<int>());
    return std::nullopt;
  }
  if (dynamic_cast<properties::FloatProperty *>(property) || kind == QVariant::Double ||
    kind == QMetaType::Float)
  {
    if (!value.is_number()) {
      return "it takes a number.";
    }
    property->setValue(value.get<double>());
    return std::nullopt;
  }
  return "it is a heading with no value of its own; set one of the properties under it.";
}

std::optional<std::string> checkConfigPath(const std::string & path, std::string * expanded)
{
  std::string full = path;
  if (full.rfind("~/", 0) == 0) {
    const char * home = std::getenv("HOME");
    full = std::string(home ? home : "") + full.substr(1);
  }
  const std::filesystem::path file(full);
  if (!file.is_absolute()) {
    return "'path' must be absolute or begin with '~/'.";
  }
  if (lower(file.extension().string()) != ".rviz") {
    return "'path' must name a .rviz file.";
  }
  *expanded = file.lexically_normal().string();
  return std::nullopt;
}

std::shared_ptr<EditHistory> registerEditingTools(ToolRegistry & registry, Scene & scene)
{
  auto history = std::make_shared<EditHistory>();
  Scene * s = &scene;

  add(
    registry, "list_display_classes", "List display classes",
    "The kinds of display that add_display can add, with what each shows.",
      objectSchema(Json::object()), true,
    [s](const Json &) {
      Json classes = Json::array();
      for (const auto & item : s->displayClasses()) {
        classes.push_back(Json{{"class_id", item.class_id}, {"description", item.description}});
      }
      return ToolResult::json(Json{{"classes", std::move(classes)}});
    });

  add(
    registry, "add_display", "Add a display",
    "Add a display to RViz, enabled unless said otherwise. Give it a topic afterwards with "
    "set_property (property 'Topic').",
    objectSchema(
      Json{{"class_id", Json{{"type", "string"},
          {"description", "From list_display_classes; 'Grid' is enough if unambiguous."}}},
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
    "Remove a display (a group goes with everything in it). Its settings are lost.",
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
    "Turn a display on or off, as its checkbox does.",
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
    "Change one setting of a display, or of 'Global Options': its topic, colour, size and so on. "
    "get_display shows each property with its type and value. A property under another is "
    "'Parent/Child', such as 'Topic/Reliability Policy'. A colour is 'r; g; b', a vector "
    "{x, y, z}. Changing a topic makes RViz subscribe; nothing is ever published.",
    objectSchema(
      Json{{"display", displaySchema()}, {"property", Json{{"type", "string"}}},
        {"value", Json{{"description", "Of the kind the property holds."}}}},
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

  add(
    registry, "get_view", "Get the view",
    "The current view: its type, camera settings (distance, yaw, pitch, focal point and the "
    "like), the types that can be chosen and the saved views.",
    objectSchema(Json::object()), true,
    [s](const Json &) {return ToolResult::json(viewJson(*s));});

  add(
    registry, "set_view", "Set the view",
    "Choose the view type and set its camera settings, by the names get_view shows, such as "
    "{\"Distance\": 8, \"Pitch\": 1.2, \"Focal Point\": {\"x\": 1, \"y\": 0, "
    "\"z\": 0}}. Only the picture changes.",
    objectSchema(
      Json{{"class_id", Json{{"type", "string"}}}, {"properties", Json{{"type", "object"}}}}),
    false,
    [s, history](const Json & arguments) {return setView(*s, *history, arguments);});

  add(
    registry, "list_tools", "List tools",
    "RViz's tools (Interact, Move Camera, 2D Goal Pose and so on) and which is current.",
    objectSchema(Json::object()), true,
    [s](const Json &) {
      Json tools = Json::array();
      for (const auto & tool : s->tools()) {
        tools.push_back(
          Json{{"name", tool.name}, {"class_id", tool.class_id}, {"current", tool.current}});
      }
      return ToolResult::json(Json{{"tools", std::move(tools)}});
    });

  add(
    registry, "set_current_tool", "Choose the current tool",
    "Make a tool current, as clicking it in the toolbar does. It publishes nothing by itself: "
    "a tool such as 2D Goal Pose or Publish Point acts when the person clicks in the 3D view, "
    "and what they click then is sent to the robot. Say so before choosing one of those.",
    objectSchema(
      Json{{"tool", Json{{"type", "string"}, {"description", "A name or class from list_tools."}}}},
      {"tool"}),
    false,
    [s](const Json & arguments) {
      const auto wanted = stringArgument(arguments, "tool");
      if (!wanted) {
        return needs("tool");
      }
      const auto tools = s->tools();
      std::vector<std::string> names;
      for (size_t i = 0; i < tools.size(); ++i) {
        const std::string & id = tools[i].class_id;
        if (tools[i].name == *wanted || id == *wanted ||
        id.substr(id.rfind('/') + 1) == *wanted)
        {
          s->setCurrentTool(i);
          return ToolResult::json(Json{{"current", tools[i].name}, {"class_id", id}});
        }
        names.push_back(tools[i].name);
      }
      return ToolResult::error("No tool '" + *wanted + "'. The tools are:" + joined(names));
    });

  add(
    registry, "read_config", "Read a configuration",
    "Without 'path', the configuration RViz has now, in .rviz format, and the file being worked "
    "on. With 'path', the contents of that .rviz file. Nothing changes.",
    objectSchema(Json{{"path", Json{{"type", "string"}}}}), true,
    [s](const Json & arguments) {
      if (!arguments.contains("path")) {
        ToolResult result = ToolResult::text(s->configText());
        const std::string file = s->currentFile();
        result.content.push_back(
          Json{{"type", "text"},
            {"text", file.empty() ? "No file is named for it." : "Working file: " + file}});
        return result;
      }
      std::string path;
      if (const auto problem = configPathArgument(arguments, &path)) {
        return *problem;
      }
      std::string text;
      if (const auto problem = readFile(path, &text)) {
        return ToolResult::error(*problem);
      }
      return ToolResult::text(text);
    });

  add(
    registry, "save_config", "Save the configuration",
    "Write RViz's configuration to a .rviz file. A new file, or one this server made that "
    "nothing else has changed since, is written without asking. Replacing any other file asks "
    "the person at RViz first; if they say no, it is left as it was. While confirmations are "
    "skipped (set_skip_confirmations) it is replaced at once.",
    objectSchema(Json{{"path", Json{{"type", "string"}}}}, {"path"}), false,
    [s, history](const Json & arguments) {
      std::string path;
      if (const auto problem = configPathArgument(arguments, &path)) {
        return *problem;
      }
      // What is known of the file now decides what is remembered of it: one
      // that was there and was not ours, or no longer is, does not become ours.
      const bool ours = nothingAt(path) || stillAsMade(*history, path);
      std::string error;
      if (!s->saveConfig(path, &error)) {
        return ToolResult::error("Could not save " + path + ": " + error);
      }
      history->unwritten = false;
      const auto written = ours ? bytesOf(path) : std::nullopt;
      if (written) {
        history->made[keyOf(path)] = *written;
      } else {
        history->made.erase(keyOf(path));
      }
      return ToolResult::json(Json{{"saved", path}});
    },
    [history](const Json & arguments, Confirmation & question) -> std::optional<ToolResult> {
      std::string path;
      if (const auto problem = configPathArgument(arguments, &path)) {
        return problem;
      }
      if (nothingAt(path) || stillAsMade(*history, path)) {
        question.needed = false;
        question.still = [history, path]() -> std::optional<ToolResult> {
          if (nothingAt(path) || stillAsMade(*history, path)) {
            return std::nullopt;
          }
          return ToolResult::error(
            path + " appeared or changed just now, so nothing was written. Call save_config "
            "again, which will ask the person, or choose another path.");
        };
        return std::nullopt;
      }
      question.title = "Save the RViz configuration?";
      question.message = "An AI agent asks to save the current configuration to\n" + path +
      "\nThis replaces the file that is there.";
      question.otherwise = "A file that does not exist yet can be saved without asking.";
      question.consequence = "Replaced " + path + ", which was there before.";
      question.unasked_outcome = "replaced without asking";
      return std::nullopt;
    });

  add(
    registry, "load_config", "Load a configuration",
    "Open a .rviz file in RViz, replacing its displays, tools, views and global options - and "
    "on the desktop its panels and window layout as well, except the MCP Server panel. The "
    "person at RViz is asked only when RViz has changes that are in no file; save_config to a "
    "new file first and nothing is lost and nobody is asked. While confirmations are skipped "
    "(set_skip_confirmations) those changes are discarded at once.",
    objectSchema(Json{{"path", Json{{"type", "string"}}}}, {"path"}), false,
    [s, history](const Json & arguments) {
      std::string path;
      if (const auto problem = configPathArgument(arguments, &path)) {
        return *problem;
      }
      std::string error;
      if (!s->loadConfig(path, &error)) {
        return ToolResult::error("Could not load " + path + ": " + error);
      }
      history->unwritten = false;
      Json displays = Json::array();
      for (const auto & entry : collectDisplays(s->root())) {
        displays.push_back(entry.path);
      }
      return ToolResult::json(Json{{"loaded", path}, {"displays", std::move(displays)}});
    },
    [s, history](
      const Json & arguments, Confirmation & question) -> std::optional<ToolResult> {
      std::string path;
      if (const auto problem = configPathArgument(arguments, &path)) {
        return problem;
      }
      std::string text;
      if (const auto problem = readFile(path, &text)) {
        return ToolResult::error(*problem);
      }
      if (!couldLose(*s, *history)) {
        question.needed = false;
        question.still = [s, history]() -> std::optional<ToolResult> {
          if (!couldLose(*s, *history)) {
            return std::nullopt;
          }
          return ToolResult::error(
            "RViz got changes that are not saved just now, so nothing was loaded. Call "
            "save_config with a new file and then load_config again.");
        };
        return std::nullopt;
      }
      question.title = "Load another RViz configuration?";
      question.message =
      "An AI agent asks to replace the displays, tools and views with those of\n" + path +
      "\nRViz has changes that are not saved, and loading loses them. " + s->loadNote();
      question.consequence = "Changes in RViz that were not saved were discarded.";
      question.unasked_outcome = "changes discarded without asking";
      question.otherwise =
      "Nothing is lost by saving first: call save_config with a file that does not exist yet, "
      "then load_config again, and tell the person where their changes are.";
      return std::nullopt;
    });
  return history;
}

}  // namespace rviz_mcp_server
