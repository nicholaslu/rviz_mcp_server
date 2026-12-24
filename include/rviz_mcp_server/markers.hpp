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

#ifndef RVIZ_MCP_SERVER__MARKERS_HPP_
#define RVIZ_MCP_SERVER__MARKERS_HPP_

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "rviz_mcp_server/tool.hpp"

namespace rviz_common
{
class DisplayContext;
}

namespace rviz_mcp_server
{

struct MarkerPose
{
  std::array<double, 3> position{{0.0, 0.0, 0.0}};
  std::array<double, 4> orientation{{0.0, 0.0, 0.0, 1.0}};  // x, y, z, w
};

/// A part of an interactive marker that a person can take hold of.
struct MarkerControl
{
  std::string name;
  std::string description;
  /// "menu", "button", "move_axis", "move_plane", "rotate_axis", "move_rotate",
  /// "move_3d", "rotate_3d" or "move_rotate_3d".
  std::string mode;
  /// What move_axis goes along, move_plane is square to and rotate_axis turns
  /// about, in the marker's frame, as it is now.
  std::array<double, 3> axis{{1.0, 0.0, 0.0}};
  bool turns = true;         // the axis turns with the marker
  bool faces_view = false;   // the axis is whichever way the view looks
};

struct MarkerMenuItem
{
  std::string title;
  bool checkable = false;
  bool checked = false;
  std::vector<MarkerMenuItem> children;
};

struct MarkerInfo
{
  std::string name;
  std::string display;  // empty if it is not one of the displays' own
  std::string frame;    // what `pose` is relative to
  std::string description;
  MarkerPose pose;
  std::vector<MarkerControl> controls;
  std::vector<MarkerMenuItem> menu;
};

/// The interactive markers in the 3D view. An interface so that the tools are
/// tested without one; called on RViz's thread. A marker may be gone at any
/// call, as the node that serves it can take it away, so each says if it was
/// there. `which` is one of list()'s, known again by its display and name.
class Markers
{
public:
  virtual ~Markers() = default;

  virtual std::vector<MarkerInfo> list() = 0;

  /// `pose` in frame `from`, given in frame `to`.
  virtual bool transform(
    const std::string & from, const std::string & to, MarkerPose * pose, std::string * why) = 0;

  /// Take hold of a marker by one of its controls, as pressing the mouse on it
  /// does. It stays held until release(), whatever happens to the call.
  virtual bool grab(const MarkerInfo & which, const std::string & control) = 0;
  /// Put the marker held at a pose in its frame. False if it is there no more.
  virtual bool drag(const MarkerPose & pose) = 0;
  /// Let go of what is held, if anything is. Safe to call at any time.
  virtual void release() = 0;

  /// Click a control that is a button, for the marker held by it.
  virtual bool click() = 0;

  /// Choose from a marker's menu, by the titles that lead to the item. Returns
  /// at once; the item acts just after.
  virtual bool choose(const MarkerInfo & which, const std::vector<std::string> & item) = 0;

  /// Draw where markers would go, each a frame and a pose in it, until the
  /// function returned is called, which may be after this is gone.
  virtual std::function<void()> showTargets(
    const std::vector<std::pair<std::string, MarkerPose>> & targets) = 0;

  /// Let go and take away what is drawn, for when the server stops.
  virtual void reset() = 0;
};

/// The Markers of a running RViz. `context` must outlive it.
std::unique_ptr<Markers> makeContextMarkers(rviz_common::DisplayContext * context);

/// Register list_interactive_markers. `markers` must outlive the registry's
/// use of it.
void registerMarkerTools(ToolRegistry & tools, Markers & markers);

Json poseJson(const MarkerPose & pose);

/// How far apart two poses are: metres, and radians.
double distanceBetween(const MarkerPose & a, const MarkerPose & b);
double angleBetween(const MarkerPose & a, const MarkerPose & b);

/// Part of the way from one pose to another, `along` from 0 to 1.
MarkerPose poseBetween(const MarkerPose & from, const MarkerPose & to, double along);

/// Why no person could bring the marker to `to` with the controls it has, or
/// empty if they could.
std::string whyNotMove(const MarkerInfo & marker, const MarkerPose & to);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__MARKERS_HPP_
