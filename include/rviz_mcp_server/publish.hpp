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

#ifndef RVIZ_MCP_SERVER__PUBLISH_HPP_
#define RVIZ_MCP_SERVER__PUBLISH_HPP_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

#include "rviz_mcp_server/tool.hpp"

namespace rviz_common
{
class DisplayContext;
}

namespace rviz_mcp_server
{

/// What RViz's own toolbar can send that a robot may act on.
enum class PublishKind {goal_pose, pose_estimate, point};

/// Where one of those tools would send now, and with what.
struct PublishTarget
{
  std::string topic;  // as resolved, remappings applied
  size_t subscribers = 0;
  std::string covariance;  // for the person to read; empty if the message has none
  /// Everything about the tool that shapes what is sent. A change means that
  /// what the person was asked about is not what would go out.
  std::string settings;
};

struct PublishValues
{
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;    // a point only
  double yaw = 0.0;  // a pose only, radians
};

/// What the publishing tools need of RViz. All of it runs on the main thread.
class PublishScene
{
public:
  virtual ~PublishScene() = default;

  virtual std::string fixedFrame() = 0;

  /// Nothing, and why, unless the toolbar holds exactly one tool of this kind
  /// with a usable topic.
  virtual std::optional<PublishTarget> target(PublishKind kind, std::string * why) = 0;

  /// Send as a click with that tool would, with its publisher.
  virtual void publish(PublishKind kind, const PublishValues & values) = 0;

  /// Draw in the 3D view where it would go, until hide().
  virtual void show(PublishKind kind, const PublishValues & values) = 0;
  virtual void hide() = 0;
};

/// Whether the publishing tools send without asking the person at RViz: off
/// until they or an agent turn it on, and kept nowhere. Main thread only.
struct PublishPolicy
{
  bool without_asking = false;
};

/// Register publish_goal_pose, publish_pose_estimate and publish_point, each of
/// which sends one message, after the person at RViz allows it unless `policy`
/// says not to ask, and set_publish_without_asking, which changes `policy`.
/// The tools run only while `scene` lives; what takes a question's mark away
/// may run later, and then does nothing.
void registerPublishTools(
  ToolRegistry & tools, const std::shared_ptr<PublishScene> & scene,
  const std::shared_ptr<PublishPolicy> & policy);

/// The scene behind a running RViz. `context` must outlive it.
std::unique_ptr<PublishScene> makeContextPublishScene(rviz_common::DisplayContext * context);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__PUBLISH_HPP_
