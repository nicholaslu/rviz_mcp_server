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

#ifndef RVIZ_MCP_SERVER__VIEW_CAPTURE_HPP_
#define RVIZ_MCP_SERVER__VIEW_CAPTURE_HPP_

#include <optional>
#include <string>

#include "rviz_mcp_server/tool.hpp"

namespace rviz_common
{
class DisplayContext;
class RenderPanel;
}  // namespace rviz_common

namespace rviz_mcp_server
{

/// A picture of the 3D view, as the bytes of a PNG file.
struct CapturedView
{
  std::string png;
  int width = 0;
  int height = 0;
  /// What the view measured before any scaling.
  int full_width = 0;
  int full_height = 0;
};

/// Read the 3D view. RViz can only write it to a file, so this makes a
/// directory of its own, has the render window write there, reads the file
/// back and removes both. Uses no Qt image class: the size comes from the
/// PNG's header.
///
/// A picture wider than `max_width` is scaled down to it, with the code in
/// png_image.hpp. If that cannot read the picture, it is returned at the view's
/// own size, and `width` says so.
/// On failure returns nothing and says why in `error`.
std::optional<CapturedView> captureView(
  rviz_common::DisplayContext * context, int max_width, std::string * error);

/// captureView() for the window a display draws into, as Image and Camera do.
std::optional<CapturedView> capturePanel(
  rviz_common::RenderPanel * panel, int max_width, std::string * error);

/// Why the window of an Image or Camera display holds no picture worth
/// returning, or nothing: it is off, no image has come, or a camera lacks the
/// CameraInfo it places one with. `status` is as statusJson() gives it.
std::optional<std::string> noPictureReason(
  const std::string & path, const std::string & class_id, bool enabled, const Json & status);

/// The size a PNG's header gives. False if `png` does not begin as one.
bool pngSize(const std::string & png, int * width, int * height);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__VIEW_CAPTURE_HPP_
