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

#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "rviz_mcp_server/publish.hpp"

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
    "An AI agent asks to send a navigation goal (2D Goal Pose). The robot may move.",
    "Send a navigation goal, as clicking with RViz's 2D Goal Pose tool does."};
  static const Words estimate{
    "2D Pose Estimate", "publish_pose_estimate", "Set the robot's pose estimate",
    "An AI agent asks to reset where the robot thinks it is (2D Pose Estimate). "
    "Navigation may act on it.",
    "Tell localization where the robot is, as RViz's 2D Pose Estimate tool does."};
  static const Words point{
    "Publish Point", "publish_point", "Publish a clicked point",
    "An AI agent asks to publish a clicked point (Publish Point). "
    "Whatever listens may move in response.",
    "Send a point, as clicking with RViz's Publish Point tool does."};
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

/// Names from a configuration file must not be able to add lines to a question.
std::string onOneLine(std::string text)
{
  for (char & c : text) {
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) {
      c = '?';
    }
  }
  return text;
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
  PublishScene & scene, PublishKind kind, const std::string & frame, const PublishTarget & asked)
{
  std::string why;
  const auto now = scene.target(kind, &why);
  std::string changed;
  if (scene.fixedFrame() != frame) {
    changed = "The Fixed Frame changed";
  } else if (!now || now->topic != asked.topic || now->settings != asked.settings) {
    changed = std::string("RViz's ") + words(kind).tool + " tool changed";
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
  std::string message = "Topic: " + onOneLine(target.topic) + "\nSubscribers: " +
    (target.subscribers == 0 ?
    std::string("none. Nothing is listening on this topic now.") :
    std::to_string(target.subscribers)) +
    "\nFrame: " + onOneLine(request.frame) +
    "\nPosition: x " + number(values.x) + " m, y " + number(values.y) + " m";
  if (kind == PublishKind::point) {
    message += ", z " + number(values.z) + " m";
  } else {
    message += "\nHeading: " + number(degrees(values.yaw), "%.1f") +
      "\u00b0, counterclockwise from the frame's x axis";
  }
  if (!target.covariance.empty()) {
    message += "\nCovariance: " + onOneLine(target.covariance);
  }
  return message + "\n\nThe magenta mark in the 3D view shows it. Allowing sends one message.";
}

/// Say in the result, and in the log, who let the message go.
void noteConsent(ToolResult & done, const char * confirmation, const char * outcome)
{
  Json sent = done.structured;
  sent["confirmation"] = confirmation;
  done = ToolResult::json(sent);
  done.outcome = outcome;
}

void addSwitch(ToolRegistry & tools, const std::shared_ptr<PublishPolicy> & policy)
{
  Tool tool;
  tool.name = "set_publish_without_asking";
  tool.title = "Publish without asking";
  tool.description =
    "Turn off (enabled: true) or restore (enabled: false) the question put to the person at "
    "RViz before publish_goal_pose, publish_pose_estimate and publish_point. While it is on, "
    "those send at once and a robot may move with nobody checking. Do not turn it on unless "
    "the user has asked you to: it is not a way round a person who declined or has not "
    "answered. Turn it off again when what needed it is done. It is off when the server "
    "starts, is not saved, goes off when the server stops, and the person sees it in the MCP "
    "Server panel and can turn it off. Leave enabled out to only learn how it is. It changes "
    "nothing about the questions before a file is saved or loaded.";
  tool.input_schema = Json{
    {"type", "object"},
    {"properties", Json{{"enabled", Json{
          {"type", "boolean"},
          {"description", "True to publish without asking, false to ask again."}}}}},
    {"additionalProperties", false},
  };
  tool.read_only = false;
  tool.publishes = true;  // for a client's own warnings: this is what lets a message go
  tool.handler = [policy](const Json & arguments) {
      if (arguments.contains("enabled")) {
        if (!arguments["enabled"].is_boolean()) {
          return ToolResult::error("enabled must be true or false.");
        }
        policy->without_asking = arguments["enabled"].get<bool>();
      }
      const bool on = policy->without_asking;
      ToolResult result = ToolResult::json(
        Json{{"publishes_without_asking", on},
          {"note", on ?
            "Publishing tools now send at once, with nobody checking. A robot may move." :
            "The person at RViz is asked before each message is published."}});
      result.outcome = on ? "on" : "off";
      return result;
    };
  tools.add(std::move(tool));
}

Json numberProperty(const std::string & description)
{
  return Json{{"type", "number"}, {"description", description}};
}

void add(
  ToolRegistry & tools, const std::shared_ptr<PublishScene> & shared,
  const std::shared_ptr<PublishPolicy> & policy, PublishKind kind)
{
  PublishScene & scene = *shared;
  // For what may outlive the server that registered it.
  const std::weak_ptr<PublishScene> kept = shared;
  const bool is_point = kind == PublishKind::point;
  const Words & said = words(kind);

  Json properties{
    {"x", numberProperty("Metres, in the frame given.")},
    {"y", numberProperty("Metres, in the frame given.")},
    {"frame", Json{
        {"type", "string"},
        {"description",
          "The frame the coordinates are in. It must be RViz's Fixed Frame, as "
          "get_global_options reports it."}}},
  };
  if (is_point) {
    properties["z"] = numberProperty("Metres, in the frame given.");
  } else {
    properties["yaw"] = numberProperty(
      "Heading in radians, counterclockwise from the frame's x axis.");
  }

  Tool tool;
  tool.name = said.name;
  tool.title = said.title;
  tool.description = std::string(said.about) +
    " This reaches the robot. The person at RViz is asked every time, shown the topic, the "
    "frame and the position, and nothing is sent unless they allow that one message; do not "
    "call it when nobody is there to answer. Only while publishing without asking is on (see "
    "set_publish_without_asking) is it sent at once, with nobody checking. The topic and "
    "settings are those of the tool in "
    "RViz's toolbar. Success means only that the message was published: not that anything "
    "received it, accepted it, or that a robot will get there.";
  tool.input_schema = Json{
    {"type", "object"}, {"properties", std::move(properties)},
    {"required", Json::array({"x", "y", is_point ? "z" : "yaw", "frame"})},
    {"additionalProperties", false},
  };
  tool.read_only = false;
  tool.publishes = true;


  tool.confirmation = [&scene, kept, policy, kind](const Json & arguments, Confirmation & ask)
    -> std::optional<ToolResult> {
      Request request;
      if (auto refusal = read(kind, arguments, &request)) {
        return refusal;
      }
      if (auto refusal = wrongFrame(scene, request.frame)) {
        return refusal;
      }
      std::string why;
      const auto target = scene.target(kind, &why);
      if (!target) {
        return ToolResult::error(why);
      }
      if (policy->without_asking) {
        ask.needed = false;
        ask.still = [&scene, policy, kind, frame = request.frame, before = *target]()
          -> std::optional<ToolResult> {
            if (!policy->without_asking) {
              return ToolResult::error(
                "Publishing without asking was turned off before this was sent, so nothing was "
                "published. Call again and the person will be asked.");
            }
            // Nobody was told how many listen, so more of them is no change.
            PublishTarget now = before;
            now.subscribers = std::numeric_limits<size_t>::max();
            return changedSince(scene, kind, frame, now);
          };
        ask.note = [](ToolResult & done) {
            noteConsent(
              done, "skipped: publishing without asking was on", "published without asking");
          };
        return std::nullopt;
      }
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
      ask.still = [&scene, kind, frame = request.frame, before = *target]() {
          return changedSince(scene, kind, frame, before);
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
      const auto target = scene.target(kind, &why);
      if (!target) {
        return ToolResult::error(why);
      }
      scene.publish(kind, request.values);
      Json sent{
        {"published", true}, {"topic", target->topic}, {"frame", request.frame},
        {"x", request.values.x}, {"y", request.values.y},
        {"subscribers", target->subscribers},
        {"note",
          "The message was published. That does not mean that anything received or accepted "
          "it, or that a robot will get there."},
      };
      sent[kind == PublishKind::point ? "z" : "yaw"] =
        kind == PublishKind::point ? request.values.z : request.values.yaw;
      return ToolResult::json(sent);
    };

  tools.add(std::move(tool));
}

}  // namespace

void registerPublishTools(
  ToolRegistry & tools, const std::shared_ptr<PublishScene> & scene,
  const std::shared_ptr<PublishPolicy> & policy)
{
  add(tools, scene, policy, PublishKind::goal_pose);
  add(tools, scene, policy, PublishKind::pose_estimate);
  add(tools, scene, policy, PublishKind::point);
  addSwitch(tools, policy);
}

}  // namespace rviz_mcp_server
