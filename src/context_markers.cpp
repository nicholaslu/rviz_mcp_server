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
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <OgreMovableObject.h>
#include <OgreQuaternion.h>
#include <OgreSceneManager.h>
#include <OgreSceneNode.h>
#include <OgreVector.h>

#include <QMetaObject>  // NOLINT: cpplint cannot handle the include order here
#include <QPointer>  // NOLINT
#include <QString>  // NOLINT
#ifndef RVIZ_NO_QT_WIDGETS
#include <QAction>  // NOLINT
#include <QMenu>  // NOLINT
#endif

#include "rviz_common/display.hpp"
#include "rviz_common/display_context.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/frame_manager_iface.hpp"
#include "rviz_common/interaction/handler_manager_iface.hpp"
#include "rviz_common/interaction/selection_handler.hpp"
#include "rviz_common/interactive_object.hpp"
#include "rviz_common/render_panel.hpp"
#include "rviz_default_plugins/displays/interactive_markers/interactive_marker.hpp"
#include "rviz_default_plugins/displays/interactive_markers/interactive_marker_control.hpp"
#include "rviz_mcp_server/markers.hpp"
#include "rviz_mcp_server/rviz_tools.hpp"
#include "rviz_rendering/objects/axes.hpp"
#include "rviz_rendering/objects/movable_text.hpp"
#include "visualization_msgs/msg/interactive_marker_control.hpp"
#include "visualization_msgs/msg/interactive_marker_feedback.hpp"

namespace rviz_mcp_server
{

namespace
{

using rviz_default_plugins::displays::InteractiveMarker;
using rviz_default_plugins::displays::InteractiveMarkerControl;
using Feedback = visualization_msgs::msg::InteractiveMarkerFeedback;
using ControlMessage = visualization_msgs::msg::InteractiveMarkerControl;

/// Where a control is in the scene, which it does not tell. Read through
/// pointers to members, which a derived class may take.
struct ControlInside : InteractiveMarkerControl
{
  static Ogre::SceneNode * reference(const InteractiveMarkerControl & control)
  {
    return control.*(&ControlInside::reference_node_);
  }
  static Ogre::SceneNode * frame(const InteractiveMarkerControl & control)
  {
    return control.*(&ControlInside::control_frame_node_);
  }
  static Ogre::SceneNode * markers(const InteractiveMarkerControl & control)
  {
    return control.*(&ControlInside::markers_node_);
  }
  static const Ogre::Quaternion & orientation(const InteractiveMarkerControl & control)
  {
    return control.*(&ControlInside::control_orientation_);
  }
};

const char * modeName(int mode)
{
  switch (mode) {
    case ControlMessage::MENU: return "menu";
    case ControlMessage::BUTTON: return "button";
    case ControlMessage::MOVE_AXIS: return "move_axis";
    case ControlMessage::MOVE_PLANE: return "move_plane";
    case ControlMessage::ROTATE_AXIS: return "rotate_axis";
    case ControlMessage::MOVE_ROTATE: return "move_rotate";
    case ControlMessage::MOVE_3D: return "move_3d";
    case ControlMessage::ROTATE_3D: return "rotate_3d";
    case ControlMessage::MOVE_ROTATE_3D: return "move_rotate_3d";
    default: return "none";
  }
}

MarkerPose poseOf(const Ogre::Vector3 & position, const Ogre::Quaternion & orientation)
{
  MarkerPose pose;
  pose.position = {{position.x, position.y, position.z}};
  pose.orientation = {{orientation.x, orientation.y, orientation.z, orientation.w}};
  return pose;
}

Ogre::Vector3 positionOf(const MarkerPose & pose)
{
  return Ogre::Vector3(
    static_cast<Ogre::Real>(pose.position[0]), static_cast<Ogre::Real>(pose.position[1]),
    static_cast<Ogre::Real>(pose.position[2]));
}

Ogre::Quaternion orientationOf(const MarkerPose & pose)
{
  Ogre::Quaternion orientation(
    static_cast<Ogre::Real>(pose.orientation[3]), static_cast<Ogre::Real>(pose.orientation[0]),
    static_cast<Ogre::Real>(pose.orientation[1]), static_cast<Ogre::Real>(pose.orientation[2]));
  orientation.normalise();
  return orientation;
}

/// The last text written below a node, but not in any of `apart`.
void lastText(
  const Ogre::SceneNode * node, const std::vector<const Ogre::SceneNode *> & apart,
  std::string * text)
{
  if (std::find(apart.begin(), apart.end(), node) != apart.end()) {
    return;
  }
  for (const Ogre::MovableObject * object : node->getAttachedObjects()) {
    if (auto * caption = dynamic_cast<const rviz_rendering::MovableText *>(object)) {
      *text = caption->getCaption();
    }
  }
  for (const Ogre::Node * child : node->getChildren()) {
    if (auto * below = dynamic_cast<const Ogre::SceneNode *>(child)) {
      lastText(below, apart, text);
    }
  }
}

/// A menu entry's title without the box or the space RViz draws before it.
MarkerMenuItem itemTitled(const QString & drawn)
{
  MarkerMenuItem item;
  QString title = drawn;
  if (title.startsWith(QChar(0x2611)) || title.startsWith(QChar(0x2610))) {
    item.checkable = true;
    item.checked = title.startsWith(QChar(0x2611));
    title.remove(0, 1);
  }
  item.title = title.simplified().toStdString();
  return item;
}

#ifdef RVIZ_NO_QT_WIDGETS

using MenuItem = rviz_common::ContextMenuItem;

std::vector<MenuItem> menuOf(InteractiveMarker * marker)
{
  return marker->hasMenu() ? marker->getMenuItems() : std::vector<MenuItem>();
}
QString drawnTitle(const MenuItem & item) {return item.title;}
std::vector<MenuItem> below(const MenuItem & item) {return item.children;}
void act(const MenuItem & item)
{
  if (item.activate) {
    item.activate();
  }
}

#else

using MenuItem = QAction *;

std::vector<MenuItem> itemsOf(const QMenu * menu)
{
  std::vector<MenuItem> items;
  for (auto * action : menu ? menu->actions() : QList<QAction *>()) {
    if (!action->isSeparator()) {
      items.push_back(action);
    }
  }
  return items;
}
std::vector<MenuItem> menuOf(InteractiveMarker * marker)
{
  return itemsOf(marker->hasMenu() ? marker->getMenu().get() : nullptr);
}
QString drawnTitle(const MenuItem & item) {return item->text();}
std::vector<MenuItem> below(const MenuItem & item) {return itemsOf(item->menu());}
void act(const MenuItem & item) {item->trigger();}

#endif

std::vector<MarkerMenuItem> described(const std::vector<MenuItem> & items)
{
  std::vector<MarkerMenuItem> all;
  for (const auto & item : items) {
    all.push_back(itemTitled(drawnTitle(item)));
    all.back().children = described(below(item));
  }
  return all;
}

/// The one item a path of titles leads to.
std::optional<MenuItem> itemAt(
  std::vector<MenuItem> items, const std::vector<std::string> & path)
{
  std::optional<MenuItem> found;
  for (const auto & title : path) {
    found.reset();
    for (const auto & item : items) {
      if (itemTitled(drawnTitle(item)).title == title) {
        if (found) {
          return std::nullopt;  // two alike: not to be guessed between
        }
        found = item;
      }
    }
    if (!found) {
      return std::nullopt;
    }
    items = below(*found);
  }
  return items.empty() ? found : std::nullopt;
}

class ContextMarkers : public Markers
{
public:
  explicit ContextMarkers(rviz_common::DisplayContext * context)
  : context_(context) {}

  ~ContextMarkers() override {release();}

  std::vector<MarkerInfo> list() override
  {
    std::vector<MarkerInfo> all;
    for (auto & each : found()) {
      all.push_back(std::move(each.info));
    }
    return all;
  }

  bool transform(
    const std::string & from, const std::string & to, MarkerPose * pose,
    std::string * why) override
  {
    if (from == to) {
      return true;
    }
    Ogre::Vector3 from_position;
    Ogre::Vector3 to_position;
    Ogre::Quaternion from_orientation;
    Ogre::Quaternion to_orientation;
    auto * frames = context_->getFrameManager();
    for (const auto & each : {
          std::tie(from, from_position, from_orientation),
          std::tie(to, to_position, to_orientation)})
    {
      if (!frames->getTransform(std::get<0>(each), std::get<1>(each), std::get<2>(each))) {
        *why = "RViz has no transform for the frame '" + std::get<0>(each) + "'";
        return false;
      }
    }
    const Ogre::Quaternion back = to_orientation.Inverse();
    const Ogre::Vector3 position =
      back * (from_position + from_orientation * positionOf(*pose) - to_position);
    *pose = poseOf(position, back * from_orientation * orientationOf(*pose));
    return true;
  }

  bool grab(const MarkerInfo & which, const std::string & control) override
  {
    release();
    held_ = markerOf(which);
    if (!held_) {
      return false;
    }
    held_by_ = control;
    // What pressing the mouse on it sends, in the order it does.
    send(Feedback::POSE_UPDATE);
    send(Feedback::MOUSE_DOWN);
    if (held_) {
      held_->startDragging();
    }
    return !held_.isNull();
  }

  bool drag(const MarkerPose & pose) override
  {
    if (!held_) {
      return false;
    }
    // RViz sends it on with its next frame, as while a mouse drags it.
    held_->setPose(positionOf(pose), orientationOf(pose), held_by_);
    context_->queueRender();
    return true;
  }

  void release() override
  {
    if (held_) {
      send(Feedback::POSE_UPDATE);
    }
    if (held_) {
      send(Feedback::MOUSE_UP);
    }
    if (held_) {
      held_->stopDragging();
    }
    held_ = nullptr;
  }

  bool click() override
  {
    if (held_) {
      send(Feedback::BUTTON_CLICK);
    }
    return !held_.isNull();
  }

  bool choose(const MarkerInfo & which, const std::vector<std::string> & item) override
  {
    QPointer<InteractiveMarker> marker = markerOf(which);
    if (!marker || !itemAt(menuOf(marker), item)) {
      return false;
    }
    QMetaObject::invokeMethod(
      marker, [marker, item] {
        if (!marker) {
          return;
        }
        if (const auto chosen = itemAt(menuOf(marker), item)) {
          // The control RViz says a menu was opened from is the last one used.
          // It was opened from none here, and an old one must not be named.
          marker->setPose(marker->getPosition(), marker->getOrientation(), "");
          act(*chosen);
        }
      }, Qt::QueuedConnection);
    return true;
  }

  std::function<void()> showTargets(
    const std::vector<std::pair<std::string, MarkerPose>> & targets) override
  {
    drawn_ = std::make_shared<std::vector<std::unique_ptr<rviz_rendering::Axes>>>();
    for (const auto & target : targets) {
      MarkerPose pose = target.second;
      std::string why;
      if (!transform(target.first, context_->getFixedFrame().toStdString(), &pose, &why)) {
        continue;
      }
      auto axes = std::make_unique<rviz_rendering::Axes>(
        context_->getSceneManager(), nullptr, 0.2f, 0.02f);
      axes->setPosition(positionOf(pose));
      axes->setOrientation(orientationOf(pose));
      drawn_->push_back(std::move(axes));
    }
    context_->queueRender();
    // Holds none of it: the question may be over only after all this is gone.
    return [context = context_, kept = std::weak_ptr(drawn_)] {
             if (auto drawn = kept.lock()) {
               drawn->clear();
               context->queueRender();
             }
           };
  }

  void reset() override
  {
    release();
    drawn_.reset();
  }

private:
  struct Found
  {
    MarkerInfo info;
    InteractiveMarker * marker = nullptr;
  };

  void send(uint8_t event)
  {
    Feedback feedback;
    feedback.control_name = held_by_;
    feedback.event_type = event;
    held_->publishFeedback(feedback);
  }

  QPointer<InteractiveMarker> markerOf(const MarkerInfo & which)
  {
    QPointer<InteractiveMarker> only;
    for (const auto & each : found()) {
      if (each.info.name == which.name && each.info.display == which.display &&
        each.info.frame == which.frame)
      {
        if (only) {
          return nullptr;  // two alike: not to be guessed between
        }
        only = each.marker;
      }
    }
    return only;
  }

  std::vector<Found> found()
  {
    // RViz keeps no list of these. What a person can take hold of is known to
    // the picking, though, and that leads to the marker.
    std::map<InteractiveMarker *, std::vector<std::shared_ptr<InteractiveMarkerControl>>> markers;
    {
      auto manager = context_->getHandlerManager();
      const auto lock = manager->lock();
      for (const auto & each : manager->handlers()) {
        const auto handler = each.lock();
        if (!handler) {
          continue;
        }
        const auto control =
          std::dynamic_pointer_cast<InteractiveMarkerControl>(
          handler->getInteractiveObject().lock());
        if (!control || !control->getParent()) {
          continue;
        }
        auto & controls = markers[control->getParent()];
        if (std::find(controls.begin(), controls.end(), control) == controls.end()) {
          controls.push_back(control);
        }
      }
    }
    const auto displays = collectDisplays(context_->getRootDisplayGroup());
    std::vector<Found> all;
    for (auto & each : markers) {
      Found one;
      one.marker = each.first;
      one.info = describe(each.first, &each.second, displays);
      all.push_back(std::move(one));
    }
    std::sort(
      all.begin(), all.end(), [](const Found & a, const Found & b) {
        return std::tie(a.info.display, a.info.name) < std::tie(b.info.display, b.info.name);
      });
    return all;
  }

  static MarkerInfo describe(
    InteractiveMarker * marker, std::vector<std::shared_ptr<InteractiveMarkerControl>> * controls,
    const std::vector<DisplayEntry> & displays)
  {
    MarkerInfo info;
    info.name = marker->getName();
    info.frame = marker->getReferenceFrame();
    info.pose = poseOf(marker->getPosition(), marker->getOrientation());
    info.menu = described(menuOf(marker));
    std::sort(
      controls->begin(), controls->end(),
      [](const auto & a, const auto & b) {return a->getName() < b->getName();});
    std::vector<const Ogre::SceneNode *> theirs;
    for (const auto & each : *controls) {
      if (!each->isInteractive()) {
        continue;  // only looked at, as the marker's description is
      }
      MarkerControl control;
      control.name = each->getName();
      control.description = each->getDescription().simplified().toStdString();
      control.mode = modeName(each->getInteractionMode());
      control.turns = each->getOrientationMode() == ControlMessage::INHERIT;
      control.faces_view = each->getOrientationMode() == ControlMessage::VIEW_FACING;
      const Ogre::Vector3 axis =
        (ControlInside::frame(*each)->getOrientation() * ControlInside::orientation(*each)).xAxis();
      control.axis = {{axis.x, axis.y, axis.z}};
      info.controls.push_back(std::move(control));
      theirs.push_back(ControlInside::markers(*each));
    }
    const Ogre::SceneNode * reference = ControlInside::reference(*controls->front());
    lastText(reference, theirs, &info.description);
    for (const Ogre::Node * node = reference; node && info.display.empty();
      node = node->getParent())
    {
      for (const auto & entry : displays) {
        if (entry.display->getSceneNode() == node) {
          info.display = entry.path;
        }
      }
    }
    return info;
  }

  rviz_common::DisplayContext * context_;
  QPointer<InteractiveMarker> held_;
  std::string held_by_;
  std::shared_ptr<std::vector<std::unique_ptr<rviz_rendering::Axes>>> drawn_;
};

}  // namespace

std::unique_ptr<Markers> makeContextMarkers(rviz_common::DisplayContext * context)
{
  return std::make_unique<ContextMarkers>(context);
}

}  // namespace rviz_mcp_server
