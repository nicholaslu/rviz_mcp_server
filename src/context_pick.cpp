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

#include "context_pick.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <OgreException.h>
#include <OgreMovableObject.h>
#include <OgreRenderable.h>
#include <OgreSceneNode.h>
#include <OgreViewport.h>

#include "rviz_common/display.hpp"
#include "rviz_common/display_context.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/interaction/forwards.hpp"
#include "rviz_common/interaction/handler_manager_iface.hpp"
#include "rviz_common/interaction/selection_handler.hpp"
#include "rviz_common/interaction/selection_manager_iface.hpp"
#include "rviz_common/interaction/view_picker_iface.hpp"
#include "rviz_common/properties/property.hpp"
#include "rviz_common/render_panel.hpp"
#include "rviz_common/view_manager.hpp"
#include "rviz_mcp_server/rviz_tools.hpp"
#include "rviz_rendering/custom_parameter_indices.hpp"
#include "rviz_rendering/objects/point_cloud.hpp"
#include "rviz_rendering/render_window.hpp"

namespace rviz_mcp_server
{

namespace
{

using rviz_common::interaction::SelectionHandler;

/// How large a picture RViz's Select tool picks in. RViz starts with one pixel,
/// which is enough for a click and lets a rectangle find hardly anything.
constexpr unsigned kSelectionTexture = 512;

/// The objects in the scene a handler stands for, which only it can name. Read
/// through a pointer to a member, which a derived class may take.
struct HandlerInside : SelectionHandler
{
  static const S_Movable & objects(const SelectionHandler & handler)
  {
    return handler.*(&HandlerInside::tracked_objects_);
  }
};

/// Whether a point cloud under `node` is drawn for picking in this handle's
/// colour. A cloud's handler tracks no object, so it is found by what it draws.
bool drawsCloudOf(const Ogre::SceneNode & node, rviz_common::interaction::CollObjectHandle handle)
{
  for (Ogre::MovableObject * object : node.getAttachedObjects()) {
    auto * cloud = dynamic_cast<rviz_rendering::PointCloud *>(object);
    if (!cloud) {
      continue;
    }
    for (const auto & renderable : cloud->getRenderables()) {
      try {
        const Ogre::Vector4 colour =
          renderable->getCustomParameter(RVIZ_RENDERING_PICK_COLOR_PARAMETER);
        if (rviz_common::interaction::colorToHandle(
            Ogre::ColourValue(colour.x, colour.y, colour.z, colour.w)) == handle)
        {
          return true;
        }
      } catch (const Ogre::Exception &) {
        // Not given a colour: not one that can be picked.
      }
    }
  }
  for (const Ogre::Node * child : node.getChildren()) {
    const auto * below = dynamic_cast<const Ogre::SceneNode *>(child);
    if (below && drawsCloudOf(*below, handle)) {
      return true;
    }
  }
  return false;
}

/// The display whose part of the scene a handler's objects are in, or "".
std::string displayOf(
  const SelectionHandler & handler, const std::vector<DisplayEntry> & displays)
{
  for (const Ogre::MovableObject * object : HandlerInside::objects(handler)) {
    for (const Ogre::Node * node = object->getParentSceneNode(); node; node = node->getParent()) {
      for (const auto & entry : displays) {
        if (entry.display->getSceneNode() == node) {
          return entry.path;
        }
      }
    }
  }
  // Deepest first, as a group's part of the scene may hold its displays'.
  for (auto entry = displays.rbegin(); entry != displays.rend(); ++entry) {
    const Ogre::SceneNode * node = entry->display->getSceneNode();
    if (node && drawsCloudOf(*node, handler.getHandle())) {
      return entry->path;
    }
  }
  return "";
}

Ogre::Viewport * viewportOf(rviz_common::DisplayContext * context)
{
  auto * panel = context->getViewManager()->getRenderPanel();
  auto * window = panel ? panel->getRenderWindow() : nullptr;
  return window ?
         rviz_rendering::RenderWindowOgreAdapter::getOgreViewport(window) : nullptr;
}

}  // namespace

std::optional<std::pair<int, int>> contextViewSize(rviz_common::DisplayContext * context)
{
  const auto * viewport = viewportOf(context);
  if (!viewport) {
    return std::nullopt;
  }
  return std::make_pair(viewport->getActualWidth(), viewport->getActualHeight());
}

ScenePick pickInContext(
  rviz_common::DisplayContext * context, int x1, int y1, int x2, int y2, bool point)
{
  ScenePick result;
  auto * panel = context->getViewManager()->getRenderPanel();
  if (point) {
    Ogre::Vector3 at;
    if (context->getViewPicker()->get3DPoint(panel, x1, y1, at)) {
      result.point = std::array<double, 3>{at.x, at.y, at.z};
    }
  }

  using rviz_common::interaction::SelectionManagerIface;
  auto selection = context->getSelectionManager();
  auto * window = panel->getRenderWindow();
  selection->setTextureSize(kSelectionTexture);
  rviz_common::interaction::M_Picked picked;
  selection->pick(window, x1, y1, x2, y2, picked);
  // A handler makes its properties once for what is selected, so what is
  // selected of these is let go first; each can then be read by itself.
  selection->select(window, x1, y1, x2, y2, SelectionManagerIface::Remove);
  const auto displays = collectDisplays(context->getRootDisplayGroup());
  for (const auto & item : picked) {
    const auto handler = context->getHandlerManager()->getHandler(item.first);
    if (!handler) {
      continue;
    }
    const std::string display = displayOf(*handler, displays);
    rviz_common::properties::Property made;
    handler->createProperties(item.second, &made);
    handler->updateProperties();
    if (made.numChildren() == 0) {
      result.objects.push_back({"", nullptr, display});
    }
    for (int i = 0; i < made.numChildren(); ++i) {
      auto * object = made.childAt(i);
      result.objects.push_back(
        {object->getName().toStdString(), propertyValues(object), display});
    }
    handler->destroyProperties(item.second, &made);
  }
  // What stays selected, and in the Selection panel, as after the Select tool.
  selection->select(window, x1, y1, x2, y2, SelectionManagerIface::Replace);
  context->queueRender();
  return result;
}

}  // namespace rviz_mcp_server
