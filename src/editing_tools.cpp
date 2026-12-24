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
#include "editing_common.hpp"
#include "one_line.hpp"

namespace rviz_mcp_server
{

namespace properties = rviz_common::properties;
using detail::add;
using detail::briefPropertyJson;
using detail::toolIndex;
using detail::changed;
using detail::joined;
using detail::needs;
using detail::objectSchema;
using detail::resolveClass;
using detail::setBelow;
using detail::dialogOpen;
using detail::stringArgument;
using properties::Property;

namespace detail
{

std::string joined(const std::vector<std::string> & items)
{
  std::string out;
  for (const auto & item : items) {
    out += "\n  " + item;
  }
  return out;
}

std::optional<ToolResult> dialogOpen(Scene & scene)
{
  const std::string dialog = scene.openDialog();
  if (dialog.empty()) {
    return std::nullopt;
  }
  return ToolResult::error(
    "RViz has " + dialog + " open, and what opened it is waiting for it, so nothing was taken "
    "away. It has to be answered first.");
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

std::optional<size_t> toolIndex(Scene & scene, const Json & wanted, ToolResult * failure)
{
  const auto tools = scene.tools();
  if (wanted.is_number_integer()) {
    const auto place = wanted.get<int64_t>();
    if (place >= 1 && place <= static_cast<int64_t>(tools.size())) {
      return static_cast<size_t>(place - 1);
    }
  }
  std::vector<std::string> names;
  std::vector<std::string> places;
  std::optional<size_t> found;
  for (size_t i = 0; i < tools.size(); ++i) {
    const std::string & id = tools[i].class_id;
    names.push_back(tools[i].name);
    if (wanted.is_string() &&
      (tools[i].name == wanted || id == wanted || id.substr(id.rfind('/') + 1) == wanted))
    {
      found = i;
      places.push_back(std::to_string(i + 1));
    }
  }
  if (places.size() == 1) {
    return found;
  }
  if (places.size() > 1) {
    std::string listed = places.front();
    for (size_t i = 1; i < places.size(); ++i) {
      listed += ", " + places[i];
    }
    *failure = ToolResult::error(
      "Several tools are " + wanted.dump() + "; give one's number: " + listed + ".");
  } else {
    *failure = ToolResult::error(
      "No tool " + wanted.dump() + ". The tools are:" + joined(names));
  }
  return std::nullopt;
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
  return ToolResult::json(
    Json{{"target", where}, {"property", briefPropertyJson(property, 1)}});
}

std::vector<std::string> setSeveral(
  Property * root, const std::string & where, const Json & wanted, std::vector<std::string> * done)
{
  // The names come in no order of the caller's, and one may only be settable
  // once another is set, so what fails is tried once more after the rest.
  std::vector<std::string> names;
  for (const auto & item : wanted.items()) {
    names.push_back(item.key());
  }
  std::vector<std::string> failures;
  for (int pass = 0; pass < 2 && !names.empty(); ++pass) {
    std::vector<std::string> left;
    failures.clear();
    for (const auto & name : names) {
      const ToolResult set = setBelow(root, where, name, wanted.at(name));
      if (set.is_error) {
        left.push_back(name);
        failures.push_back(set.content[0]["text"].get<std::string>());
      } else if (done) {
        done->push_back(name);
      }
    }
    names = std::move(left);
  }
  return failures;
}

Json objectSchema(Json properties, std::vector<std::string> required)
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
  decltype(Tool::confirmation) confirmation)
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

/// Every change a tool makes goes through here.
void changed(Scene & scene, EditHistory & history)
{
  history.unwritten = true;
  scene.configChanged();
}

}  // namespace detail

namespace
{

constexpr size_t kMaxConfigBytes = 1024 * 1024;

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

/// A tool's settings by name, as set_property takes them.
Json toolSettings(Scene & scene, size_t index)
{
  Json settings = Json::object();
  if (Property * held = scene.toolProperties(index)) {
    for (int i = 0; i < held->numChildren(); ++i) {
      settings[held->childAt(i)->getName().toStdString()] = propertyValues(held->childAt(i));
    }
  }
  return settings;
}

/// The classes that can be added: RViz's + offers none that is there already.
std::vector<std::string> addableTools(Scene & scene)
{
  auto classes = scene.toolClasses();
  for (const auto & tool : scene.tools()) {
    classes.erase(std::remove(classes.begin(), classes.end(), tool.class_id), classes.end());
  }
  return classes;
}

Json toolsJson(Scene & scene)
{
  Json listed = Json::array();
  const auto tools = scene.tools();
  for (size_t i = 0; i < tools.size(); ++i) {
    Json entry{{"name", tools[i].name}, {"class_id", tools[i].class_id},
      {"current", tools[i].current}};
    const Json settings = toolSettings(scene, i);
    if (!settings.empty()) {
      entry["settings"] = settings;
    }
    listed.push_back(std::move(entry));
  }
  return Json{{"tools", std::move(listed)}, {"addable", addableTools(scene)}};
}

ToolResult editToolbar(Scene & scene, EditHistory & history, const Json & arguments)
{
  const Json action = arguments.value("action", Json());
  if (action != "add" && action != "remove") {
    return ToolResult::error("'action' must be add or remove.");
  }
  if (!arguments.contains("tool")) {
    return ToolResult::error("Say in 'tool' which.");
  }
  if (action == "remove") {
    if (auto refusal = dialogOpen(scene)) {
      return *refusal;
    }
    ToolResult failure;
    const auto index = toolIndex(scene, arguments["tool"], &failure);
    if (!index) {
      return failure;
    }
    const std::string name = scene.tools()[*index].name;
    scene.removeTool(*index);
    changed(scene, history);
    return ToolResult::json(Json{{"removed", name}});
  }
  const auto wanted = stringArgument(arguments, "tool");
  if (!wanted) {
    return needs("tool");
  }
  const auto class_id = resolveClass(*wanted, scene.toolClasses());
  if (!class_id) {
    return ToolResult::error(
      "No tool class '" + *wanted + "'. Those that can be added are:" +
      joined(addableTools(scene)));
  }
  for (const auto & tool : scene.tools()) {
    if (tool.class_id == *class_id) {
      return ToolResult::error("The toolbar has it already, as '" + tool.name + "'.");
    }
  }
  std::string error;
  if (!scene.addTool(*class_id, &error)) {
    return ToolResult::error("Could not add " + *class_id + ": " + error);
  }
  changed(scene, history);
  const auto tools = scene.tools();
  Json result{{"added", tools.back().name}, {"class_id", *class_id}};
  const Json settings = toolSettings(scene, tools.size() - 1);
  if (!settings.empty()) {
    result["settings"] = settings;
  }
  return ToolResult::json(result);
}

constexpr const char * kOwnPanelClass = "rviz_mcp_server/MCP Server";
constexpr const char * kOwnPanel = "MCP Server";

/// Nav2 panels that leave a thread running when they are destroyed, which ends
/// RViz, from its own menu too.
bool crashesWhenRemoved(const std::string & class_id)
{
  return class_id == "nav2_rviz_plugins/Selector" || class_id == "nav2_rviz_plugins/Docking";
}

/// What follows the last '/', or the whole.
std::string shortName(const std::string & class_id)
{
  return class_id.substr(class_id.rfind('/') + 1);
}

ToolResult noPanels()
{
  return ToolResult::error("This program does not support managing panels.");
}

ToolResult listPanels(Scene & scene)
{
  const auto panels = scene.panels();
  if (!panels) {
    return noPanels();
  }
  Json listed = Json::array();
  for (const auto & panel : *panels) {
    Json entry{{"name", panel.name}, {"visible", panel.visible}};
    if (!panel.class_id.empty()) {
      entry["class_id"] = panel.class_id;
    }
    listed.push_back(std::move(entry));
  }
  Json result{{"panels", std::move(listed)}};
  const auto classes = scene.panelClasses();
  if (!classes.empty()) {
    result["addable"] = classes;
  }
  return ToolResult::json(result);
}

/// The panel a call names, by its name, or by its class if one panel is of it.
/// A class given with its package has to be that class: only without one is
/// what follows the '/' enough, or "foo/Time" would name RViz's Time panel.
std::optional<PanelEntry> findPanel(
  const std::vector<PanelEntry> & panels, const std::string & wanted, ToolResult * failure)
{
  std::vector<PanelEntry> named;
  std::vector<PanelEntry> of_class;
  std::vector<std::string> names;
  const bool with_package = wanted.find('/') != std::string::npos;
  for (const auto & panel : panels) {
    names.push_back(panel.name);
    const bool of_it = !panel.class_id.empty() &&
      (with_package ? panel.class_id : shortName(panel.class_id)) == wanted;
    if (panel.name == wanted) {
      named.push_back(panel);
    } else if (of_it) {
      of_class.push_back(panel);
    }
  }
  const auto & matches = named.empty() ? of_class : named;
  if (matches.size() == 1) {
    return matches.front();
  }
  *failure = ToolResult::error(
    matches.empty() ?
    "No panel '" + wanted + "'. The panels are:" + joined(names) :
    "More than one panel is '" + wanted + "'; RViz tells them apart only by name.");
  return std::nullopt;
}

ToolResult editPanels(Scene & scene, EditHistory & history, const Json & arguments)
{
  const Json action = arguments.value("action", Json());
  if (action != "add" && action != "remove" && action != "show" && action != "hide") {
    return ToolResult::error("'action' must be add, remove, show or hide.");
  }
  const auto wanted = stringArgument(arguments, "panel");
  if (!wanted) {
    return needs("panel");
  }
  const auto panels = scene.panels();
  if (!panels) {
    return noPanels();
  }
  const auto classes = scene.panelClasses();
  // Where the panels are a fixed set, adding one is showing it, and removing
  // it is closing it.
  if (action == "add" && !classes.empty()) {
    const auto class_id = resolveClass(*wanted, classes);
    if (!class_id) {
      return ToolResult::error(
        "No panel class '" + *wanted + "'. The classes are:" + joined(classes));
    }
    if (*class_id == kOwnPanelClass) {
      return ToolResult::error("This server has its panel already.");
    }
    const std::string name =
      stringArgument(arguments, "name").value_or(shortName(*class_id));
    for (const auto & panel : *panels) {
      if (panel.name == name) {
        return ToolResult::error(
          "A panel is named '" + name + "' already; give another 'name', or show that one.");
      }
    }
    std::string error;
    if (!scene.addPanel(*class_id, name, &error)) {
      return ToolResult::error("Could not add " + *class_id + ": " + error);
    }
    changed(scene, history);
    Json result{{"added", name}, {"class_id", *class_id}};
    if (crashesWhenRemoved(*class_id)) {
      result["note"] =
        "A fault in this panel makes RViz crash when the panel is destroyed, as on closing it.";
    }
    return ToolResult::json(result);
  }

  // A fixed set has names only. They are RViz's own panels and this server's,
  // so each can be asked for by the class it has on the desktop.
  auto known = *panels;
  if (classes.empty()) {
    for (auto & entry : known) {
      entry.class_id = entry.name == kOwnPanel ? kOwnPanelClass : "rviz_common/" + entry.name;
    }
  }
  ToolResult failure;
  const auto panel = findPanel(known, *wanted, &failure);
  if (!panel) {
    return failure;
  }
  const bool show = action == "show" || action == "add";
  if (!show && panel->class_id == kOwnPanelClass) {
    return ToolResult::error(
      "This server runs in that panel, so it is not closed from here: the person at RViz "
      "sees what you do in it.");
  }
  if (action == "remove" && !classes.empty()) {
    if (auto refusal = dialogOpen(scene)) {
      return *refusal;
    }
    if (crashesWhenRemoved(panel->class_id)) {
      return ToolResult::error(
        "Removing this Nav2 panel makes RViz crash (a fault in the panel, from Panels > Delete "
        "Panel too). Hide it instead.");
    }
    std::string error;
    if (!scene.removePanel(panel->name, &error)) {
      return ToolResult::error("Could not remove '" + panel->name + "': " + error);
    }
    changed(scene, history);
    return ToolResult::json(Json{{"removed", panel->name}});
  }
  if (!scene.setPanelVisible(panel->name, show)) {
    return ToolResult::error("RViz could not " + std::string(show ? "show" : "close") +
             " '" + panel->name + "'.");
  }
  // Which of an application's own panels are open is for it to keep: nothing
  // in the .rviz file changes, and loading another is not to ask about it.
  if (!classes.empty()) {
    changed(scene, history);
  }
  return ToolResult::json(Json{{"panel", panel->name}, {"visible", show}});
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

/// The saved view a call names, by its name or, for names that are not
/// enough, by its place in the list counted from 1.
std::optional<size_t> savedViewIndex(Scene & scene, const Json & wanted, ToolResult * failure)
{
  const auto names = scene.savedViews();
  if (wanted.is_number_integer()) {
    const auto place = wanted.get<int64_t>();
    if (place >= 1 && place <= static_cast<int64_t>(names.size())) {
      return static_cast<size_t>(place - 1);
    }
  }
  std::vector<std::string> places;
  std::optional<size_t> found;
  if (wanted.is_string()) {
    for (size_t i = 0; i < names.size(); ++i) {
      if (names[i] == wanted.get<std::string>()) {
        found = i;
        places.push_back(std::to_string(i + 1));
      }
    }
  }
  if (places.size() == 1) {
    return found;
  }
  if (places.size() > 1) {
    std::string listed = places.front();
    for (size_t i = 1; i < places.size(); ++i) {
      listed += ", " + places[i];
    }
    *failure = ToolResult::error(
      "Several saved views are named " + wanted.dump() + "; give one's number: " + listed + ".");
  } else {
    *failure = ToolResult::error(
      "No saved view " + wanted.dump() + "." +
      (names.empty() ? " None is saved." : " The saved views are:" + joined(names)));
  }
  return std::nullopt;
}

ToolResult editSavedView(Scene & scene, EditHistory & history, const Json & arguments)
{
  const std::string action = arguments.value("action", Json("")).is_string() ?
    arguments.value("action", std::string()) : std::string();
  if (action != "save" && action != "rename" && action != "remove") {
    return ToolResult::error("'action' must be save, rename or remove.");
  }
  if (!arguments.contains("view")) {
    return ToolResult::error("Say in 'view' which saved view, or the new one's name.");
  }
  const auto names = scene.savedViews();
  const auto taken = [&names](const std::string & name) {
      return std::find(names.begin(), names.end(), name) != names.end();
    };
  if (action == "save") {
    const auto name = stringArgument(arguments, "view");
    if (!name) {
      return needs("view");
    }
    if (taken(*name)) {
      return ToolResult::error("A saved view is named '" + *name + "' already.");
    }
    scene.saveView(*name);
  } else {
    ToolResult failure;
    const auto index = savedViewIndex(scene, arguments["view"], &failure);
    if (!index) {
      return failure;
    }
    if (action == "remove") {
      scene.removeSavedView(*index);
    } else {
      const auto name = stringArgument(arguments, "new_name");
      if (!name) {
        return needs("new_name");
      }
      if (taken(*name) && names[*index] != *name) {
        return ToolResult::error("A saved view is named '" + *name + "' already.");
      }
      scene.renameSavedView(*index, *name);
    }
  }
  changed(scene, history);
  return ToolResult::json(Json{{"saved_views", scene.savedViews()}});
}

ToolResult setView(Scene & scene, EditHistory & history, const Json & arguments)
{
  const Json wanted = arguments.value("properties", Json::object());
  if (!wanted.is_object()) {
    return ToolResult::error("'properties' must be an object of property names and values.");
  }
  if (!arguments.contains("class_id") && !arguments.contains("saved") && wanted.empty()) {
    return ToolResult::error("Give 'saved', 'class_id' or 'properties'.");
  }
  if (arguments.contains("saved")) {
    ToolResult failure;
    const auto index = savedViewIndex(scene, arguments["saved"], &failure);
    if (!index) {
      return failure;
    }
    scene.useSavedView(*index);
    changed(scene, history);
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

namespace detail
{

Json briefPropertyJson(Property * property, int max_depth, bool with_options)
{
  return propertyJson(
    property, max_depth, [with_options](Property * entry, Json & json) {
      json.erase("description");
      auto * enumeration = dynamic_cast<properties::EnumProperty *>(entry);
      if (!with_options || !enumeration || entry->getReadOnly()) {
        return;
      }
      const QStringList options = optionsOf(enumeration);
      if (!options.isEmpty()) {
        Json listed = Json::array();
        for (const auto & option : options) {
          listed.push_back(option.toStdString());
        }
        json["options"] = std::move(listed);
      }
    });
}

}  // namespace detail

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
      return "a color is a string 'r; g; b' with each from 0 to 255.";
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

  registerDisplayTools(registry, scene, history);
  registerPickTool(registry, scene);

  add(
    registry, "get_view", "Get the view",
    "The current view's type and camera settings, the view types and the saved views.",
    objectSchema(Json::object()), true,
    [s](const Json &) {return ToolResult::json(viewJson(*s));});

  add(
    registry, "set_view", "Set the view",
    "Switch to a saved view, and set the view type and camera settings, by the names get_view "
    "shows, such as {\"Distance\": 8, \"Focal Point\": {\"x\": 1, \"y\": 0, \"z\": 0}}.",
    objectSchema(
      Json{{"saved", Json{{"type", Json::array({"string", "integer"})},
          {"description", "A saved view's name, or number from 1; taken first."}}},
        {"class_id", Json{{"type", "string"}}}, {"properties", Json{{"type", "object"}}}}),
    false,
    [s, history](const Json & arguments) {return setView(*s, *history, arguments);});

  add(
    registry, "edit_saved_view", "Edit the saved views",
    "Keep the current view under a name (save), or rename or remove a saved view. set_view "
    "switches to one.",
    objectSchema(
      Json{{"action", Json{{"type", "string"},
          {"enum", Json::array({"save", "rename", "remove"})}}},
        {"view", Json{{"type", Json::array({"string", "integer"})},
            {"description", "With save, the new view's name."}}},
        {"new_name", Json{{"type", "string"}}}},
      {"action", "view"}),
    false,
    [s, history](const Json & arguments) {return editSavedView(*s, *history, arguments);});

  add(
    registry, "list_tools", "List tools",
    "RViz's toolbar tools in order, which is current, the settings of each, and the classes "
    "that can be added.",
    objectSchema(Json::object()), true,
    [s](const Json &) {return ToolResult::json(toolsJson(*s));});

  add(
    registry, "set_current_tool", "Choose the current tool",
    "Make a toolbar tool current. This publishes nothing, but with 2D Goal Pose, 2D Pose "
    "Estimate or Publish Point the user's next click in the view is sent to the robot, so tell "
    "them first.",
    objectSchema(
      Json{{"tool", Json{{"type", Json::array({"string", "integer"})},
          {"description", "Name or class from list_tools, or number from 1."}}}},
      {"tool"}),
    false,
    [s](const Json & arguments) {
      if (!arguments.contains("tool")) {
        return ToolResult::error("Say in 'tool' which.");
      }
      ToolResult failure;
      const auto index = toolIndex(*s, arguments["tool"], &failure);
      if (!index) {
        return failure;
      }
      s->setCurrentTool(*index);
      const auto tool = s->tools()[*index];
      return ToolResult::json(Json{{"current", tool.name}, {"class_id", tool.class_id}});
    });

  add(
    registry, "edit_toolbar", "Edit the toolbar",
    "Add a tool to the toolbar by class, or remove one, as the toolbar's + and - do. "
    "set_property changes a tool's settings.",
    objectSchema(
      Json{{"action", Json{{"type", "string"}, {"enum", Json::array({"add", "remove"})}}},
        {"tool", Json{{"type", Json::array({"string", "integer"})},
            {"description",
              "With add, the class; with remove, a name, class or number from list_tools."}}}},
      {"action", "tool"}),
    false,
    [s, history](const Json & arguments) {return editToolbar(*s, *history, arguments);});

  add(
    registry, "set_paused", "Pause or resume",
    "As the Time panel's Pause, or resume. It does not freeze the picture: the TF and Axes "
    "displays stand still, but new messages are still shown, and some, such as markers, go on "
    "moving with TF.",
    objectSchema(Json{{"paused", Json{{"type", "boolean"}}}}, {"paused"}),
    false,
    [s](const Json & arguments) {
      const Json paused = arguments.value("paused", Json());
      if (!paused.is_boolean()) {
        return ToolResult::error("'paused' must be true or false.");
      }
      s->setPaused(paused.get<bool>());
      Json result{{"paused", s->paused()}};
      if (result["paused"] == true) {
        result["note"] = "Not the whole picture stands still: new messages are still shown.";
      }
      return ToolResult::json(result);
    });

  add(
    registry, "list_panels", "List panels",
    "RViz's panels, whether each is shown, and the classes that can be added. The windows of "
    "Image and Camera displays are not among them; set_display_enabled shows those.",
    objectSchema(Json::object()), true,
    [s](const Json &) {return listPanels(*s);});

  add(
    registry, "edit_panels", "Edit the panels",
    "Add a panel by class, or show, hide or remove one. remove deletes the panel and its own "
    "settings, as Panels > Delete Panel does; to only make room, hide it.",
    objectSchema(
      Json{{"action", Json{{"type", "string"},
          {"enum", Json::array({"add", "remove", "show", "hide"})}}},
        {"panel", Json{{"type", "string"},
            {"description", "With add, the class; otherwise a name from list_panels."}}},
        {"name", Json{{"type", "string"}, {"description", "For add, the new panel's name."}}}},
      {"action", "panel"}),
    false,
    [s, history](const Json & arguments) {return editPanels(*s, *history, arguments);});

  add(
    registry, "read_config", "Read a configuration",
    "The configuration RViz has now, in .rviz format, and its file; with 'path', that file's "
    "contents.",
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
    "Save RViz's configuration to a .rviz file.",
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
      question.title = "Let the AI replace this file?";
      question.message = onOneLine(path);
      question.otherwise = "A file that does not exist yet can be saved without asking.";
      question.consequence = "Replaced " + onOneLine(path) + ", which was there before.";
      question.unasked_outcome = "replaced without asking";
      return std::nullopt;
    });

  add(
    registry, "load_config", "Load a configuration",
    "Open a .rviz file, replacing displays, tools, views and global options; on the desktop, "
    "panels and window layout too, but not the MCP Server panel.",
    objectSchema(Json{{"path", Json{{"type", "string"}}}}, {"path"}), false,
    [s, history](const Json & arguments) {
      std::string path;
      if (const auto problem = configPathArgument(arguments, &path)) {
        return *problem;
      }
      if (auto refusal = dialogOpen(*s)) {
        return *refusal;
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
      Json loaded{{"loaded", path}, {"displays", std::move(displays)}};
      if (const std::string note = s->loadNote(); !note.empty()) {
        loaded["note"] = note;
      }
      return ToolResult::json(loaded);
    },
    [s, history](
      const Json & arguments, Confirmation & question) -> std::optional<ToolResult> {
      std::string path;
      if (const auto problem = configPathArgument(arguments, &path)) {
        return problem;
      }
      if (auto refusal = dialogOpen(*s)) {
        return refusal;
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
      question.title = "Let the AI open this file? Your unsaved changes will be lost.";
      question.message = onOneLine(path);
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
