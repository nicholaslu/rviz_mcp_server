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
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <QString>  // NOLINT: cpplint cannot handle the include order here

#include "rviz_common/config.hpp"
#include "rviz_common/display.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/properties/property.hpp"
#include "rviz_default_plugins/displays/image/get_transport_from_topic.hpp"
#include "rviz_default_plugins/displays/pointcloud/get_transport_from_topic.hpp"
#include "rviz_mcp_server/rviz_tools.hpp"
#include "editing_common.hpp"

namespace rviz_mcp_server
{

using detail::add;
using detail::briefPropertyJson;
using detail::changed;
using detail::joined;
using detail::needs;
using detail::objectSchema;
using detail::resolveClass;
using detail::toolIndex;
using detail::setBelow;
using detail::setSeveral;
using detail::dialogOpen;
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

/// The group to put a display in: the top level for "", else the one a name or
/// path names.
struct FoundGroup
{
  DisplayGroup * group = nullptr;
  std::string path;
  ToolResult failure;
};

FoundGroup findGroup(DisplayGroup * root, const std::string & wanted)
{
  FoundGroup group;
  if (wanted.empty()) {
    group.group = root;
    return group;
  }
  const FoundDisplay found = findOne(root, wanted);
  if (!found.display) {
    group.failure = found.failure;
    return group;
  }
  group.group = qobject_cast<DisplayGroup *>(found.display);
  group.path = found.path;
  if (!group.group) {
    group.failure = ToolResult::error(
      "'" + found.path + "' is not a group; add one with add_display, class_id 'Group'.");
  }
  return group;
}

/// Names are how displays are told apart here, so a second Grid is "Grid2".
std::string unusedName(
  DisplayGroup * root, const std::string & wanted, const Display * renamed = nullptr)
{
  // The first two rows of the tree are not displays, but set_property takes them
  // by these names.
  std::vector<std::string> taken{kGlobalOptions, "Global Status"};
  for (const auto & entry : collectDisplays(root)) {
    if (entry.display != renamed) {
      taken.push_back(entry.display->getNameStd());
    }
  }
  std::string name = wanted;
  for (int i = 2; std::find(taken.begin(), taken.end(), name) != taken.end(); ++i) {
    name = wanted + std::to_string(i);
  }
  return name;
}

/// Remove a display and, for a group, what is in it.
void discard(Display * display)
{
  // Off first, which stops it subscribing and hides what it draws, then gone at
  // once, as loading a configuration does. Not deleteLater(), which the Displays
  // panel uses: an application that runs no Qt event loop of its own, as RViz
  // Mercury, never gets to it, and the display stays drawn.
  display->setEnabled(false);
  if (auto * parent = qobject_cast<DisplayGroup *>(display->getParent())) {
    parent->takeDisplay(display);
  }
  delete display;
}

std::string listed(const std::vector<std::string> & items)
{
  std::string out;
  for (const auto & item : items) {
    out += (out.empty() ? "" : ", ") + item;
  }
  return out;
}

bool shows(const DisplayClass & display_class, const std::vector<std::string> & types)
{
  return std::any_of(
    types.begin(), types.end(), [&](const std::string & type) {
      return std::find(
        display_class.message_types.begin(), display_class.message_types.end(), type) !=
             display_class.message_types.end();
    });
}

/// How a class takes a topic through a transport: Image and Camera read
/// /camera/image/compressed as /camera/image, compressed, and PointCloud2
/// likewise.
struct Transport
{
  std::string from;  // the topic it is taken from
  std::string from_type;  // what that one carries
  std::vector<std::string> messages;  // what the transports' own topics carry
};

/// Nothing if the class takes none, or the topic is not a transport's.
std::optional<Transport> transportFor(const std::string & class_id, const std::string & topic)
{
  // The displays' own reading of a topic's name.
  Transport transport;
  if (class_id == "rviz_default_plugins/Image" || class_id == "rviz_default_plugins/Camera") {
    transport = {rviz_default_plugins::displays::getBaseTopicFromTopic(topic),
      "sensor_msgs/msg/Image",
      {"sensor_msgs/msg/CompressedImage", "theora_image_transport/msg/Packet",
        "ffmpeg_image_transport_msgs/msg/FFMPEGPacket"}};
  } else if (class_id == "rviz_default_plugins/PointCloud2") {
    transport = {rviz_default_plugins::displays::getPointCloud2BaseTopicFromTopic(topic),
      "sensor_msgs/msg/PointCloud2", {"point_cloud_interfaces/msg/CompressedPointCloud2"}};
  }
  if (transport.from.empty() || transport.from == topic) {
    return std::nullopt;
  }
  return transport;
}

/// The class a new display is to be of, and what goes with its topic.
struct Choice
{
  std::string class_id;
  std::string type;  // the topic's, where it has one
  bool reads_type = false;  // the class says it shows that type
  std::string note;
  std::optional<ToolResult> failure;
};

Choice chooseClass(Scene & scene, const std::string & class_id, const std::string & topic)
{
  Choice choice;
  const auto classes = scene.displayClasses();
  std::vector<std::string> ids;
  for (const auto & item : classes) {
    ids.push_back(item.class_id);
  }
  if (!class_id.empty()) {
    const auto resolved = resolveClass(class_id, ids);
    if (!resolved) {
      // Those of that name, in another package or more than one: said, and left
      // to be asked for again rather than taken.
      const std::string name = class_id.substr(class_id.rfind('/') + 1);
      std::vector<std::string> same;
      for (const auto & id : ids) {
        if (id.substr(id.rfind('/') + 1) == name) {
          same.push_back(id);
        }
      }
      choice.failure = ToolResult::error(
        "No display class '" + class_id + "'. " +
        (same.empty() ? "See list_display_classes." : "Did you mean " + listed(same) + "?"));
      return choice;
    }
    choice.class_id = *resolved;
  }
  if (topic.empty()) {
    return choice;
  }

  const auto topics = scene.topics();
  const auto found = topics.find(topic);
  const std::vector<std::string> types =
    found == topics.end() ? std::vector<std::string>() : found->second;
  // As Add Display's "By topic" tab, which files a transport's topic under the
  // one it comes from: a class that shows that one can be asked for this one.
  // Where only the transport's is published, as out of a bag, what it carries
  // says whether it is one.
  const auto carries = [](const std::vector<std::string> & held, const std::string & type) {
      return std::find(held.begin(), held.end(), type) != held.end();
    };
  std::vector<std::string> candidates;
  for (const auto & item : classes) {
    bool taken = false;
    if (const auto transport = transportFor(item.class_id, topic)) {
      const auto from = topics.find(transport->from);
      if (from != topics.end()) {
        taken = !types.empty() && carries(from->second, transport->from_type);
      } else {
        taken = std::any_of(
          types.begin(), types.end(), [&](const std::string & type) {
            return carries(transport->messages, type);
          });
      }
    }
    if (shows(item, types) || taken) {
      candidates.push_back(item.class_id);
      choice.reads_type = choice.reads_type || item.class_id == choice.class_id;
    }
  }
  choice.type = types.empty() ? std::string() : types.front();

  if (choice.class_id.empty()) {
    if (types.empty()) {
      std::vector<std::string> showable;
      for (const auto & other : topics) {
        if (std::any_of(
            classes.begin(), classes.end(),
            [&](const DisplayClass & item) {return shows(item, other.second);}))
        {
          showable.push_back(other.first + " (" + listed(other.second) + ")");
        }
      }
      choice.failure = ToolResult::error(
        "There is no topic '" + topic + "' now, so its message type is not known; give "
        "class_id as well to add the display anyway." +
        (showable.empty() ? "" : " The topics that can be shown:" + joined(showable)));
    } else if (candidates.empty()) {
      choice.failure = ToolResult::error(
        "No display says it shows " + listed(types) + ", which '" + topic +
        "' carries; give class_id.");
    } else if (candidates.size() > 1) {
      choice.failure = ToolResult::error(
        "More than one display shows " + listed(types) + ", which '" + topic +
        "' carries; give class_id:" + joined(candidates));
    } else {
      choice.class_id = candidates.front();
      choice.reads_type = true;
    }
    return choice;
  }

  if (types.empty()) {
    choice.note = "There is no topic '" + topic + "' yet; the display waits for it.";
  } else if (!choice.reads_type && !candidates.empty()) {
    // Said, not refused: any topic can be typed into the panel too, and the
    // display's status tells whether it can show it.
    // Its status says nothing of this: it stays ok, with no message counted.
    choice.note = "'" + topic + "' carries " + listed(types) + ", which " + choice.class_id +
      " does not say it shows (these do: " + listed(candidates) +
      "); if its status counts no messages, that is why.";
  }
  return choice;
}

/// Whether one of the display's own settings holds the topic, or, as
/// InteractiveMarkers does, the namespace it is in.
bool holdsTopic(Display * display, const QString & topic)
{
  for (int i = 0; i < display->numChildren(); ++i) {
    const QString value = display->childAt(i)->getValue().toString();
    if (value.size() > 1 && (topic == value || topic.startsWith(value + "/"))) {
      return true;
    }
  }
  return false;
}

/// Give a display its topic, as Add Display's "By topic" tab does. False if it
/// has nowhere to put one.
bool giveTopic(Display * display, const std::string & topic, const Choice & choice)
{
  const QString name = QString::fromStdString(topic);
  // DepthCloud's setTopic() takes no topic that RViz's own dialog gives it.
  if (Property * depth = findProperty(display, "Depth Map Topic")) {
    depth->setValue(name);
    return true;
  }
  display->setTopic(name, QString::fromStdString(choice.type));
  if (holdsTopic(display, name)) {
    return true;
  }
  if (Property * description = findProperty(display, "Description Topic")) {
    description->setValue(name);
    return true;
  }
  return choice.reads_type;  // as TF, which subscribes by itself
}

ToolResult addDisplay(Scene & scene, EditHistory & history, const Json & arguments)
{
  for (const char * key : {"class_id", "topic", "name", "copy_of"}) {
    if (arguments.contains(key) && !stringArgument(arguments, key)) {
      return needs(key);
    }
  }
  std::string class_id = stringArgument(arguments, "class_id").value_or("");
  std::string topic = stringArgument(arguments, "topic").value_or("");
  if (!topic.empty() && topic.front() != '/') {
    topic.insert(0, "/");
  }
  Display * source = nullptr;
  if (const auto original = stringArgument(arguments, "copy_of")) {
    if (!class_id.empty()) {
      return ToolResult::error("A copy is of the class it copies; leave 'class_id' out.");
    }
    const FoundDisplay found = findOne(scene.root(), *original);
    if (!found.display) {
      return found.failure;
    }
    source = found.display;
    class_id = source->getClassId().toStdString();
  } else if (class_id.empty() && topic.empty()) {
    return ToolResult::error("Give 'class_id', 'topic' or 'copy_of'.");
  }
  // A copy is on or off as its original is, unless said otherwise.
  const Json enabled = arguments.value("enabled", Json(source ? source->getBool() : true));
  if (!enabled.is_boolean()) {
    return ToolResult::error("'enabled' must be true or false.");
  }
  const Json wanted = arguments.value("properties", Json::object());
  if (!wanted.is_object()) {
    return ToolResult::error("'properties' must be an object of property names and values.");
  }
  const Json into = arguments.value("group", Json(""));
  if (!into.is_string()) {
    return ToolResult::error("'group' must be the name or path of a group.");
  }
  FoundGroup group = findGroup(scene.root(), into.get<std::string>());
  if (!group.group) {
    return group.failure;
  }
  // A copy goes beside its original.
  if (source && !arguments.contains("group")) {
    for (const auto & entry : collectDisplays(scene.root())) {
      if (entry.display == source->getParent()) {
        group.group = qobject_cast<DisplayGroup *>(entry.display);
        group.path = entry.path;
      }
    }
  }
  const Choice choice = chooseClass(scene, class_id, topic);
  if (choice.failure) {
    return *choice.failure;
  }
  const std::string name = unusedName(
    scene.root(), stringArgument(arguments, "name").value_or(
      source ? source->getNameStd() : choice.class_id.substr(choice.class_id.rfind('/') + 1)));
  rviz_common::Config settings;
  if (source) {
    // Taken before anything is added, so that a group copied into itself holds
    // what it held, not the copy too.
    source->save(settings);
    settings.mapSetValue("Enabled", false);
  }

  std::string error;
  Display * display = scene.makeDisplay(choice.class_id, &error);
  if (!display) {
    return ToolResult::error("Could not load " + choice.class_id + ": " + error);
  }
  group.group->addDisplay(display);
  scene.initializeDisplay(display);
  if (source) {
    display->load(settings);
  }
  display->setName(QString::fromStdString(name));
  const std::string path = group.path.empty() ? name : group.path + "/" + name;

  // Set up while it is still off, so that it subscribes once, as asked; and
  // taken out again if any of it cannot be done.
  if (!topic.empty() && !giveTopic(display, topic, choice)) {
    discard(display);
    return ToolResult::error(
      "Nothing was added: " + choice.class_id + " takes no topic.");
  }
  const auto failures = setSeveral(display, path, wanted, nullptr);
  if (!failures.empty()) {
    discard(display);
    return ToolResult::error("Nothing was added:" + joined(failures));
  }
  display->setEnabled(enabled.get<bool>());
  changed(scene, history);

  Json result{{"added", name}, {"path", path}, {"class_id", choice.class_id}};
  // A copy's settings are its original's, so they are not said again.
  if (!source) {
    result["display"] = briefPropertyJson(display, 2, true);
  }
  if (!choice.note.empty()) {
    result["note"] = choice.note;
  }
  return ToolResult::json(result);
}

ToolResult setProperty(Scene & scene, EditHistory & history, const Json & arguments)
{
  const bool of_tool = arguments.contains("tool");
  if (of_tool == arguments.contains("display")) {
    return ToolResult::error("Give 'display' or 'tool', one of them.");
  }
  const auto wanted = stringArgument(arguments, "display");
  if (!of_tool && !wanted) {
    return needs("display");
  }
  const bool several = arguments.contains("properties");
  if (several && (arguments.contains("property") || arguments.contains("value"))) {
    return ToolResult::error("Give 'property' and 'value', or 'properties', not both.");
  }
  const auto property = stringArgument(arguments, "property");
  if (several) {
    if (!arguments["properties"].is_object() || arguments["properties"].empty()) {
      return ToolResult::error("'properties' must be an object of property names and values.");
    }
  } else if (!property) {
    return needs("property");
  } else if (!arguments.contains("value")) {
    return ToolResult::error("'value' is missing.");
  }

  Property * target = nullptr;
  std::string where = wanted.value_or("");
  if (of_tool) {
    ToolResult failure;
    const auto index = toolIndex(scene, arguments["tool"], &failure);
    if (!index) {
      return failure;
    }
    target = scene.toolProperties(*index);
    where = scene.tools()[*index].name;
  } else if (*wanted == kGlobalOptions) {
    target = scene.root()->subProp(kGlobalOptions);
  } else {
    const FoundDisplay found = findOne(scene.root(), *wanted);
    if (!found.display) {
      return found.failure;
    }
    target = found.display;
    where = found.path;
  }

  if (!several) {
    ToolResult result = setBelow(target, where, *property, arguments["value"]);
    if (!result.is_error) {
      changed(scene, history);
    }
    return result;
  }
  std::vector<std::string> done;
  const auto failures = setSeveral(target, where, arguments["properties"], &done);
  if (!done.empty()) {
    changed(scene, history);
  }
  Json set = Json::array();
  for (const auto & name : done) {
    set.push_back(briefPropertyJson(findProperty(target, name), 0));
    set.back()["name"] = name;
  }
  ToolResult result = ToolResult::json(Json{{"target", where}, {"set", std::move(set)}});
  if (!failures.empty()) {
    result.content.push_back(
      Json{{"type", "text"},
        {"text", (done.empty() ? "Nothing was set:" : "Only what 'set' lists was set; not:") +
          joined(failures)}});
    result.is_error = true;
  }
  return result;
}

ToolResult renameDisplay(Scene & scene, EditHistory & history, const Json & arguments)
{
  const auto wanted = stringArgument(arguments, "display");
  const auto name = stringArgument(arguments, "name");
  if (!wanted) {
    return needs("display");
  }
  if (!name) {
    return needs("name");
  }
  const FoundDisplay found = findOne(scene.root(), *wanted);
  if (!found.display) {
    return found.failure;
  }
  const std::string old_name = found.display->getNameStd();
  const std::string new_name = unusedName(scene.root(), *name, found.display);
  const std::string path =
    found.path.substr(0, found.path.size() - old_name.size()) + new_name;
  if (new_name != old_name) {
    found.display->setName(QString::fromStdString(new_name));
    changed(scene, history);
  }
  return ToolResult::json(Json{{"name", new_name}, {"path", path}, {"was", found.path}});
}

ToolResult moveDisplay(Scene & scene, EditHistory & history, const Json & arguments)
{
  const auto wanted = stringArgument(arguments, "display");
  if (!wanted) {
    return needs("display");
  }
  const auto into = arguments.find("group");
  const auto index = arguments.find("index");
  if (into == arguments.end() && index == arguments.end()) {
    return ToolResult::error("Give 'group', 'index', or both.");
  }
  if (into != arguments.end() && !into->is_string()) {
    return ToolResult::error("'group' must be the name or path of a group, or ''.");
  }
  if (index != arguments.end() && (!index->is_number_integer() || index->get<double>() < 0)) {
    return ToolResult::error("'index' must be a whole number, 0 for first.");
  }
  const FoundDisplay found = findOne(scene.root(), *wanted);
  if (!found.display) {
    return found.failure;
  }
  Display * display = found.display;
  auto * parent = qobject_cast<DisplayGroup *>(display->getParent());
  if (!parent) {
    return ToolResult::error("'" + found.path + "' cannot be moved.");
  }
  DisplayGroup * target = parent;
  if (into != arguments.end()) {
    const FoundGroup group = findGroup(scene.root(), into->get<std::string>());
    if (!group.group) {
      return group.failure;
    }
    target = group.group;
  }
  for (Property * above = target; above; above = above->getParent()) {
    if (above == display) {
      return ToolResult::error("A group cannot be moved into itself.");
    }
  }

  // As dragging it in the Displays panel does: out of one list, into the other.
  const bool was_enabled = display->isEnabled();
  parent->takeDisplay(display);
  const int count = target->numDisplays();
  const int position = index == arguments.end() ?
    count : static_cast<int>(std::min<double>(index->get<double>(), count));
  // A group's own settings come before the displays in it.
  target->addChild(display, target->numChildren() - count + position);
  // Dragging leaves a display as it was running; here it follows the group it is
  // now in, which may be off.
  if (display->isEnabled() != was_enabled) {
    display->onEnableChanged();
  }
  changed(scene, history);

  std::string path;
  Json order = Json::array();
  for (const auto & entry : collectDisplays(scene.root())) {
    order.push_back(entry.path);
    if (entry.display == display) {
      path = entry.path;
    }
  }
  return ToolResult::json(
    Json{{"moved", path}, {"was", found.path}, {"index", position},
      {"enabled", display->isEnabled()}, {"displays", std::move(order)}});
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
    "Add a display, enabled by default, or with 'copy_of' duplicate one with all its settings. "
    "With 'topic' alone, the class is the one that shows the topic's message type. 'properties' "
    "sets others at once, as in {\"Size (m)\": 0.1}; a map, being sent once, needs "
    "{\"Topic/Durability Policy\": \"Transient Local\"}. If anything is wrong, nothing is added.",
    objectSchema(
      Json{{"class_id", Json{{"type", "string"},
          {"description", "From list_display_classes, such as 'Grid' or 'Group'."}}},
        {"topic", Json{{"type", "string"}, {"description", "ROS topic to show."}}},
        {"copy_of", Json{{"type", "string"},
            {"description", "Display to duplicate, in place of 'class_id'."}}},
        {"name", Json{{"type", "string"}}}, {"enabled", Json{{"type", "boolean"}}},
        {"properties", Json{{"type", "object"}}},
        {"group", Json{{"type", "string"}, {"description", "Group to put it in."}}}}),
    false,
    [s, history](const Json & arguments) {return addDisplay(*s, *history, arguments);});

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
      if (!qobject_cast<DisplayGroup *>(found.display->getParent())) {
        return ToolResult::error("'" + found.path + "' cannot be removed.");
      }
      if (auto refusal = dialogOpen(*s)) {
        return *refusal;
      }
      discard(found.display);
      changed(*s, *history);
      return ToolResult::json(Json{{"removed", found.path}});
    });

  add(
    registry, "rename_display", "Rename a display",
    "Rename a display. A name already in use gets a number after it.",
    objectSchema(
      Json{{"display", displaySchema()}, {"name", Json{{"type", "string"}}}},
      {"display", "name"}),
    false,
    [s, history](const Json & arguments) {return renameDisplay(*s, *history, arguments);});

  add(
    registry, "move_display", "Move a display",
    "Change where a display is in the Displays list: its group, its place in it, or both. In a "
    "group that is off it stops, though its own checkbox stays as it was.",
    objectSchema(
      Json{{"display", displaySchema()},
        {"group", Json{{"type", "string"},
            {"description",
              "Group to move it into, '' for the top level; it stays in its group if not given."}}},
        {"index", Json{{"type", "integer"}, {"minimum", 0},
            {"description",
              "Its place afterwards among the group's displays, 0 first, not counting Global "
              "Options and Global Status; last if not given."}}}},
      {"display"}),
    false,
    [s, history](const Json & arguments) {return moveDisplay(*s, *history, arguments);});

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
      // The checkbox itself: setEnabled() goes by whether the display runs, which
      // in a group that is off it does not, ticked or not.
      const bool wanted_state = enabled->get<bool>();
      if (found.display->getBool() != wanted_state) {
        found.display->setValue(wanted_state);
      }
      changed(*s, *history);
      Json result{{"display", found.path}, {"enabled", found.display->isEnabled()}};
      if (wanted_state && !found.display->isEnabled()) {
        result["note"] = "It is ticked, and stays off while its group is off.";
      }
      return ToolResult::json(result);
    });

  add(
    registry, "reset", "Reset",
    "Clear received data and what was drawn from it; settings stay. With 'display', that one "
    "alone; without, RViz's Reset button: every display, TF and the time. Data sent only once, "
    "as a latched map is, returns when its display is turned off and on.",
    objectSchema(Json{{"display", displaySchema()}}), false,
    [s](const Json & arguments) {
      Display * display = nullptr;
      Json result{{"reset", "everything"}};
      if (arguments.contains("display")) {
        const auto wanted = stringArgument(arguments, "display");
        if (!wanted) {
          return needs("display");
        }
        const FoundDisplay found = findOne(s->root(), *wanted);
        if (!found.display) {
          return found.failure;
        }
        display = found.display;
        result["reset"] = found.path;
      }
      if (!s->reset(display)) {
        return ToolResult::error("This RViz cannot be reset.");
      }
      return ToolResult::json(result);
    });

  add(
    registry, "set_property", "Set properties",
    "Change settings of a display, of 'Global Options' or of a toolbar 'tool': one as "
    "'property' and 'value', or several as 'properties'. get_display shows each one's type and "
    "value, list_tools a tool's. Nested ones are "
    "'Parent/Child', such as 'Topic/Reliability Policy'. A color is 'r; g; b', a vector "
    "{x, y, z}. A new topic makes RViz subscribe.",
    objectSchema(
      Json{{"display", displaySchema()},
        {"tool", Json{{"type", Json::array({"string", "integer"})},
            {"description", "A tool from list_tools, instead of a display."}}},
        {"property", Json{{"type", "string"}}},
        {"value", Json{{"description", "Of the property's type."}}},
        {"properties", Json{{"type", "object"},
            {"description", "Names and values, as {\"Alpha\": 0.5}."}}}}),
    false,
    [s, history](const Json & arguments) {return setProperty(*s, *history, arguments);});
}

}  // namespace rviz_mcp_server
