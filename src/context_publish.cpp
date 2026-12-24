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

#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <OgreQuaternion.h>  // NOLINT: cpplint cannot handle the include order here
#include <OgreVector.h>  // NOLINT

#include <QObject>  // NOLINT: cpplint cannot handle the include order here
#include <QPointer>  // NOLINT
#include <QString>  // NOLINT

#include "rclcpp/node.hpp"
#include "rviz_common/config.hpp"
#include "rviz_common/display_context.hpp"
#include "rviz_common/properties/property.hpp"
#include "rviz_common/ros_integration/ros_node_abstraction_iface.hpp"
#include "rviz_common/tool.hpp"
#include "rviz_common/tool_manager.hpp"
#include "rviz_common/yaml_config_writer.hpp"
#include "rviz_default_plugins/tools/point/point_tool.hpp"
#include "rviz_default_plugins/tools/pose/pose_tool.hpp"
#include "rviz_rendering/objects/arrow.hpp"
#include "rviz_rendering/objects/shape.hpp"
#include "rviz_mcp_server/publish.hpp"

namespace rviz_mcp_server
{

namespace
{

// What a tool does on a click is not public. Sending through it, and not
// through a publisher of our own, makes what goes out exactly what a click
// sends: the same topic, QoS, covariance and code.
struct PoseClick : rviz_default_plugins::tools::PoseTool
{
  using rviz_default_plugins::tools::PoseTool::onPoseSet;
};

struct PointClick : rviz_default_plugins::tools::PointTool
{
  using rviz_default_plugins::tools::PointTool::publishPosition;
};

const char * classOf(PublishKind kind)
{
  switch (kind) {
    case PublishKind::goal_pose: return "rviz_default_plugins/SetGoal";
    case PublishKind::pose_estimate: return "rviz_default_plugins/SetInitialPose";
    default: return "rviz_default_plugins/PublishPoint";
  }
}

const char * nameOf(PublishKind kind)
{
  switch (kind) {
    case PublishKind::goal_pose: return "2D Goal Pose";
    case PublishKind::pose_estimate: return "2D Pose Estimate";
    default: return "Publish Point";
  }
}

class ContextPublishScene : public PublishScene
{
public:
  // Nothing of `context` is used before a tool call, as for the other tools.
  explicit ContextPublishScene(rviz_common::DisplayContext * context)
  : context_(context) {}

  ~ContextPublishScene() override
  {
    if (gone()) {
      // RViz is going, with a question still open: what draws the mark may be
      // gone, and the process is ending.
      static_cast<void>(arrow_.release());
      static_cast<void>(sphere_.release());
    }
  }

  std::string fixedFrame() override {return context_->getFixedFrame().toStdString();}

  std::optional<PublishTarget> target(
    PublishKind kind, const Json & which, std::string * why) override
  {
    rviz_common::Tool * tool = find(kind, which, why);
    if (!tool) {
      return std::nullopt;
    }
    auto * properties = tool->getPropertyContainer();
    PublishTarget target;
    if (!which.is_null()) {
      target.tool = (tool->getName() + " (" + tool->getClassId() + ")").toStdString();
    }
    rviz_common::properties::Property * topic = nullptr;
    for (int i = 0; i < properties->numChildren(); ++i) {
      if (properties->childAt(i)->getName() == "Topic") {
        topic = properties->childAt(i);
      }
    }
    // One without a topic tells a panel or an action server in its own way,
    // which only it knows. RViz's own always have one.
    if (topic) {
      try {
        auto node = context_->getRosNodeAbstraction().lock()->get_raw_node();
        target.topic = node->get_node_topics_interface()->resolve_topic_name(
          topic->getValue().toString().toStdString());
        target.subscribers = node->count_subscribers(target.topic);
      } catch (const std::exception &) {
        *why = "The topic of RViz's " + tool->getName().toStdString() +
          " tool is not a valid topic name.";
        return std::nullopt;
      }
    }
    rviz_common::Config saved;
    properties->save(saved);
    rviz_common::YamlConfigWriter writer;
    target.settings = std::to_string(removals_) + " " +
      std::to_string(reinterpret_cast<std::uintptr_t>(tool)) + "\n" +
      writer.writeString(saved).toStdString();
    return target;
  }

  void publish(PublishKind kind, const Json & which, const PublishValues & values) override
  {
    std::string why;
    rviz_common::Tool * tool = find(kind, which, &why);
    if (!tool) {
      throw std::runtime_error(why);
    }
    if (kind == PublishKind::point) {
      auto * point = static_cast<rviz_default_plugins::tools::PointTool *>(tool);
      (point->*& PointClick::publishPosition)(
        Ogre::Vector3(
          static_cast<float>(values.x), static_cast<float>(values.y),
          static_cast<float>(values.z)));
    } else {
      auto * pose = static_cast<rviz_default_plugins::tools::PoseTool *>(tool);
      (pose->*& PoseClick::onPoseSet)(values.x, values.y, values.yaw);
    }
  }

  void show(PublishKind kind, const PublishValues & values) override
  {
    watch();
    hide();
    const Ogre::Vector3 position(
      static_cast<float>(values.x), static_cast<float>(values.y),
      kind == PublishKind::point ? static_cast<float>(values.z) : 0.0f);
    // Magenta, as the tools' own arrow is green.
    if (kind == PublishKind::point) {
      sphere_ = std::make_unique<rviz_rendering::Shape>(
        rviz_rendering::Shape::Sphere, context_->getSceneManager());
      sphere_->setScale(Ogre::Vector3(0.3f, 0.3f, 0.3f));
      sphere_->setColor(1.0f, 0.0f, 1.0f, 1.0f);
      sphere_->setPosition(position);
    } else {
      arrow_ = std::make_unique<rviz_rendering::Arrow>(
        context_->getSceneManager(), nullptr, 2.0f, 0.2f, 0.5f, 0.35f);
      arrow_->setColor(1.0f, 0.0f, 1.0f, 1.0f);
      // As PoseTool turns its own: an arrow is made pointing along -z.
      arrow_->setOrientation(
        Ogre::Quaternion(Ogre::Radian(static_cast<float>(values.yaw)), Ogre::Vector3::UNIT_Z) *
        Ogre::Quaternion(Ogre::Radian(-Ogre::Math::HALF_PI), Ogre::Vector3::UNIT_Y));
      arrow_->setPosition(position);
    }
    context_->queueRender();
  }

  void hide() override
  {
    if ((!arrow_ && !sphere_) || gone()) {
      return;
    }
    arrow_.reset();
    sphere_.reset();
    context_->queueRender();
  }

private:
  /// Whether RViz's manager has been destroyed since something was drawn.
  bool gone() const {return watched_ && !manager_;}

  /// Loading a configuration replaces the tools; a new one may sit where an old
  /// one did, so removals are counted.
  void watch()
  {
    if (watched_) {
      return;
    }
    watched_ = true;
    manager_ = context_;
    if (auto * tools = context_->getToolManager()) {
      QObject::connect(
        tools, &rviz_common::ToolManager::toolRemoved, &watch_,
        [this](rviz_common::Tool *) {++removals_;});
    }
  }

  static rviz_default_plugins::tools::PoseTool * asPoseTool(rviz_common::Tool * tool)
  {
    return dynamic_cast<rviz_default_plugins::tools::PoseTool *>(tool);
  }

  /// The tool named, if it is one that takes a goal.
  rviz_common::Tool * findNamed(const Json & which, std::string * why)
  {
    auto * tools = context_->getToolManager();
    const int count = tools ? tools->numTools() : 0;
    std::vector<rviz_common::Tool *> found;
    if (which.is_number_integer()) {
      const auto number = which.get<std::int64_t>();
      if (number >= 1 && number <= count) {
        found.push_back(tools->getTool(static_cast<int>(number) - 1));
      }
    } else if (which.is_string()) {
      const QString wanted = QString::fromStdString(which.get<std::string>());
      for (int i = 0; i < count; ++i) {
        auto * tool = tools->getTool(i);
        if (tool->getName() == wanted || tool->getClassId() == wanted ||
          tool->getClassId().endsWith("/" + wanted))
        {
          found.push_back(tool);
        }
      }
    }
    if (found.size() != 1) {
      *why = found.empty() ? "RViz's toolbar has no tool " + which.dump() + "." :
        "RViz's toolbar has " + std::to_string(found.size()) + " tools " + which.dump() +
        "; give the number of one in list_tools.";
      return nullptr;
    }
    if (!asPoseTool(found.front()) ||
      found.front()->getClassId() == classOf(PublishKind::pose_estimate))
    {
      *why = "RViz's tool " + which.dump() + " is not one that sends a goal.";
      return nullptr;
    }
    return found.front();
  }

  /// The tools that take a goal but are not RViz's own, for the model to name.
  std::string otherGoalTools()
  {
    std::string names;
    auto * tools = context_->getToolManager();
    for (int i = 0; tools && i < tools->numTools(); ++i) {
      auto * tool = tools->getTool(i);
      if (asPoseTool(tool) && tool->getClassId() != classOf(PublishKind::pose_estimate)) {
        names += (names.empty() ? "" : ", ") + tool->getClassId().toStdString();
      }
    }
    return names;
  }

  rviz_common::Tool * find(PublishKind kind, const Json & which, std::string * why)
  {
    watch();
    if (!which.is_null()) {
      return findNamed(which, why);
    }
    auto * tools = context_->getToolManager();
    rviz_common::Tool * found = nullptr;
    int count = 0;
    for (int i = 0; tools && i < tools->numTools(); ++i) {
      rviz_common::Tool * tool = tools->getTool(i);
      if (tool->getClassId() == classOf(kind)) {
        found = tool;
        ++count;
      }
    }
    if (count == 0) {
      *why = std::string("RViz's toolbar has no ") + nameOf(kind) +
        " tool, so there is no topic to publish to. edit_toolbar adds one.";
      const std::string others = kind == PublishKind::goal_pose ? otherGoalTools() : "";
      if (!others.empty()) {
        *why += " Or name in 'tool' another that takes a goal: " + others + ".";
      }
      return nullptr;
    }
    if (count > 1) {
      *why = std::string("RViz's toolbar has ") + std::to_string(count) + " " + nameOf(kind) +
        " tools, and it is not clear which topic is meant. list_tools shows their topics; "
        "edit_toolbar removes one.";
      if (kind == PublishKind::goal_pose) {
        *why += " Or give in 'tool' the number of the one meant.";
      }
      return nullptr;
    }
    const bool usable = kind == PublishKind::point ?
      dynamic_cast<rviz_default_plugins::tools::PointTool *>(found) != nullptr :
      dynamic_cast<rviz_default_plugins::tools::PoseTool *>(found) != nullptr;
    if (!usable) {
      *why = std::string("RViz's ") + nameOf(kind) + " tool cannot be used by this server.";
      return nullptr;
    }
    return found;
  }

  rviz_common::DisplayContext * context_;
  QPointer<QObject> manager_;  // null once RViz's manager is destroyed
  bool watched_ = false;
  QObject watch_;              // ends the connection with this object
  std::uint64_t removals_ = 0;
  std::unique_ptr<rviz_rendering::Arrow> arrow_;
  std::unique_ptr<rviz_rendering::Shape> sphere_;
};

}  // namespace

std::unique_ptr<PublishScene> makeContextPublishScene(rviz_common::DisplayContext * context)
{
  return std::make_unique<ContextPublishScene>(context);
}

}  // namespace rviz_mcp_server
