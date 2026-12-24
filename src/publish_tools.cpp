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

#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "rviz_mcp_server/publish.hpp"
#include "one_line.hpp"

namespace rviz_mcp_server
{

namespace
{

constexpr double kPi = 3.14159265358979323846;

/// How each kind is spoken of.
struct Words
{
  const char * tool;     // as RViz's toolbar names it
  const char * name;     // of the MCP tool
  const char * title;    // of the MCP tool
  const char * asks;     // the question's title
  const char * about;    // for the model
};

const Words & words(PublishKind kind)
{
  static const Words goal{
    "2D Goal Pose", "publish_goal_pose", "Send a navigation goal",
    "Let the AI send a navigation goal? The robot may move.",
    "Send a navigation goal, as RViz's 2D Goal Pose tool does."};
  static const Words estimate{
    "2D Pose Estimate", "publish_pose_estimate", "Set the robot's pose estimate",
    "Let the AI set the robot's pose estimate? Navigation may act on it.",
    "Tell localization where the robot is, as RViz's 2D Pose Estimate tool does."};
  static const Words point{
    "Publish Point", "publish_point", "Publish a clicked point",
    "Let the AI publish a clicked point? The robot may move in response.",
    "Send a point, as RViz's Publish Point tool does."};
  switch (kind) {
    case PublishKind::goal_pose: return goal;
    case PublishKind::pose_estimate: return estimate;
    default: return point;
  }
}

std::string number(double value, const char * format = "%.3f")
{
  char text[32];
  std::snprintf(text, sizeof(text), std::fabs(value) < 1e9 ? format : "%g", value);
  return text;
}

double degrees(double yaw)
{
  const double turn = std::remainder(yaw, 2.0 * kPi) * 180.0 / kPi;
  return turn <= -180.0 ? turn + 360.0 : turn;
}

bool finite(const Json & arguments, const char * name, double * value)
{
  if (!arguments.contains(name) || !arguments[name].is_number()) {
    return false;
  }
  *value = arguments[name].get<double>();
  // What a tool sends is a float in places, so it must still be one as that.
  return std::isfinite(*value) && std::fabs(*value) <= std::numeric_limits<float>::max();
}

struct Request
{
  PublishValues values;
  std::string frame;
  Json tool;  // null for RViz's own
};

std::optional<ToolResult> read(PublishKind kind, const Json & arguments, Request * request)
{
  const bool is_point = kind == PublishKind::point;
  PublishValues & values = request->values;
  const bool numbers = finite(arguments, "x", &values.x) && finite(arguments, "y", &values.y) &&
    (is_point ? finite(arguments, "z", &values.z) : finite(arguments, "yaw", &values.yaw));
  if (!numbers) {
    return ToolResult::error(
      std::string("x, y and ") + (is_point ? "z" : "yaw") + " must be finite numbers.");
  }
  if (!arguments.contains("frame") || !arguments["frame"].is_string() ||
    arguments["frame"].get<std::string>().empty())
  {
    return ToolResult::error("Say in frame which frame the coordinates are in.");
  }
  request->frame = arguments["frame"].get<std::string>();
  if (kind == PublishKind::goal_pose) {
    request->tool = arguments.value("tool", Json());
  }
  return std::nullopt;
}

std::optional<ToolResult> wrongFrame(PublishScene & scene, const std::string & frame)
{
  const std::string fixed = scene.fixedFrame();
  if (fixed.empty()) {
    return ToolResult::error("RViz has no Fixed Frame, so there is nothing to publish in.");
  }
  if (frame != fixed) {
    return ToolResult::error(
      "RViz publishes in its Fixed Frame, which is '" + fixed + "', not '" + frame +
      "'. Give the coordinates in that frame.");
  }
  return std::nullopt;
}

/// Whether what the person was asked about is still what would be sent.
std::optional<ToolResult> changedSince(
  PublishScene & scene, PublishKind kind, const Request & request, const PublishTarget & asked)
{
  std::string why;
  const auto now = scene.target(kind, request.tool, &why);
  const bool same = now && now->topic == asked.topic && now->tool == asked.tool &&
    now->settings == asked.settings;
  std::string changed;
  if (scene.fixedFrame() != request.frame) {
    changed = "The Fixed Frame changed";
  } else if (!same) {
    changed = "RViz's " + (asked.tool.empty() ? words(kind).tool : asked.tool) + " tool changed";
  } else if (asked.subscribers == 0 && now->subscribers > 0) {
    changed = "Something began to listen, which the person was told nothing did,";
  } else {
    return std::nullopt;
  }
  ToolResult result = ToolResult::error(
    changed + " while the person was being asked, so nothing was published. Ask again if it "
    "is still wanted.");
  result.outcome = "changed";
  return result;
}

std::string question(
  PublishKind kind, const Request & request, const PublishTarget & target)
{
  const PublishValues & values = request.values;
  std::string message = target.tool.empty() ? "" : "Tool: " + onOneLine(target.tool) + "\n";
  message += target.topic.empty() ? "RViz does not know where this tool sends it." :
    "Topic: " + onOneLine(target.topic);
  message += "\nPosition: x " + number(values.x) + " m, y " + number(values.y) + " m";
  if (kind == PublishKind::point) {
    message += ", z " + number(values.z) + " m";
  }
  message += " in " + onOneLine(request.frame);
  if (kind != PublishKind::point) {
    message += "\nHeading: " + number(degrees(values.yaw), "%.1f") + "\u00b0";
  }
  message += "\n";
  if (target.subscribers == 0 && !target.topic.empty()) {
    message += "\nNothing is listening on this topic right now.";
  }
  return message + "\nShown in magenta in the 3D view.";
}

/// Say in the result, and in the log, who let the message go.
void noteConsent(ToolResult & done, const char * confirmation, const char * outcome)
{
  Json sent = done.structured;
  sent["confirmation"] = confirmation;
  done = ToolResult::json(sent);
  done.outcome = outcome;
}

Json numberProperty(const std::string & description)
{
  return Json{{"type", "number"}, {"description", description}};
}

void add(
  ToolRegistry & tools, const std::shared_ptr<PublishScene> & shared, PublishKind kind)
{
  PublishScene & scene = *shared;
  // For what may outlive the server that registered it.
  const std::weak_ptr<PublishScene> kept = shared;
  const bool is_point = kind == PublishKind::point;
  const Words & said = words(kind);

  Json properties{
    {"x", numberProperty("Meters.")},
    {"y", numberProperty("Meters.")},
    {"frame", Json{
        {"type", "string"},
        {"description", "Must be RViz's Fixed Frame (see get_global_options)."}}},
  };
  if (is_point) {
    properties["z"] = numberProperty("Meters.");
  } else {
    properties["yaw"] = numberProperty(
      "Radians, counterclockwise from the frame's x axis.");
  }
  if (kind == PublishKind::goal_pose) {
    properties["tool"] = Json{
      {"type", Json::array({"string", "integer"})},
      {"description",
        "Another toolbar tool that takes a goal, by name, class or number in list_tools. With "
        "nav2_rviz_plugins/GoalTool the Navigation 2 panel can follow and cancel it."}};
  }

  Tool tool;
  tool.name = said.name;
  tool.title = said.title;
  tool.description = std::string(said.about) +
    " This reaches the robot: use it only when the user asks to move or localize the robot. "
    "Success means only that the message was published.";
  tool.input_schema = Json{
    {"type", "object"}, {"properties", std::move(properties)},
    {"required", Json::array({"x", "y", is_point ? "z" : "yaw", "frame"})},
    {"additionalProperties", false},
  };
  tool.read_only = false;
  tool.publishes = true;


  tool.confirmation = [&scene, kept, kind](const Json & arguments, Confirmation & ask)
    -> std::optional<ToolResult> {
      Request request;
      if (auto refusal = read(kind, arguments, &request)) {
        return refusal;
      }
      if (auto refusal = wrongFrame(scene, request.frame)) {
        return refusal;
      }
      std::string why;
      const auto target = scene.target(kind, request.tool, &why);
      if (!target) {
        return ToolResult::error(why);
      }
      ask.consequence = (target->topic.empty() ? "Sent with the tool " + target->tool :
        "Sent to " + target->topic) + " with nobody checking.";
      ask.unasked_outcome = "published without asking";
      // Nobody is told how many listen then, so more of them is no change.
      ask.still_unasked = [&scene, kind, request, before = *target]() {
          PublishTarget now = before;
          now.subscribers = std::numeric_limits<size_t>::max();
          return changedSince(scene, kind, request, now);
        };
      ask.note = [](ToolResult & done) {
          noteConsent(done, "allowed by the person at RViz", "published");
        };
      ask.title = words(kind).asks;
      ask.message = question(kind, request, *target);
      ask.in_view = true;
      ask.show = [&scene, kept, kind, values = request.values]() {
          scene.show(kind, values);
          // Run when the question is over, which may be after the server was
          // stopped and all of this destroyed.
          return std::function<void()>(
            [kept] {
              if (auto still_there = kept.lock()) {
                still_there->hide();
              }
            });
        };
      // Held by this question, not by the tool: another call may prepare its
      // own, and be turned away, while this one is open.
      ask.still = [&scene, kind, request, before = *target]() {
          return changedSince(scene, kind, request, before);
        };
      ask.otherwise = std::string("The person can do it themselves with the ") + words(kind).tool +
        " tool in RViz's toolbar.";
      return std::nullopt;
    };

  tool.handler = [&scene, kind](const Json & arguments) {
      Request request;
      if (auto refusal = read(kind, arguments, &request)) {
        return *refusal;
      }
      if (auto refusal = wrongFrame(scene, request.frame)) {
        return *refusal;
      }
      std::string why;
      const auto target = scene.target(kind, request.tool, &why);
      if (!target) {
        return ToolResult::error(why);
      }
      scene.publish(kind, request.tool, request.values);
      // Where another tool sends a goal, and whether it does, is its own affair.
      const bool known = !target->topic.empty();
      Json sent{
        {known ? "published" : "handed_to_tool", true}, {"frame", request.frame},
        {"x", request.values.x}, {"y", request.values.y},
        {"note", known ?
          "The message was published. That does not mean that anything received or accepted "
          "it, or that a robot will get there." :
          "The tool was given the goal. What it did with it RViz cannot tell; the panel that "
          "goes with the tool may show it (read_controls)."},
      };
      if (!target->tool.empty()) {
        sent["tool"] = target->tool;
      }
      if (!target->topic.empty()) {
        sent["topic"] = target->topic;
        sent["subscribers"] = target->subscribers;
      }
      sent[kind == PublishKind::point ? "z" : "yaw"] =
        kind == PublishKind::point ? request.values.z : request.values.yaw;
      return ToolResult::json(sent);
    };

  tools.add(std::move(tool));
}

}  // namespace

void registerPublishTools(ToolRegistry & tools, const std::shared_ptr<PublishScene> & scene)
{
  add(tools, scene, PublishKind::goal_pose);
  add(tools, scene, PublishKind::pose_estimate);
  add(tools, scene, PublishKind::point);
}

}  // namespace rviz_mcp_server
