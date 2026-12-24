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
#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "rviz_mcp_server/markers.hpp"

#include "editing_common.hpp"  // NOLINT(build/include_subdir): private, beside this file

namespace rviz_mcp_server
{

namespace
{

using Vector = std::array<double, 3>;

// Nearer than this is the same place, and the same way round.
constexpr double kSamePlace = 1e-3;
constexpr double kSameAngle = 1e-2;
// With more markers than this, only the ones asked for are given in full.
constexpr size_t kInFull = 5;
constexpr size_t kMostMarkers = 50;

double dot(const Vector & a, const Vector & b)
{
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vector cross(const Vector & a, const Vector & b)
{
  return {{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}};
}

Vector plus(const Vector & a, const Vector & b, double scale)
{
  return {{a[0] + b[0] * scale, a[1] + b[1] * scale, a[2] + b[2] * scale}};
}

double length(const Vector & a) {return std::sqrt(dot(a, a));}

/// The directions some controls together reach: up to three, square to each
/// other.
class Span
{
public:
  void add(const Vector & direction)
  {
    const Vector rest = without(direction);
    const double size = length(rest);
    if (size > 1e-3) {
      base_.push_back(plus({}, rest, 1.0 / size));
    }
  }

  /// What of `wanted` is out of reach.
  Vector without(Vector wanted) const
  {
    for (const auto & each : base_) {
      wanted = plus(wanted, each, -dot(wanted, each));
    }
    return wanted;
  }

  size_t size() const {return base_.size();}
  const Vector & first() const {return base_.front();}

private:
  std::vector<Vector> base_;
};

Vector turnedAbout(const Vector & v, const Vector & axis, double angle)
{
  const Vector side = cross(axis, v);
  const Vector along = plus({}, axis, dot(axis, v) * (1.0 - std::cos(angle)));
  return plus(plus(along, v, std::cos(angle)), side, std::sin(angle));
}

/// The turn from one orientation to another: its axis, as long as its angle.
Vector turnBetween(const MarkerPose & from, const MarkerPose & to)
{
  const auto & a = from.orientation;
  const auto & b = to.orientation;
  // b * inverse(a)
  double x = -b[3] * a[0] + b[0] * a[3] - b[1] * a[2] + b[2] * a[1];
  double y = -b[3] * a[1] + b[1] * a[3] - b[2] * a[0] + b[0] * a[2];
  double z = -b[3] * a[2] + b[2] * a[3] - b[0] * a[1] + b[1] * a[0];
  double w = b[3] * a[3] + b[0] * a[0] + b[1] * a[1] + b[2] * a[2];
  if (w < 0.0) {
    x = -x;
    y = -y;
    z = -z;
    w = -w;
  }
  const double sine = std::sqrt(x * x + y * y + z * z);
  if (sine < 1e-9) {
    return {};
  }
  const double scale = 2.0 * std::atan2(sine, w) / sine;
  return {{x * scale, y * scale, z * scale}};
}

double rounded(double value, double step)
{
  const double result = std::round(value / step) * step;
  // Again, to the digits of the step: 0.30000000000000004 is of no use.
  return std::round(result * 1e6) / 1e6 + 0.0;
}

Json rounded(const Vector & values)
{
  return Json::array(
    {rounded(values[0], 1e-3), rounded(values[1], 1e-3), rounded(values[2], 1e-3)});
}

Json menuJson(const std::vector<MarkerMenuItem> & items)
{
  Json all = Json::array();
  for (const auto & item : items) {
    if (item.children.empty() && !item.checkable) {
      all.push_back(item.title);
      continue;
    }
    Json entry{{"title", item.title}};
    if (item.checkable) {
      entry["checked"] = item.checked;
    }
    if (!item.children.empty()) {
      entry["items"] = menuJson(item.children);
    }
    all.push_back(std::move(entry));
  }
  return all;
}

Json controlJson(const MarkerControl & control)
{
  Json entry{{"name", control.name}, {"does", control.mode}};
  if (!control.description.empty()) {
    entry["description"] = control.description;
  }
  if (control.mode == "move_axis" || control.mode == "move_plane" ||
    control.mode == "rotate_axis" || control.mode == "move_rotate")
  {
    if (control.faces_view) {
      entry["axis"] = "the view's";
    } else {
      entry["axis"] = rounded(control.axis);
    }
  }
  return entry;
}

Json markerJson(const MarkerInfo & marker, bool in_full)
{
  Json entry{{"marker", marker.name}, {"frame", marker.frame}};
  entry.update(poseJson(marker.pose));
  if (!marker.display.empty()) {
    entry["display"] = marker.display;
  }
  if (!marker.description.empty()) {
    entry["description"] = marker.description;
  }
  if (in_full) {
    Json controls = Json::array();
    for (const auto & control : marker.controls) {
      controls.push_back(controlJson(control));
    }
    entry["controls"] = std::move(controls);
    if (!marker.menu.empty()) {
      entry["menu"] = menuJson(marker.menu);
    }
  }
  return entry;
}

}  // namespace

Json poseJson(const MarkerPose & pose)
{
  Json orientation = Json::array();
  for (const double each : pose.orientation) {
    orientation.push_back(rounded(each, 1e-6));
  }
  return Json{{"position", Json::array(
      {rounded(pose.position[0], 1e-6), rounded(pose.position[1], 1e-6),
        rounded(pose.position[2], 1e-6)})}, {"orientation", std::move(orientation)}};
}

double distanceBetween(const MarkerPose & a, const MarkerPose & b)
{
  return length(plus(b.position, a.position, -1.0));
}

double angleBetween(const MarkerPose & a, const MarkerPose & b)
{
  return length(turnBetween(a, b));
}

MarkerPose poseBetween(const MarkerPose & from, const MarkerPose & to, double along)
{
  MarkerPose pose = to;
  if (along >= 1.0) {
    return pose;
  }
  pose.position = plus(from.position, plus(to.position, from.position, -1.0), along);
  const Vector turn = turnBetween(from, to);
  const double angle = length(turn);
  if (angle < 1e-9) {
    pose.orientation = from.orientation;
    return pose;
  }
  const double half = angle * along / 2.0;
  const Vector v = plus({}, turn, std::sin(half) / angle);
  const double w = std::cos(half);
  const auto & a = from.orientation;
  pose.orientation = {{
    w * a[0] + v[0] * a[3] + v[1] * a[2] - v[2] * a[1],
    w * a[1] + v[1] * a[3] + v[2] * a[0] - v[0] * a[2],
    w * a[2] + v[2] * a[3] + v[0] * a[1] - v[1] * a[0],
    w * a[3] - v[0] * a[0] - v[1] * a[1] - v[2] * a[2]}};
  return pose;
}

std::string whyNotMove(const MarkerInfo & marker, const MarkerPose & to)
{
  const Vector x{{1.0, 0.0, 0.0}};
  const Vector y{{0.0, 1.0, 0.0}};
  const Vector z{{0.0, 0.0, 1.0}};
  Span turns;
  std::vector<std::pair<Vector, bool>> moves;  // and whether it turns with the marker
  const auto everywhere = [&](auto add) {
      add(x);
      add(y);
      add(z);
    };
  const auto turn = [&](const Vector & axis) {turns.add(axis);};
  for (const auto & control : marker.controls) {
    const auto move = [&](const Vector & way) {moves.push_back({way, control.turns});};
    const auto & mode = control.mode;
    const bool plane = mode == "move_plane" || mode == "move_rotate";
    const bool about = mode == "rotate_axis" || mode == "move_rotate";
    if (mode == "move_3d" || mode == "move_rotate_3d" ||
      (control.faces_view && (plane || mode == "move_axis")))
    {
      everywhere(move);
    } else if (plane) {
      const Vector side = cross(control.axis, std::fabs(control.axis[0]) < 0.9 ? x : y);
      move(side);
      move(cross(control.axis, side));
    } else if (mode == "move_axis") {
      move(control.axis);
    }
    if (mode == "rotate_3d" || mode == "move_rotate_3d" || (control.faces_view && about)) {
      everywhere(turn);
    } else if (about) {
      turn(control.axis);
    }
  }
  if (turns.size() == 0 && moves.empty()) {
    return "it has no control that moves it";
  }

  // Turning about two axes in turn comes to any orientation. A control that
  // turns with the marker reaches wherever it can be turned to point.
  Span reach;
  for (const auto & each : moves) {
    reach.add(each.first);
    if (!each.second || turns.size() == 0) {
      continue;
    }
    if (turns.size() > 1) {
      everywhere([&](const Vector & axis) {reach.add(axis);});
    } else {
      reach.add(turnedAbout(each.first, turns.first(), 2.0));
      reach.add(turnedAbout(each.first, turns.first(), 4.0));
    }
  }
  const Vector turned = turnBetween(marker.pose, to);
  if (turns.size() < 2 && length(turns.without(turned)) > kSameAngle) {
    return turns.size() == 0 ? "none of its controls turns it" :
           "its controls turn it about " + rounded(turns.first()).dump() + " only";
  }
  const Vector rest = reach.without(plus(to.position, marker.pose.position, -1.0));
  if (length(rest) > kSamePlace) {
    return reach.size() == 0 ? "its controls turn it but do not move it" :
           "its controls do not reach there: the place is off by " + rounded(rest).dump() +
           " m in a direction they do not move it";
  }
  return "";
}

void registerMarkerTools(ToolRegistry & tools, Markers & markers)
{
  Markers * m = &markers;
  detail::add(
    tools, "list_interactive_markers", "List the interactive markers",
    "The interactive markers in the 3D view, which are dragged, clicked and have menus, such as "
    "the one MoveIt puts on a robot's end effector: where each is, how its controls move it and "
    "what its menu offers. operate works them.",
    detail::objectSchema(
      Json{{"display", Json{{"type", "string"}, {"description", "Only this display's."}}},
        {"marker", Json{{"type", "string"}, {"description", "Only the one of this name."}}}}),
    true,
    [m](const Json & arguments) {
      const auto display = detail::stringArgument(arguments, "display");
      const auto name = detail::stringArgument(arguments, "marker");
      std::vector<MarkerInfo> found;
      for (auto & marker : m->list()) {
        if ((!display || marker.display == *display) && (!name || marker.name == *name)) {
          found.push_back(std::move(marker));
        }
      }
      const bool in_full = found.size() <= kInFull;
      Json all = Json::array();
      for (const auto & marker : found) {
        if (all.size() == kMostMarkers) {
          break;
        }
        all.push_back(markerJson(marker, in_full));
      }
      Json result{{"total", found.size()}, {"markers", std::move(all)}};
      if (!in_full) {
        result["note"] = "Name a 'marker' for its controls and its menu.";
      }
      return ToolResult::json(result);
    });
}

}  // namespace rviz_mcp_server
