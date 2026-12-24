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

#include "rviz_mcp_server/view_capture.hpp"

#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>

#include "rviz_common/display_context.hpp"
#include "rviz_common/render_panel.hpp"
#include "rviz_common/view_manager.hpp"
#include "rviz_mcp_server/png_image.hpp"
#include "rviz_rendering/render_window.hpp"

namespace rviz_mcp_server
{

namespace
{

namespace fs = std::filesystem;

/// A directory made for one capture and taken away with it.
class ScratchDirectory
{
public:
  ScratchDirectory()
  {
    std::error_code ignored;
    std::string pattern = (fs::temp_directory_path(ignored) / "rviz_mcp_XXXXXX").string();
    if (mkdtemp(&pattern[0])) {
      path_ = pattern;
    }
  }

  ~ScratchDirectory()
  {
    if (!path_.empty()) {
      std::error_code ignored;
      fs::remove_all(path_, ignored);
    }
  }

  ScratchDirectory(const ScratchDirectory &) = delete;
  ScratchDirectory & operator=(const ScratchDirectory &) = delete;

  bool valid() const {return !path_.empty();}
  std::string file(const std::string & name) const {return (fs::path(path_) / name).string();}

private:
  std::string path_;
};

std::optional<std::string> readFile(const std::string & path)
{
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return std::nullopt;
  }
  return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

}  // namespace

bool pngSize(const std::string & png, int * width, int * height)
{
  // The signature, then the IHDR chunk: length, "IHDR", width, height.
  static const unsigned char signature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  if (png.size() < 24 || png.compare(0, 8, std::string(
        reinterpret_cast<const char *>(signature), 8)) != 0 ||
    png.compare(12, 4, "IHDR") != 0)
  {
    return false;
  }
  auto be32 = [&](size_t at) {
      return (static_cast<uint32_t>(static_cast<uint8_t>(png[at])) << 24) |
             (static_cast<uint32_t>(static_cast<uint8_t>(png[at + 1])) << 16) |
             (static_cast<uint32_t>(static_cast<uint8_t>(png[at + 2])) << 8) |
             static_cast<uint32_t>(static_cast<uint8_t>(png[at + 3]));
    };
  const uint32_t w = be32(16);
  const uint32_t h = be32(20);
  if (w == 0 || h == 0 || w > 65535 || h > 65535) {
    return false;
  }
  *width = static_cast<int>(w);
  *height = static_cast<int>(h);
  return true;
}

std::optional<std::string> noPictureReason(
  const std::string & path, const std::string & class_id, bool enabled, const Json & status)
{
  const bool camera = class_id == "rviz_default_plugins/Camera";
  if (!camera && class_id != "rviz_default_plugins/Image") {
    return std::nullopt;  // another kind of window: nothing is known of it
  }
  if (!enabled) {
    return "'" + path + "' is not enabled; set_display_enabled turns it on, which also shows "
           "its window.";
  }
  bool received = false;
  std::string topic;
  std::string calibration;
  for (const auto & message : status.value("messages", Json::array())) {
    const std::string name = message.value("name", "");
    const std::string said = message.value("text", "");
    if (name == "Topic") {
      topic = said;
      // As RViz counts them: "12 messages received at 10.0 hz."
      received = said.find(" messages received") != std::string::npos &&
        said.find_first_not_of('0') < said.find(' ');
    } else if (camera && name == "Camera Info" && message.value("level", "ok") != "ok") {
      calibration = said;
    }
  }
  if (!received) {
    return "'" + path + "' has received no image yet" +
           (topic.empty() ? "." : "; its Topic status says: " + topic);
  }
  if (!calibration.empty()) {
    return "'" + path + "' cannot place its image: " + calibration;
  }
  return std::nullopt;
}

std::optional<CapturedView> captureView(
  rviz_common::DisplayContext * context, int max_width, std::string * error)
{
  auto * panel = context ? context->getViewManager()->getRenderPanel() : nullptr;
  if (!panel) {
    if (error) {
      *error = "RViz has no 3D view to capture.";
    }
    return std::nullopt;
  }
  return capturePanel(panel, max_width, error);
}

std::optional<CapturedView> capturePanel(
  rviz_common::RenderPanel * panel, int max_width, std::string * error)
{
  auto fail = [&](const std::string & reason) -> std::optional<CapturedView> {
      if (error) {
        *error = reason;
      }
      return std::nullopt;
    };
  auto * window = panel ? panel->getRenderWindow() : nullptr;
  // A window that was never shown has nothing to draw into, and writing it
  // out would take RViz down.
  if (!window || !rviz_rendering::RenderWindowOgreAdapter::getOgreViewport(window)) {
    return fail("That window has not been shown yet, so there is nothing in it.");
  }
  ScratchDirectory directory;
  if (!directory.valid()) {
    return fail("Could not make a temporary directory for the capture.");
  }
  const std::string path = directory.file("view.png");
  try {
    window->captureScreenShot(path);
  } catch (const std::exception & problem) {
    return fail(std::string("Capturing it failed: ") + problem.what());
  }
  auto bytes = readFile(path);
  CapturedView view;
  if (!bytes || !pngSize(*bytes, &view.full_width, &view.full_height)) {
    return fail("RViz did not produce an image of it.");
  }
  view.png = std::move(*bytes);
  view.width = view.full_width;
  view.height = view.full_height;

  // A picture this code cannot read, say a 16-bit one, is returned whole and
  // as it is rather than not at all; the text then reports the size it has.
  if (auto image = decodePng(view.png)) {
    const bool was_see_through = makeOpaque(*image);
    if (was_see_through || view.full_width > max_width) {
      const Image scaled = scaleToWidth(*image, max_width);
      view.png = encodePng(scaled);
      view.width = scaled.width;
      view.height = scaled.height;
    }
  }
  return view;
}

}  // namespace rviz_mcp_server
