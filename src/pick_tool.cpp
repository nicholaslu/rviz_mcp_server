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
#include <cmath>
#include <memory>
#include <string>
#include <utility>

#include "editing_common.hpp"

namespace rviz_mcp_server
{

namespace
{

constexpr int kDefaultObjects = 10;
constexpr int kMostObjects = 100;

bool whole(const Json & arguments, const char * name, int * value)
{
  if (!arguments.contains(name) || !arguments[name].is_number()) {
    return false;
  }
  const double given = arguments[name].get<double>();
  if (!std::isfinite(given) || std::fabs(given) > 1e6) {
    return false;
  }
  *value = static_cast<int>(std::floor(given));
  return true;
}

ToolResult pick(Scene & scene, const Json & arguments)
{
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  if (!whole(arguments, "x", &x) || !whole(arguments, "y", &y) ||
    !whole(arguments, "image_width", &width) || !whole(arguments, "image_height", &height) ||
    width < 1 || height < 1)
  {
    return ToolResult::error(
      "Give 'x' and 'y' in a picture from capture_view, and that picture's 'image_width' and "
      "'image_height'.");
  }
  const bool rectangle = arguments.contains("x2") || arguments.contains("y2");
  int x2 = x;
  int y2 = y;
  if (rectangle && (!whole(arguments, "x2", &x2) || !whole(arguments, "y2", &y2))) {
    return ToolResult::error("A rectangle takes both 'x2' and 'y2'.");
  }
  if (std::min(x, x2) < 0 || std::min(y, y2) < 0 || std::max(x, x2) >= width ||
    std::max(y, y2) >= height)
  {
    return ToolResult::error(
      "That is outside a picture " + std::to_string(width) + "x" + std::to_string(height) + ".");
  }
  int most = kDefaultObjects;
  if (arguments.contains("max_objects") && !whole(arguments, "max_objects", &most)) {
    return ToolResult::error("'max_objects' must be an integer.");
  }
  most = std::clamp(most, 1, kMostObjects);

  const auto size = scene.viewSize();
  if (!size || size->first < 1 || size->second < 1) {
    return ToolResult::error("RViz has no 3D view to pick in.");
  }
  // The picture is the view scaled; a view of another shape is not the one in
  // it, and its pixels would be somewhere else.
  const double scale = static_cast<double>(size->first) / width;
  if (std::fabs(size->second / scale - height) > 2.0) {
    return ToolResult::error(
      "The 3D view is " + std::to_string(size->first) + "x" + std::to_string(size->second) +
      " now, another shape than that picture; capture it again.");
  }
  // The middle of the picture's pixel, in the view's.
  const auto in_view = [scale](int at, int limit) {
      return std::clamp(static_cast<int>((at + 0.5) * scale), 0, limit - 1);
    };

  const std::string frame = scene.fixedFrame();
  const ScenePick found = scene.pick(
    in_view(std::min(x, x2), size->first), in_view(std::min(y, y2), size->second),
    in_view(std::max(x, x2), size->first), in_view(std::max(y, y2), size->second), !rectangle);

  Json objects = Json::array();
  for (const auto & object : found.objects) {
    if (static_cast<int>(objects.size()) == most) {
      break;
    }
    Json entry{{"name", "something with nothing to show"}};
    if (!object.name.empty()) {
      entry["name"] = object.name;
      entry["properties"] = object.properties;
    }
    if (!object.display.empty()) {
      entry["display"] = object.display;
    }
    objects.push_back(std::move(entry));
  }

  Json result{{"frame", frame}};
  if (!rectangle) {
    result["point"] = nullptr;
    if (found.point) {
      result["point"] = *found.point;
    } else {
      result["note"] = found.objects.empty() ?
        "Nothing is at that pixel." :
        "Something is there, but RViz cannot read its depth, so there is no point.";
    }
  } else if (found.objects.empty()) {
    result["note"] = "Nothing that can be selected is in the rectangle.";
  }
  result["total"] = found.objects.size();
  result["objects"] = std::move(objects);
  return ToolResult::json(result);
}

}  // namespace

void registerPickTool(ToolRegistry & registry, Scene & scene)
{
  Scene * s = &scene;
  const Json integer{{"type", "integer"}};
  detail::add(
    registry, "pick", "Pick in the 3D view",
    "What is at a pixel of capture_view's picture of the 3D view, or with 'x2' and 'y2' in a "
    "rectangle of it: the 3D point there in the Fixed Frame, and the objects with what the "
    "Selection panel shows of each. It selects them, as the Select tool does.",
    detail::objectSchema(
      Json{{"x", integer}, {"y", integer}, {"x2", integer}, {"y2", integer},
        {"image_width", Json{{"type", "integer"},
            {"description", "The size capture_view gave for its picture."}}},
        {"image_height", integer},
        {"max_objects", Json{{"type", "integer"}, {"minimum", 1}, {"maximum", kMostObjects},
            {"default", kDefaultObjects}}}},
      {"x", "y", "image_width", "image_height"}),
    false,
    [s](const Json & arguments) {return pick(*s, arguments);});
}

}  // namespace rviz_mcp_server
