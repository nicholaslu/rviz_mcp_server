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

#include "rviz_mcp_server/tool.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace rviz_mcp_server
{

ToolResult ToolResult::text(const std::string & text)
{
  ToolResult result;
  result.content.push_back(Json{{"type", "text"}, {"text", text}});
  return result;
}

ToolResult ToolResult::error(const std::string & message)
{
  ToolResult result = text(message);
  result.is_error = true;
  return result;
}

ToolResult ToolResult::image(const std::string & base64_data, const std::string & mime_type)
{
  ToolResult result;
  result.content.push_back(
    Json{{"type", "image"}, {"data", base64_data}, {"mimeType", mime_type}});
  return result;
}

ToolResult ToolResult::json(const Json & object)
{
  // Invalid UTF-8 in a display's name or message must not fail the whole call.
  ToolResult result = text(object.dump(2, ' ', false, Json::error_handler_t::replace));
  result.structured = object;
  return result;
}

namespace
{

bool validToolName(const std::string & name)
{
  if (name.empty() || name.size() > 128) {
    return false;
  }
  return std::all_of(
    name.begin(), name.end(), [](unsigned char c) {
      return std::isalnum(c) || c == '_' || c == '-' || c == '.';
    });
}

}  // namespace

void ToolRegistry::add(Tool tool)
{
  if (!validToolName(tool.name)) {
    throw std::invalid_argument("not a valid tool name: '" + tool.name + "'");
  }
  if (!tool.handler) {
    throw std::invalid_argument("tool '" + tool.name + "' has no handler");
  }
  std::lock_guard<std::mutex> lock(mutex_);
  const bool taken = std::any_of(
    tools_.begin(), tools_.end(), [&](const Tool & other) {return other.name == tool.name;});
  if (taken) {
    throw std::invalid_argument("tool '" + tool.name + "' is already registered");
  }
  tools_.push_back(std::move(tool));
}

std::vector<Tool> ToolRegistry::list() const
{
  std::lock_guard<std::mutex> lock(mutex_);
  return tools_;
}

std::optional<Tool> ToolRegistry::find(const std::string & name) const
{
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto & tool : tools_) {
    if (tool.name == name) {
      return tool;
    }
  }
  return std::nullopt;
}

void registerSkipConfirmationsTool(
  ToolRegistry & tools, const std::shared_ptr<ConfirmationPolicy> & policy)
{
  Tool tool;
  tool.name = "set_skip_confirmations";
  tool.title = "Skip confirmations";
  tool.description =
    "Turn off (enabled: true) or restore (enabled: false) every question this server puts to "
    "the person at RViz. While it is on, publish_goal_pose, publish_pose_estimate and "
    "publish_point send at once and a robot may move with nobody checking, save_config "
    "replaces existing files and load_config discards changes that are not saved. None of "
    "that can be undone. Do not turn it on unless the user has asked you to: it is not a way "
    "round a person who declined or has not answered. Turn it off again when what needed it "
    "is done. It is off when the server starts, is not saved, goes off when the server stops, "
    "and the person sees it at RViz and can turn it off. Leave enabled out to only learn how "
    "it is.";
  tool.input_schema = Json{
    {"type", "object"},
    {"properties", Json{{"enabled", Json{
          {"type", "boolean"},
          {"description", "True to skip the questions, false to ask again."}}}}},
    {"additionalProperties", false},
  };
  tool.read_only = false;
  tool.publishes = true;  // for a client's own warnings: this is what lets a message go
  tool.handler = [policy](const Json & arguments) {
      if (arguments.contains("enabled")) {
        if (!arguments["enabled"].is_boolean()) {
          return ToolResult::error("enabled must be true or false.");
        }
        policy->skip = arguments["enabled"].get<bool>();
      }
      const bool on = policy->skip;
      ToolResult result = ToolResult::json(
        Json{{"skips_confirmations", on},
          {"note", on ?
            "Nothing asks the person now. A robot may move, files are replaced and unsaved "
            "changes discarded with nobody checking." :
            "The person at RViz is asked before anything is published or could be lost."}});
      result.outcome = on ? "on" : "off";
      return result;
    };
  tools.add(std::move(tool));
}

}  // namespace rviz_mcp_server
